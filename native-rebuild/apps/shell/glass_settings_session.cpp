#include "apps/shell/glass_settings_session.h"
#include "platform/windows/local_settings_file_store.h"
#include "platform/windows/material/glass_scope.h"
#include "platform/windows/material/studio-shape.h"
#include "platform/windows/material/widget_material_runtime.h"
#include "platform/windows/widget_ui/widget_corner.h"
#include "vendor/nlohmann/json.hpp"
#include <algorithm>
#include <cmath>
#include <utility>

namespace lume::shell {
namespace {
using Json=nlohmann::json;
namespace glass_scope=platform::windows::glass_scope;
using platform::windows::AcrylicSettings;
using platform::windows::SetAcrylicSettings;
namespace selection_outline=platform::windows::selection_outline;

struct Field {
    const char* key;
    float LumeStudioSettings::*member;
};
// The page and the file use these names; blurEdge, a switch, is handled apart.
constexpr Field Fields[]={
    {"refThickness",&LumeStudioSettings::refThickness},{"refFactor",&LumeStudioSettings::refFactor},
    {"refDistance",&LumeStudioSettings::refDistance},{"refDispersion",&LumeStudioSettings::refDispersion},
    {"tintRed",&LumeStudioSettings::tintRed},{"tintGreen",&LumeStudioSettings::tintGreen},
    {"tintBlue",&LumeStudioSettings::tintBlue},{"tintAlpha",&LumeStudioSettings::tintAlpha},
    {"blurRadius",&LumeStudioSettings::blurRadius},
    {"glareAngle",&LumeStudioSettings::glareAngle},{"glareFactor",&LumeStudioSettings::glareFactor},
    {"glareRange",&LumeStudioSettings::glareRange},{"glareHardness",&LumeStudioSettings::glareHardness},
    {"glareConvergence",&LumeStudioSettings::glareConvergence},
    {"glareOppositeFactor",&LumeStudioSettings::glareOppositeFactor},
    {"fresnelFactor",&LumeStudioSettings::fresnelFactor},{"fresnelRange",&LumeStudioSettings::fresnelRange},
    {"fresnelHardness",&LumeStudioSettings::fresnelHardness},
    {"darkEdgeFactor",&LumeStudioSettings::darkEdgeFactor},{"darkEdgeWidth",&LumeStudioSettings::darkEdgeWidth},
    {"darkEdgeRange",&LumeStudioSettings::darkEdgeRange},{"darkEdgeFade",&LumeStudioSettings::darkEdgeFade},
    {"darkEdgeSoftness",&LumeStudioSettings::darkEdgeSoftness},
    {"darkEdgeLighting",&LumeStudioSettings::darkEdgeLighting},
    {"shadowFactor",&LumeStudioSettings::shadowFactor},{"shadowExpand",&LumeStudioSettings::shadowExpand},
    {"shadowX",&LumeStudioSettings::shadowX},{"shadowY",&LumeStudioSettings::shadowY},
    {"frostTint",&LumeStudioSettings::frostTint},{"frostBlur",&LumeStudioSettings::frostBlur},
    {"frostBrightness",&LumeStudioSettings::frostBrightness},
    {"blurGlassRed",&LumeStudioSettings::blurGlassRed},{"blurGlassGreen",&LumeStudioSettings::blurGlassGreen},{"blurGlassBlue",&LumeStudioSettings::blurGlassBlue},
    {"blurGlassOpacity",&LumeStudioSettings::blurGlassOpacity},{"blurGlassSoftness",&LumeStudioSettings::blurGlassSoftness},{"blurGlassBrightness",&LumeStudioSettings::blurGlassBrightness},
};
constexpr const char* BlurEdge="blurEdge";
constexpr const char* AcrylicColor="acrylicColor";
struct AcrylicField {
    const char* key;
    unsigned AcrylicSettings::*member;
};
constexpr AcrylicField AcrylicFields[]={
    {"acrylicOpacity",&AcrylicSettings::opacity},
    {"acrylicBlur",&AcrylicSettings::blur},
    {"acrylicGrain",&AcrylicSettings::grain},
};
// The widget's corner radius (DIP) is no glass value: it also shapes a solid
// panel, and the widget draws with it (widget_corner.h). It is stored here
// because it is per component and set from the same block of the page.
constexpr const char* CornerRadius="cornerRadius";
namespace widget_corner=platform::windows::widget_corner;
namespace widget_hover=platform::windows::widget_hover;
constexpr std::size_t FileLimit=1024*1024; // Enough for all supported component slots.

// Three decimals: the finest control step, without float noise in the text.
double Rounded(float value) {return std::round(static_cast<double>(value)*1000.0)/1000.0;}

Json Encode(const LumeStudioSettings& settings,float corner) {
    Json result=Json::object();
    for(const auto& field:Fields)result[field.key]=Rounded(settings.*field.member);
    result[BlurEdge]=settings.blurEdge!=0;
    result[CornerRadius]=Rounded(corner);
    return result;
}
void EncodeAcrylic(Json& result,const AcrylicSettings& settings) {
    result[AcrylicColor]=settings.color;
    for(const auto& field:AcrylicFields)result[field.key]=settings.*field.member;
}
std::optional<unsigned> BoundedInteger(const Json& value,unsigned max) {
    if(!value.is_number())return {};
    const auto number=value.get<double>();
    if(!(number>=0&&number<=max&&std::trunc(number)==number))return {};
    return static_cast<unsigned>(number);
}
Json EncodeHover(widget_hover::Settings settings) {
    return Json{{"whole",settings.whole},{"item",settings.item},{"duration",settings.duration}};
}
std::optional<widget_hover::Settings> DecodeHover(const Json& value) {
    if(!value.is_object()||value.size()!=3||!value.contains("whole")||!value.contains("item")||!value.contains("duration"))return {};
    const auto whole=BoundedInteger(value["whole"],100),item=BoundedInteger(value["item"],100),duration=BoundedInteger(value["duration"],300);
    if(!whole||!item||!duration||*duration<80)return {};
    return widget_hover::Settings{*whole,*item,*duration};
}
bool SetHoverValue(uint32_t scope,widget_hover::Settings& settings,const std::string& key,const Json& value) {
    if(key=="whole"&&widget_hover::HasWhole(scope)){
        const auto n=BoundedInteger(value,100);if(!n)return false;settings.whole=*n;return true;
    }
    if(key=="item"&&widget_hover::HasItem(scope)){
        const auto n=BoundedInteger(value,100);if(!n)return false;settings.item=*n;return true;
    }
    if(key=="duration"&&widget_hover::HasDuration(scope)){
        const auto n=BoundedInteger(value,300);if(!n||*n<80)return false;settings.duration=*n;return true;
    }
    return false;
}
bool SetAcrylicValue(AcrylicSettings& settings,const std::string& key,const Json& value) {
    if(key==AcrylicColor) {
        if(const auto color=BoundedInteger(value,0xffffff)) {settings.color=*color;return true;}
        return false;
    }
    for(const auto& field:AcrylicFields)if(key==field.key) {
        if(const auto number=BoundedInteger(value,100)) {settings.*field.member=*number;return true;}
        return false;
    }
    return false;
}
std::optional<AcrylicSettings> DecodeAcrylic(const Json& entry) {
    if(!entry.is_object())return {};
    AcrylicSettings result;
    bool found=false;
    for(const auto& field:entry.items())found=SetAcrylicValue(result,field.key(),field.value())||found;
    if(found)return result;
    return {};
}
// The radius a component's entry holds, or nothing.
std::optional<float> DecodeCorner(const Json& value) {
    const auto found=value.is_object()?value.find(CornerRadius):value.end();
    if(!value.is_object()||found==value.end()||!found->is_number())return {};
    const float radius=found->get<float>();
    if(!(radius>=widget_corner::Minimum&&radius<=widget_corner::Maximum))return {};
    return radius;
}
// Unknown or mistyped entries keep the default, so an old or damaged file
// still loads what it can.
LumeStudioSettings Decode(const Json& value) {
    LumeStudioSettings settings=LumeStudioSettingsDefaults;
    if(!value.is_object())return settings;
    for(const auto& field:Fields) {
        const auto found=value.find(field.key);
        if(found!=value.end()&&found->is_number())settings.*field.member=found->get<float>();
    }
    const auto edge=value.find(BlurEdge);
    if(edge!=value.end()&&edge->is_boolean())settings.blurEdge=edge->get<bool>()?1u:0u;
    if(const auto found=value.find("themeTintEnabled");found!=value.end()&&found->is_boolean())settings.themeTintEnabled=found->get<bool>()?1u:0u;
    if(const auto found=value.find("themeOpacity");found!=value.end()&&found->is_number())settings.themeOpacity=found->get<float>();
    if(const auto found=value.find("blurGlassEnabled");found!=value.end()&&found->is_boolean())settings.blurGlassEnabled=found->get<bool>()?1u:0u;
    return lume_studio_shape::Sanitized(settings);
}
bool HasGlassSettings(const Json& entry) {
    if(!entry.is_object())return false;
    if(entry.contains(BlurEdge)||entry.contains("blurGlassEnabled"))return true;
    for(const auto& field:Fields)if(entry.contains(field.key))return true;
    return false;
}
bool SetValue(LumeStudioSettings& settings,const std::string& key,const Json& value) {
    if(key==BlurEdge) {
        if(!value.is_boolean())return false;
        settings.blurEdge=value.get<bool>()?1u:0u;return true;
    }
    if(!value.is_number())return false;
    for(const auto& field:Fields)if(key==field.key) {
        settings.*field.member=value.get<float>();settings=lume_studio_shape::Sanitized(settings);return true;
    }
    return false;
}
// The first widget of a kind is stored under the kind's key ("weather"), an
// added one under "<key>.<slot>" ("weather.2").
std::string KeyOf(uint32_t scope) {
    const auto kind=glass_scope::KindOf(scope),slot=glass_scope::SlotOf(scope);
    for(const auto& name:glass_scope::Names)if(name.scope==kind)
        return slot?std::string(name.key)+"."+std::to_string(slot):std::string(name.key);
    return {};
}
uint32_t ScopeOfKey(const std::string& key) {
    const auto dot=key.find('.');
    const auto kind=glass_scope::FromKey(std::string_view(key).substr(0,dot));
    if(kind==glass_scope::None||dot==std::string::npos)return kind;
    const auto limit=glass_scope::LimitOf(kind);
    uint32_t slot=0;
    for(std::size_t at=dot+1;at<key.size();++at) {
        if(key[at]<'0'||key[at]>'9'||slot>=limit)return glass_scope::None;
        slot=slot*10+static_cast<uint32_t>(key[at]-'0');
    }
    return dot+1<key.size()&&slot>0&&slot<limit?glass_scope::ForInstance(kind,slot):glass_scope::None;
}
const char* MaterialName(ThemeMaterial material) {
    switch(material){case ThemeMaterial::Frosted:return "frosted-glass";case ThemeMaterial::Blur:return "blur-glass";case ThemeMaterial::Acrylic:return "acrylic";default:return "liquid-glass";}
}
Json EncodeTheme(const MaterialThemePreference& theme) {
    Json result{{"preset",theme.preset},{"material",MaterialName(theme.material)},{"color",theme.color},
        {"saturation",theme.saturation},{"brightness",theme.brightness},{"transparency",theme.transparency},{"detail",theme.detail}};
    if(!theme.parameters.empty()){
        Json parameters=Json::object();
        for(const auto& [key,value]:theme.parameters)parameters[key]=key==BlurEdge?Json(value!=0):Json(value);
        result["parameters"]=std::move(parameters);
    }
    return result;
}
std::optional<MaterialThemePreference> DecodeTheme(const Json& value) {
    if(!value.is_object())return {};
    const auto read=[&](const char* key,unsigned max)->std::optional<unsigned>{
        const auto found=value.find(key);return found==value.end()?std::nullopt:BoundedInteger(*found,max);
    };
    const auto preset=read("preset",9),color=read("color",0xffffff),saturation=read("saturation",200),
        brightness=read("brightness",200),transparency=read("transparency",100);
    const auto material=value.find("material");
    if(!preset||!color||!saturation||!brightness||!transparency||material==value.end()||!material->is_string())return {};
    ThemeMaterial mode;
    if(*material=="liquid-glass")mode=ThemeMaterial::Liquid;
    else if(*material=="frosted-glass")mode=ThemeMaterial::Frosted;
    else if(*material=="blur-glass")mode=ThemeMaterial::Blur;
    else if(*material=="acrylic")mode=ThemeMaterial::Acrylic;
    else return {};
    const auto detail=read("detail",100);
    if(value.contains("detail")&&!detail)return {};
    const unsigned fallback=mode==ThemeMaterial::Liquid?25u:mode==ThemeMaterial::Blur?85u:mode==ThemeMaterial::Acrylic?12u:(*preset==4?80u:*preset==8?72u:60u);
    MaterialThemePreference result{*preset,mode,*color,*saturation,*brightness,*transparency,detail.value_or(fallback),{}};
    if(const auto parameters=value.find("parameters");parameters!=value.end()){
        if(!parameters->is_object()||parameters->size()>32)return {};
        for(const auto& [key,parameter]:parameters->items()){
            const bool frost=key.rfind("frost",0)==0,blur=key.rfind("blurGlass",0)==0;
            if(mode==ThemeMaterial::Acrylic){
                AcrylicSettings settings;if(!SetAcrylicValue(settings,key,parameter))return {};
            }else{
                if((mode==ThemeMaterial::Frosted&&!frost)||(mode==ThemeMaterial::Blur&&!blur)||(mode==ThemeMaterial::Liquid&&(frost||blur)))return {};
                LumeStudioSettings settings=LumeStudioSettingsDefaults;
                if(!SetValue(settings,key,parameter))return {};
                if(key!=BlurEdge){
                    const auto normalized=Encode(settings,0.);
                    if(std::abs(normalized.at(key).get<double>()-parameter.get<double>())>.001)return {};
                }
            }
            result.parameters[key]=key==BlurEdge?(parameter.get<bool>()?1.:0.):parameter.get<double>();
        }
    }
    return result;
}
Json EncodeOutline(selection_outline::Settings value) {
    return Json{{"mode",static_cast<unsigned>(value.mode)},{"colorA",value.colorA},{"colorB",value.colorB}};
}
std::optional<selection_outline::Settings> DecodeOutline(const Json& value) {
    if(!value.is_object())return {};
    const auto read=[&](const char* key,unsigned max)->std::optional<unsigned>{
        const auto found=value.find(key);return found==value.end()?std::nullopt:BoundedInteger(*found,max);
    };
    const auto mode=read("mode",2),a=read("colorA",0xffffff),b=read("colorB",0xffffff);
    if(!mode||!a||!b)return {};
    return selection_outline::Settings{static_cast<selection_outline::Mode>(*mode),*a,*b};
}
uint32_t ThemeColor(const MaterialThemePreference& theme) {
    const double r=(theme.color>>16)&255,g=(theme.color>>8)&255,b=theme.color&255;
    const double gray=r*.299+g*.587+b*.114,saturation=theme.saturation/100.,brightness=theme.brightness/100.;
    const auto channel=[&](double value){return static_cast<uint32_t>(std::lround(std::clamp((gray+(value-gray)*saturation)*brightness,0.,255.)));};
    return (channel(r)<<16)|(channel(g)<<8)|channel(b);
}
}  // namespace

GlassSettingsSession::GlassSettingsSession(std::string path):path_(std::move(path)) {Restore();}

LumeStudioSettings GlassSettingsSession::Stored(uint32_t scope) const {
    const auto found=settings_.find(scope);
    return found==settings_.end()?LumeStudioSettingsDefaults:found->second;
}
LumeStudioSettings GlassSettingsSession::Current(uint32_t scope) const {
    const auto found=themeSettings_.find(scope);
    return found==themeSettings_.end()?Stored(scope):found->second;
}
AcrylicSettings GlassSettingsSession::StoredAcrylic(uint32_t scope) const {
    const auto found=acrylic_.find(scope);
    return found==acrylic_.end()?AcrylicSettings{}:found->second;
}
AcrylicSettings GlassSettingsSession::Acrylic(uint32_t scope) const {
    const auto found=themeAcrylic_.find(scope);
    return found==themeAcrylic_.end()?StoredAcrylic(scope):found->second;
}

float GlassSettingsSession::Corner(uint32_t scope) const {
    const auto found=corners_.find(scope);
    return found==corners_.end()?widget_corner::Default:found->second;
}

void GlassSettingsSession::Apply(uint32_t scope) const {
    const auto current=Current(scope);
    const auto* value=settings_.count(scope)||themeSettings_.count(scope)?&current:nullptr;
    platform::windows::SetCompatibleStudio(scope,value);
    platform::windows::WidgetMaterialRuntime::SetStudioSettings(scope,value);
    const auto corner=corners_.find(scope);
    widget_corner::Set(scope,corner==corners_.end()?nullptr:&corner->second);
}

void GlassSettingsSession::ApplyAcrylic(uint32_t scope) const {
    const auto current=Acrylic(scope);
    SetAcrylicSettings(scope,acrylic_.count(scope)||themeAcrylic_.count(scope)?&current:nullptr);
}

widget_hover::Settings GlassSettingsSession::Hover(uint32_t scope) const {
    const auto found=hover_.find(scope);return found==hover_.end()?widget_hover::Default(scope):found->second;
}
void GlassSettingsSession::ApplyHover(uint32_t scope) const {
    const auto found=hover_.find(scope);widget_hover::Set(scope,found==hover_.end()?nullptr:&found->second);
}
void GlassSettingsSession::Restore() {
    auto previousAcrylic=std::move(acrylic_);
    auto previousThemeAcrylic=std::move(themeAcrylic_);
    auto previousSettings=std::move(settings_);auto previousThemes=std::move(themeSettings_);
    acrylic_.clear();themeAcrylic_.clear();themeSettings_.clear();
    settings_.clear();corners_.clear();hover_.clear();widget_hover::Clear();dirty_=false;
    theme_.reset();themeApplied_=true;themePreview_=false;outline_={};selection_outline::Set(outline_);
    std::string text;
    platform::windows::LocalSettingsFileStore files;
    if(!path_.empty()&&files.ReadBounded(path_,FileLimit,text)) {
        const auto document=Json::parse(text,nullptr,false);
        if(document.is_object()) {
            if(const auto theme=document.find("theme");theme!=document.end())theme_=DecodeTheme(*theme);
            if(const auto outline=document.find("outline");outline!=document.end())if(const auto value=DecodeOutline(*outline))outline_=*value;
            selection_outline::Set(outline_);
        }
        const auto components=document.is_object()?document.find("components"):document.end();
        if(document.is_object()&&components!=document.end()&&components->is_object())
            for(const auto& entry:components->items()) {
                const auto scope=ScopeOfKey(entry.key());
                if(scope==glass_scope::None)continue;
                const auto& value=entry.value();
                if(HasGlassSettings(value)) {
                    auto original=Decode(value);
                    // 1.0.1 stored the theme in place. Migrate only explicitly
                    // themed entries; old independent parameters that were
                    // not overwritten remain available.
                    if(original.themeTintEnabled) {
                        themeSettings_[scope]=original;original.themeTintEnabled=0;original.themeOpacity=1.f;
                        if(theme_) {
                            const auto color=ThemeColor(*theme_);
                            if(original.tintRed==static_cast<float>((color>>16)&255)&&original.tintGreen==static_cast<float>((color>>8)&255)&&original.tintBlue==static_cast<float>(color&255))original.tintRed=original.tintGreen=original.tintBlue=255.f;
                            if(std::abs(original.tintAlpha-.84f)<.001f)original.tintAlpha=LumeStudioSettingsDefaults.tintAlpha;
                            const float oldBlur=theme_->preset==1?1.f:theme_->preset==2?8.f:theme_->preset==6?12.f:4.f;
                            if(original.blurRadius==oldBlur)original.blurRadius=LumeStudioSettingsDefaults.blurRadius;
                            const float oldFrost=theme_->preset==4?80.f:theme_->preset==8?72.f:60.f;
                            if(original.frostBlur==oldFrost)original.frostBlur=LumeStudioSettingsDefaults.frostBlur;
                            if(original.frostBrightness==static_cast<float>(std::min(100u,theme_->brightness/2)))original.frostBrightness=LumeStudioSettingsDefaults.frostBrightness;
                        }
                    }
                    settings_[scope]=original;
                }
                if(const auto motion=value.find("hoverEffects");motion!=value.end())if(const auto settings=DecodeHover(*motion);settings&&!(*settings==widget_hover::Default(scope)))hover_[scope]=*settings;
                if(const auto corner=DecodeCorner(value))corners_[scope]=*corner;
                if(const auto acrylic=DecodeAcrylic(value)) {
                    auto original=*acrylic;
                    if(themeSettings_.count(scope)&&theme_){themeAcrylic_[scope]=original;if(original.color==ThemeColor(*theme_))original.color=AcrylicSettings{}.color;if(original.opacity==100u-theme_->transparency)original.opacity=AcrylicSettings{}.opacity;}
                    acrylic_[scope]=original;
                }
                if(const auto overlay=value.find("themeOverlay");overlay!=value.end()&&overlay->is_object()){
                    if(HasGlassSettings(*overlay))themeSettings_[scope]=Decode(*overlay);
                    if(const auto acrylic=DecodeAcrylic(*overlay))themeAcrylic_[scope]=*acrylic;
                }
            }
    }
    for(const auto& name:glass_scope::Names)Apply(name.scope);
    for(const auto& entry:previousSettings)Apply(entry.first);
    for(const auto& entry:previousThemes)Apply(entry.first);
    for(const auto& entry:settings_)Apply(entry.first);
    for(const auto& entry:themeSettings_)Apply(entry.first);
    for(const auto& entry:corners_)Apply(entry.first);
    for(const auto& entry:previousAcrylic)ApplyAcrylic(entry.first);
    for(const auto& entry:previousThemeAcrylic)ApplyAcrylic(entry.first);
    for(const auto& entry:acrylic_)ApplyAcrylic(entry.first);
    for(const auto& entry:themeAcrylic_)ApplyAcrylic(entry.first);
    for(const auto& entry:hover_)ApplyHover(entry.first);
}

void GlassSettingsSession::ResetScope(uint32_t scope) {
    ResetScope(scope,ResetTarget::All);
    if(hover_.erase(scope))dirty_=true;
    ApplyHover(scope);
}

void GlassSettingsSession::ResetScope(uint32_t scope, ResetTarget target) {
    if(scope==glass_scope::None)return;
    if(target!=ResetTarget::Acrylic) {
        if(settings_.erase(scope))dirty_=true;
        if(themeSettings_.erase(scope))dirty_=true;
        if(corners_.erase(scope))dirty_=true;
        Apply(scope);
    }
    if(target!=ResetTarget::Glass) {
        if(acrylic_.erase(scope))dirty_=true;
        if(themeAcrylic_.erase(scope))dirty_=true;
        ApplyAcrylic(scope);
    }
}

void GlassSettingsSession::CopyScope(uint32_t from,uint32_t to) {
    if(from==glass_scope::None||to==glass_scope::None||from==to)return;
    if(const auto found=settings_.find(from);found!=settings_.end())settings_[to]=found->second;else settings_.erase(to);
    if(const auto found=corners_.find(from);found!=corners_.end())corners_[to]=found->second;else corners_.erase(to);
    if(const auto found=acrylic_.find(from);found!=acrylic_.end())acrylic_[to]=found->second;else acrylic_.erase(to);
    if(const auto found=themeSettings_.find(from);found!=themeSettings_.end())themeSettings_[to]=found->second;else themeSettings_.erase(to);
    if(const auto found=themeAcrylic_.find(from);found!=themeAcrylic_.end())themeAcrylic_[to]=found->second;else themeAcrylic_.erase(to);
    if(const auto found=hover_.find(from);found!=hover_.end())hover_[to]=found->second;else hover_.erase(to);
    ApplyHover(to);
    dirty_=true;
    Apply(to);
    ApplyAcrylic(to);
}

void GlassSettingsSession::CopyIndependentScope(uint32_t from,uint32_t to) {
    if(from==glass_scope::None||to==glass_scope::None||from==to)return;
    CopyScope(from,to);
    // Material renderers fall back to the kind's palette when a per-slot
    // value is absent. Pin explicit defaults as well as customized values;
    // changing instance zero later must not silently change another card.
    settings_[to]=Stored(from);corners_[to]=Corner(from);acrylic_[to]=StoredAcrylic(from);
    dirty_=true;Apply(to);ApplyAcrylic(to);
}

bool GlassSettingsSession::Reset(std::string_view component) {
    return Reset(component,ResetTarget::All);
}

bool GlassSettingsSession::Reset(std::string_view component, ResetTarget target) {
    const auto scope=Shown(glass_scope::FromKey(component));
    if(scope==glass_scope::None)return false;
    const bool blur=Current(scope).blurGlassEnabled!=0;
    ResetScope(scope,target);
    // A shown instance's defaults are explicit so it cannot inherit its
    // parent theme or parent's independently tuned palette.
    if(target!=ResetTarget::Acrylic&&(blur&&target==ResetTarget::Glass||glass_scope::SlotOf(scope)!=0)){
        auto style=Stored(scope);style.blurGlassEnabled=blur&&target==ResetTarget::Glass?1u:0u;settings_[scope]=style;dirty_=true;Apply(scope);
    }
    if(target!=ResetTarget::Glass&&glass_scope::SlotOf(scope)!=0){acrylic_[scope]=AcrylicSettings{};dirty_=true;ApplyAcrylic(scope);}
    return true;
}

bool GlassSettingsSession::BlurGlass(std::string_view component) const {
    const auto scope=Shown(glass_scope::FromKey(component));return scope!=glass_scope::None&&Current(scope).blurGlassEnabled!=0;
}
bool GlassSettingsSession::SetBlurGlass(std::string_view component,bool enabled) {
    return SetBlurGlassScope(Shown(glass_scope::FromKey(component)),enabled);
}
bool GlassSettingsSession::SetBlurGlassScope(uint32_t scope,bool enabled) {
    if(scope==glass_scope::None||KeyOf(scope).empty())return false;
    const bool wasThemed=themeSettings_.count(scope)||themeAcrylic_.count(scope);
    const auto original=Stored(scope);
    if(!wasThemed&&(original.blurGlassEnabled!=0)==enabled&&(settings_.count(scope)||glass_scope::SlotOf(scope)==0))return true;
    // Keep explicit defaults for an added instance: absence would inherit
    // the parent's themed palette in the compatibility renderer.
    auto style=original;style.blurGlassEnabled=enabled?1u:0u;
    style.themeTintEnabled=0;style.themeOpacity=1.f;
    settings_[scope]=style;acrylic_[scope]=StoredAcrylic(scope);
    themeSettings_.erase(scope);themeAcrylic_.erase(scope);
    dirty_=true;Apply(scope);ApplyAcrylic(scope);return Flush();
}
bool GlassSettingsSession::Flush() {
    if(!dirty_)return !saveFailed_;
    if(path_.empty()){dirty_=false;return true;}
    Json components=Json::object();
    std::map<uint32_t,bool> stored;
    for(const auto& entry:settings_)stored[entry.first]=true;
    for(const auto& entry:corners_)stored[entry.first]=true;
    for(const auto& entry:acrylic_)stored[entry.first]=true;
    for(const auto& entry:themeSettings_)stored[entry.first]=true;
    for(const auto& entry:themeAcrylic_)stored[entry.first]=true;
    for(const auto& entry:hover_)stored[entry.first]=true;
    for(const auto& item:stored) {
        const auto scope=item.first;const auto key=KeyOf(scope);
        if(key.empty())continue;
        const auto found=settings_.find(scope);
        const auto corner=corners_.find(scope);
        auto entry=found==settings_.end()?Json::object():Encode(found->second,0);
        if(found!=settings_.end()&&found->second.blurGlassEnabled)entry["blurGlassEnabled"]=true;
        if(corner==corners_.end())entry.erase(CornerRadius);else entry[CornerRadius]=Rounded(corner->second);
        if(const auto acrylic=acrylic_.find(scope);acrylic!=acrylic_.end())EncodeAcrylic(entry,acrylic->second);
        if(const auto motion=hover_.find(scope);motion!=hover_.end())entry["hoverEffects"]=EncodeHover(motion->second);
        Json overlay=Json::object();
        if(const auto themed=themeSettings_.find(scope);themed!=themeSettings_.end()){
            overlay=Encode(themed->second,0);overlay.erase(CornerRadius);
            overlay["themeTintEnabled"]=themed->second.themeTintEnabled!=0;overlay["themeOpacity"]=Rounded(themed->second.themeOpacity);
            overlay["blurGlassEnabled"]=themed->second.blurGlassEnabled!=0;
        }
        if(const auto acrylic=themeAcrylic_.find(scope);acrylic!=themeAcrylic_.end())EncodeAcrylic(overlay,acrylic->second);
        if(!overlay.empty())entry["themeOverlay"]=std::move(overlay);
        components[key]=std::move(entry);
    }
    Json document{{"version",1},{"components",std::move(components)},{"outline",EncodeOutline(outline_)}};
    if(theme_)document["theme"]=EncodeTheme(*theme_);
    // Written beside the target and renamed over it: a failed write leaves the
    // old settings intact.
    platform::windows::LocalSettingsFileStore files;
    const auto pending=path_+".tmp";
    saveFailed_=!(files.Write(pending,document.dump(2))&&files.Rename(pending,path_));
    if(saveFailed_)files.Remove(pending);else dirty_=false;
    return !saveFailed_;
}

void GlassSettingsSession::ApplyTheme(const MaterialThemePreference& theme,bool final) {
    bool applyModes=!theme_||theme_->material!=theme.material||!themeApplied_;
    // An explicit global adjustment reclaims individually overridden scopes,
    // but repeated live previews of the same applied mode need no mode switch.
    for(const auto& name:glass_scope::Names)for(uint32_t slot=0;slot<glass_scope::LimitOf(name.scope);++slot)
        if(!themeSettings_.count(glass_scope::ForInstance(name.scope,slot)))applyModes=true;
    const bool unchanged=theme_&&EncodeTheme(*theme_)==EncodeTheme(theme)&&!applyModes;
    if(unchanged&&themePreview_){if(final){themePreview_=false;Flush();}return;}
    themePreview_=!final;
    // Scope changes are explicit, durable per component (including any already
    // created instance); the user's corner radii and all unrelated settings
    // remain exactly as they were. Future slots are prepared too.
    const auto color=ThemeColor(theme);
    const float opacity=(100.f-theme.transparency)/100.f;
    for(const auto& name:glass_scope::Names)for(uint32_t slot=0;slot<glass_scope::LimitOf(name.scope);++slot) {
        const auto scope=glass_scope::ForInstance(name.scope,slot);
        auto style=Stored(scope);
        style.tintRed=static_cast<float>((color>>16)&255);
        style.tintGreen=static_cast<float>((color>>8)&255);
        style.tintBlue=static_cast<float>(color&255);
        style.tintAlpha=.84f;style.themeTintEnabled=1;style.themeOpacity=opacity;
        style.blurGlassEnabled=theme.material==ThemeMaterial::Blur?1u:0u;
        if(style.blurGlassEnabled){style.blurGlassRed=style.tintRed;style.blurGlassGreen=style.tintGreen;style.blurGlassBlue=style.tintBlue;style.blurGlassOpacity=opacity;style.blurGlassSoftness=static_cast<float>(theme.detail);style.blurGlassBrightness=50.f;}
        style.frostBrightness=static_cast<float>(std::min(100u,theme.brightness/2));
        // Preview presets vary in both tint and material texture.
        if(theme.material==ThemeMaterial::Frosted)style.frostBlur=static_cast<float>(theme.detail);
        if(theme.material==ThemeMaterial::Liquid)style.refThickness=1.f+.79f*static_cast<float>(theme.detail);
        auto acrylic=StoredAcrylic(scope);acrylic.color=color;acrylic.opacity=100u-theme.transparency;
        if(theme.material==ThemeMaterial::Acrylic)acrylic.grain=theme.detail;
        for(const auto& [key,value]:theme.parameters){
            const auto parameter=key==BlurEdge?Json(value!=0):Json(value);
            if(theme.material==ThemeMaterial::Acrylic)SetAcrylicValue(acrylic,key,parameter);
            else SetValue(style,key,parameter);
        }
        themeSettings_[scope]=lume_studio_shape::Sanitized(style);
        themeAcrylic_[scope]=acrylic;
        Apply(scope);ApplyAcrylic(scope);
    }
    theme_=theme;
    // No global override of modes at launch: the normal component sessions
    // store their own material choice, so later individual edits remain valid.
    if(applyModes)themeApplied_=themeMaterial_&&themeMaterial_(theme.material);
    dirty_=true;if(final)Flush();
}

std::wstring GlassSettingsSession::State() const {
    Json components=Json::object(),variants=Json::object(),hoverEffects=Json::object();
    // Each component as the widget its settings page shows.
    for(const auto& name:glass_scope::Names) {
        const auto scope=Shown(name.scope);
        auto entry=Encode(Current(scope),Corner(scope));
        EncodeAcrylic(entry,Acrylic(scope));
        components[std::string(name.key)]=std::move(entry);
        variants[std::string(name.key)]=Current(scope).blurGlassEnabled!=0;
        hoverEffects[std::string(name.key)]=EncodeHover(Hover(scope));
    }
    const Json state{{"version",1},{"type","glass-settings-state"},{"components",std::move(components)},
        {"saved",!saveFailed_},{"theme",theme_?EncodeTheme(*theme_):Json(nullptr)},
        {"themeApplied",themeApplied_},{"outline",EncodeOutline(outline_)},{"variants",std::move(variants)},{"hoverEffects",std::move(hoverEffects)}};
    const auto encoded=state.dump(-1,' ',true);
    return {encoded.begin(),encoded.end()};
}

std::string GlassSettingsSession::CanvasRendererSnapshot() const {
    Json entries=Json::array();
    for(uint32_t kind=glass_scope::CanvasRing;kind<=glass_scope::CanvasGameCover;++kind)
        for(uint32_t slot=0;slot<glass_scope::LimitOf(kind);++slot){
            const auto scope=glass_scope::ForInstance(kind,slot);const auto current=Current(scope);
            auto entry=Encode(current,Corner(scope));
            entry["themeTintEnabled"]=current.themeTintEnabled!=0;
            entry["themeOpacity"]=Rounded(current.themeOpacity);
            entry["blurGlassEnabled"]=current.blurGlassEnabled!=0;
            EncodeAcrylic(entry,Acrylic(scope));
            entry["hoverEffects"]=EncodeHover(Hover(scope));
            entries.push_back(Json{{"scope",scope},{"value",std::move(entry)}});
        }
    return Json{{"version",1},{"entries",std::move(entries)},{"outline",EncodeOutline(outline_)}}.dump();
}
bool GlassSettingsSession::ApplyCanvasRendererSnapshot(std::string_view snapshot) {
    if(snapshot.empty()||snapshot.size()>128u*1024u)return false;
    auto doc=Json::parse(snapshot.begin(),snapshot.end(),nullptr,false);
    if(!doc.is_object()||doc.size()!=3||doc.value("version",0)!=1||!doc.contains("entries")||
       !doc["entries"].is_array()||doc["entries"].size()!=4+glass_scope::InstancesPerKind||!doc.contains("outline"))return false;
    const auto outline=DecodeOutline(doc["outline"]);if(!outline)return false;
    struct Entry{uint32_t scope;LumeStudioSettings glass;AcrylicSettings acrylic;float radius;widget_hover::Settings hover;};
    std::vector<Entry> decoded;
    for(const auto& entry:doc["entries"]){
        if(!entry.is_object()||entry.size()!=2||!entry.contains("scope")||!entry.contains("value")||!entry["value"].is_object())return false;
        const auto scope=BoundedInteger(entry["scope"],1000);if(!scope)return false;
        const auto kind=glass_scope::KindOf(*scope);
        if(kind<glass_scope::CanvasRing||kind>glass_scope::CanvasGameCover||glass_scope::SlotOf(*scope)>=glass_scope::LimitOf(kind)||
           glass_scope::ForInstance(kind,glass_scope::SlotOf(*scope))!=*scope||
           std::any_of(decoded.begin(),decoded.end(),[&](const Entry& e){return e.scope==*scope;}))return false;
        const auto radius=DecodeCorner(entry["value"]);const auto acrylic=DecodeAcrylic(entry["value"]);
        if(!radius||!acrylic)return false;
        const auto& value=entry["value"];
        auto motion=widget_hover::Default(*scope);
        if(value.contains("hoverEffects")){const auto settings=DecodeHover(value["hoverEffects"]);if(!settings)return false;motion=*settings;}
        decoded.push_back({*scope,Decode(value),*acrylic,*radius,motion});
    }
    // Runtime-only mirror: the main settings session is the sole file writer.
    for(const auto& entry:decoded){
        platform::windows::SetCompatibleStudio(entry.scope,&entry.glass);
        platform::windows::WidgetMaterialRuntime::SetStudioSettings(entry.scope,&entry.glass);
        platform::windows::SetAcrylicSettings(entry.scope,&entry.acrylic);
        widget_corner::Set(entry.scope,&entry.radius);
        widget_hover::Set(entry.scope,&entry.hover);
    }
    selection_outline::Set(*outline);return true;
}
std::optional<std::wstring> GlassSettingsSession::Handle(std::wstring_view raw) {
    if(raw.size()>4096||raw.find(L"glass-settings")==std::wstring_view::npos)return {};
    const auto message=Json::parse(raw,nullptr,false);
    if(!message.is_object()||!message.contains("scope")||message["scope"]!="glass-settings")return {};
    // From here on the message is ours: anything malformed is answered with the
    // real state, so the page puts its controls back.
    const auto text=[&](const char* key){
        const auto found=message.find(key);
        return found!=message.end()&&found->is_string()?found->get<std::string>():std::string{};
    };
    const auto version=message.find("version");
    if(version==message.end()||!version->is_number_integer()||*version!=1)return State();
    const auto action=text("action");
    if(action=="theme") {
        const auto settled=message.find("final");
        if(settled!=message.end()&&!settled->is_boolean())return State();
        const bool final=settled==message.end()||settled->get<bool>();
        if(const auto theme=DecodeTheme(message)){
            ApplyTheme(*theme,final);
            if(!final)return {};
        }
        return State();
    }
    if(action=="variant") {
        const auto component=text("component");const auto scope=Shown(glass_scope::FromKey(component));
        const auto value=message.find("blurGlass");
        if(scope!=glass_scope::None&&value!=message.end()&&value->is_boolean()){
            const bool enabled=value->get<bool>();
            if(!enabled||(variantMaterial_&&variantMaterial_(component,true)))SetBlurGlassScope(scope,enabled);
        }
        return State();
    }
    if(action=="hoverEffects"||action=="resetHoverEffects") {
        const auto scope=Shown(glass_scope::FromKey(text("component")));
        if(!widget_hover::HasDuration(scope)||KeyOf(scope).empty())return State();
        bool final=true;
        auto next=Hover(scope);
        if(action=="hoverEffects"){
            const auto value=message.find("value"),settled=message.find("final");
            if(message.size()!=7||value==message.end()||settled==message.end()||!settled->is_boolean()||!SetHoverValue(scope,next,text("key"),*value))return State();
            final=settled->get<bool>();
        }else{
            if(message.size()!=4)return State();
            next=widget_hover::Default(scope);
        }
        if(!(next==Hover(scope))){
            if(next==widget_hover::Default(scope))hover_.erase(scope);else hover_[scope]=next;
            dirty_=true;ApplyHover(scope);
            if(outlineChanged_)outlineChanged_();
        }
        if(!final)return {};
        Flush();return State();
    }
    if(action=="outline") {
        if(const auto next=DecodeOutline(message)) {
            outline_=*next;selection_outline::Set(outline_);dirty_=true;Flush();
            if(outlineChanged_)outlineChanged_();
        }
        return State();
    }
    if(action=="reset") {
        const auto target=text("target");
        if(message.contains("target")&&target!="glass"&&target!="acrylic")return State();
        Reset(text("component"),target=="acrylic"?ResetTarget::Acrylic:target=="glass"?ResetTarget::Glass:ResetTarget::All);
        Flush();
        return State();
    }
    if(action=="set") {
        const auto scope=Shown(glass_scope::FromKey(text("component")));
        const auto value=message.find("value");
        const auto last=message.find("final");
        const bool settled=last==message.end()||!last->is_boolean()||last->get<bool>();
        if(scope==glass_scope::None||value==message.end())return State();
        const auto key=text("key");
        auto acrylic=StoredAcrylic(scope);
        if(SetAcrylicValue(acrylic,key,*value)) {
            acrylic_[scope]=acrylic;
            if(auto overlay=themeAcrylic_.find(scope);overlay!=themeAcrylic_.end())SetAcrylicValue(overlay->second,key,*value);
            dirty_=true;
            ApplyAcrylic(scope);
        } else if(key==CornerRadius) {
            if(!value->is_number()||!(value->get<float>()>=widget_corner::Minimum&&value->get<float>()<=widget_corner::Maximum))return State();
            corners_[scope]=value->get<float>();
            dirty_=true;
            Apply(scope);
        } else {
            auto next=Stored(scope);
            if(!SetValue(next,key,*value))return State();
            settings_[scope]=next;
            if(auto overlay=themeSettings_.find(scope);overlay!=themeSettings_.end())SetValue(overlay->second,key,*value);
            dirty_=true;
            Apply(scope);
        }
        if(!settled)return {};  // Still dragging: the engine follows, the file and the page wait.
        Flush();
    }
    return State();
}

}  // namespace lume::shell
