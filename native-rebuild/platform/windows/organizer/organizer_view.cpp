#include "platform/windows/organizer/organizer_view.h"
#include "platform/windows/organizer/organizer_motion.h"
#include "platform/windows/organizer/organizer_text.h"
#include "platform/windows/widget_ui/text_fit.h"
#include "platform/windows/material/selection_outline.h"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace lume::platform::windows {
namespace {
bool Contains(WidgetRect r,float x,float y){
    return r.width>0&&r.height>0&&x>=r.x&&y>=r.y&&x<r.x+r.width&&y<r.y+r.height;
}
bool Intersects(WidgetRect a,WidgetRect b){
    return a.width>0&&a.height>0&&b.width>0&&b.height>0&&
        a.x<b.x+b.width&&a.x+a.width>b.x&&a.y<b.y+b.height&&a.y+a.height>b.y;
}
bool IsAutomaticNewEntriesCollection(const organizer::Collection& collection){
    return collection.id==organizer::NewEntriesDefaultCollectionId||
        collection.title==organizer::NewEntriesFallbackTitle;
}
std::vector<std::size_t> Visible(const organizer::Collection& collection,const OrganizerViewState& view){
    if(view.filtered){
        // A search/category change can leave a drag preview from a different
        // set. Only honor the preview when it contains exactly the visible items.
        if(view.order.empty()||view.order==view.visible||view.order.size()!=view.visible.size())
            return view.visible;
        std::vector<unsigned char> remaining(collection.items.size(),0);
        for(const auto index:view.visible){
            if(index>=remaining.size()||remaining[index])return view.visible;
            remaining[index]=1;
        }
        for(const auto index:view.order){
            if(index>=remaining.size()||!remaining[index])return view.visible;
            remaining[index]=0;
        }
        return view.order;
    }
    if(!view.order.empty())return view.order;
    std::vector<std::size_t> result(collection.items.size());
    std::iota(result.begin(),result.end(),0);
    return result;
}
void Outline(WidgetCanvas& canvas,WidgetRect r,float radius,float alpha,float thickness,std::uint32_t rgb=0xffffff){
    // Stroke the original SVG shape without filling its transparent interior.
    constexpr float pi=3.14159265358979323846f;
    const float cx[]={r.x+r.width-radius,r.x+r.width-radius,r.x+radius,r.x+radius};
    const float cy[]={r.y+radius,r.y+r.height-radius,r.y+r.height-radius,r.y+radius};
    float firstX=0,firstY=0,previousX=0,previousY=0;
    for(unsigned corner=0;corner<4;++corner)for(unsigned step=0;step<=12;++step){
        const float angle=(-.5f+static_cast<float>(corner)*.5f+static_cast<float>(step)/24)*pi;
        const float x=cx[corner]+std::cos(angle)*radius,y=cy[corner]+std::sin(angle)*radius;
        if(!corner&&!step){firstX=x;firstY=y;}
        else canvas.Line(previousX,previousY,x,y,rgb,alpha,thickness);
        previousX=x;previousY=y;
    }
    canvas.Line(previousX,previousY,firstX,firstY,rgb,alpha,thickness);
}
void SearchGlyph(WidgetCanvas& canvas,WidgetRect r,float opacity){
    const float x=r.x+(r.width-16)/2,y=r.y+(r.height-16)/2;
    constexpr float scale=16.f/24,stroke=1.7f*scale;
    Outline(canvas,{x+4*scale,y+4*scale,13*scale,13*scale},6.5f*scale,.88f*opacity,stroke);
    canvas.Line(x+16*scale,y+16*scale,x+21*scale,y+21*scale,0xffffff,.88f*opacity,stroke);
    for(const float end:{16.f,21.f})
        canvas.Rounded({x+end*scale-stroke/2,y+end*scale-stroke/2,stroke,stroke},stroke/2,0xffffff,.88f*opacity);
}
void Name(WidgetCanvas& canvas,const std::wstring& text,WidgetRect r,float size,WidgetTextAlign align,
          bool centerVertically,WidgetTextWeight weight=WidgetTextWeight::Normal){
    if(r.width<=0||r.height<=0)return;
    if(centerVertically&&canvas.MeasureText(text,size,weight)<=r.width){
        canvas.Text(text,r,size,0xffffff,1,weight,align);
        return;
    }
    const float textHeight=canvas.MeasureWrappedText(text,r.width,size,weight,align);
    if(centerVertically)r.y+=std::max(0.f,(r.height-textHeight)/2);
    canvas.WrappedText(text,r,size,0xffffff,1,weight,align,textHeight>r.height);
}
constexpr float HeaderNameHeight=38.f;
constexpr float GridNameHeight=46.f;
float GridNameTop(float scale){return 52.5f*scale+5;}
void Fallback(WidgetCanvas& canvas,WidgetRect r,organizer::ItemKind kind){
    const auto rgb=kind==organizer::ItemKind::Folder?0xe9c366u:0xe6edf9u;
    canvas.Rounded({r.x+r.width*.16f,r.y+r.height*.08f,r.width*.68f,r.height*.84f},r.width*.14f,rgb,.95f);
    if(kind!=organizer::ItemKind::Folder)for(unsigned row=0;row<3;++row)
        canvas.Line(r.x+r.width*.32f,r.y+r.height*(.37f+row*.15f),
            r.x+r.width*(row==2?.55f:.68f),r.y+r.height*(.37f+row*.15f),0x8b9aba,.95f,1.5f);
}
WidgetRect IconBounds(WidgetRect r,bool collapsed,bool list,float scale=1,float lift=0,const WidgetRect* viewport=nullptr,
    float iconScale=1,bool showNames=true){
    WidgetRect icon=collapsed?WidgetRect{r.x+6,r.y+6,40,40}:
        list?WidgetRect{r.x+9,r.y+(r.height-24*iconScale)/2,24*iconScale,24*iconScale}:
        WidgetRect{r.x+(r.width-44*iconScale)/2,r.y+(showNames?8.5f*iconScale:0.f),44*iconScale,44*iconScale};
    const float growth=icon.width*(scale-1);
    icon.x-=growth/2;icon.y-=growth/2+lift;icon.width+=growth;icon.height+=growth;
    // 整格可见时只约束图标绘制范围；部分行和浮动拖动项仍按真实位置裁切。
    if(viewport&&(scale!=1||lift!=0)&&r.x>=viewport->x&&r.y>=viewport->y&&
        r.x+r.width<=viewport->x+viewport->width&&r.y+r.height<=viewport->y+viewport->height&&
        icon.width<=viewport->width&&icon.height<=viewport->height){
        icon.x=std::clamp(icon.x,viewport->x,viewport->x+viewport->width-icon.width);
        icon.y=std::clamp(icon.y,viewport->y,viewport->y+viewport->height-icon.height);
    }
    return icon;
}
// Full small raised glass card: icon and permanent filename share the
// same body as Dynamic Storage Box. The caller clips to its exclusive slot.
void HoverPlaque(WidgetCanvas& canvas,WidgetRect tile,float strength){
    strength=std::clamp(strength,0.f,1.f);
    if(strength<=.005f||tile.width<4||tile.height<4)return;
    const float corner=std::clamp(std::min(tile.width,tile.height)*.18f,3.f,10.f);
    for(int i=3;i>=1;--i){
        const float spread=static_cast<float>(i)*1.5f;
        canvas.Rounded({tile.x-spread,tile.y+2-spread,tile.width+2*spread,tile.height+2*spread},
            corner+spread,0x102230,.045f*strength);
    }
    canvas.Rounded(tile,corner,0xf6fbff,.37f*strength);
    canvas.Rounded({tile.x+1.3f,tile.y+1.3f,std::max(0.f,tile.width-2.6f),std::max(0.f,tile.height-2.6f)},
        std::max(2.f,corner-1),0xb5cbd8,.22f*strength);
    canvas.Line(tile.x+corner,tile.y+1,tile.x+tile.width-corner,tile.y+1,0xffffff,.86f*strength,1.2f);
    canvas.Line(tile.x+corner,tile.y+tile.height-1,tile.x+tile.width-corner,tile.y+tile.height-1,
        0x243948,.33f*strength,1);
    const auto outline=selection_outline::Get();
    if(outline.mode!=selection_outline::Mode::Off)
        canvas.Outline({tile.x+.7f,tile.y+.7f,tile.width-1.4f,tile.height-1.4f},std::max(2.f,corner-.7f),
            outline.colorA,outline.mode==selection_outline::Mode::Solid?outline.colorA:outline.colorB,.88f*strength,1.2f);
}
WidgetRect Intersect(WidgetRect a,WidgetRect b){
    const float x=std::max(a.x,b.x),y=std::max(a.y,b.y);
    return {x,y,std::max(0.f,std::min(a.x+a.width,b.x+b.width)-x),
        std::max(0.f,std::min(a.y+a.height,b.y+b.height)-y)};
}
void SelectionMarker(WidgetCanvas& canvas,WidgetRect icon){
    // Multiselect/keyboard focus is still visible, but never pins a glass tile.
    const float size=std::clamp(icon.width*.23f,6.f,10.f);
    const WidgetRect mark{icon.x+icon.width-size,icon.y+1,size,size};
    canvas.Ellipse(mark,0x263744,.90f);
    canvas.Line(mark.x+size*.23f,mark.y+size*.53f,mark.x+size*.43f,mark.y+size*.73f,
        0xffffff,.96f,1.f);
    canvas.Line(mark.x+size*.43f,mark.y+size*.73f,mark.x+size*.77f,mark.y+size*.30f,
        0xffffff,.96f,1.f);
}
void CountBadge(WidgetCanvas& canvas,WidgetRect icon,std::size_t count,WidgetRect clip){
    if(!count||clip.width<24||clip.height<20)return;
    const auto text=std::to_wstring(count);
    const float width=std::min(clip.width,std::max(24.f,canvas.MeasureText(text,11,WidgetTextWeight::Semibold)+12));
    const WidgetRect badge{std::clamp(icon.x+icon.width-10,clip.x,clip.x+clip.width-width),
        std::clamp(icon.y+icon.height-12,clip.y,clip.y+clip.height-20),width,20};
    canvas.Rounded(badge,7,0x246de0,.98f);
    Outline(canvas,{badge.x+.5f,badge.y+.5f,badge.width-1,badge.height-1},6.5f,.65f,1);
    canvas.Text(text,badge,11,0xffffff,1,WidgetTextWeight::Semibold,WidgetTextAlign::Center);
}
}
// Estimate the single-line width here so hit rectangles stay stable without a
// canvas. The tab can use two lines if it reaches the strip width.
float OrganizerTabWidth(const std::wstring& name){
    float text=0;
    for(const auto c:name){
        if(c>=0xdc00&&c<=0xdfff)continue;
        text+=c>=0x2e80?13.f:(c==L' '?3.6f:(c>=L'A'&&c<=L'Z')?8.4f:7.f);
    }
    return std::max(56.f,text+24);
}
static bool IsCollapsed(const organizer::Collection& collection,const OrganizerViewState& view){
    return collection.mode==organizer::Mode::Collapsed&&!view.temporaryExpanded&&!view.folding;
}
static void SearchGeometry(OrganizerLayout& result,float width,const OrganizerViewState& view){
    result.search=width<200?WidgetRect{width-66,22,26,28}:WidgetRect{width-78,22,28,28};
    if(view.searchOpen)result.searchInput={28,63,std::max(0.f,width-56),30};
}
static WidgetRect HeaderMix(WidgetRect a,WidgetRect b,float u){
    return {a.x+(b.x-a.x)*u,a.y+(b.y-a.y)*u,
        a.width+(b.width-a.width)*u,a.height+(b.height-a.height)*u};
}
static void HeaderTabs(OrganizerLayout& result,const OrganizerViewState& view,bool keepActive){
    float x=0;
    for(const auto& name:view.tabs){
        const float w=std::min(OrganizerTabWidth(name),result.tabStrip.width);
        result.tabs.push_back({result.tabStrip.x+x,result.tabStrip.y,w,HeaderNameHeight});
        x+=w+4;
    }
    result.maxTabScroll=std::max(0.f,x-4-result.tabStrip.width);
    float scroll=std::clamp(view.tabScroll,0.f,result.maxTabScroll);
    if(keepActive&&!view.liftedTab&&view.activeTab<result.tabs.size()){
        // During folding the actual visible strip narrows each frame. Keep
        // the active tab in that same interpolated strip, rather than waiting
        // for SyncTabs after the real HWND changes width.
        const auto active=result.tabs[view.activeTab];
        const auto left=active.x-result.tabStrip.x,right=left+active.width;
        if(left<scroll)scroll=left;
        else if(right>scroll+result.tabStrip.width)scroll=right-result.tabStrip.width;
        scroll=std::clamp(scroll,0.f,result.maxTabScroll);
    }
    result.appliedTabScroll=scroll;
    for(auto& tab:result.tabs)tab.x-=scroll;
    result.title={};
    if(view.activeTab<result.tabs.size())result.title=result.tabs[view.activeTab];
}
OrganizerLayout LayoutOrganizer(float width,float height,const organizer::Collection& collection,const OrganizerViewState& view){
    OrganizerLayout result;
    result.collapsed=IsCollapsed(collection,view);
    const float foldedWidth=std::min(width,static_cast<float>(OrganizerCollapsedWidth));
    const float foldedHeight=std::min(height,static_cast<float>(OrganizerCollapsedHeight));
    const float foldedTop=std::max(0.f,(foldedHeight-HeaderNameHeight)/2);
    const WidgetRect foldedTitle{40,foldedTop,std::max(0.f,foldedWidth-82),HeaderNameHeight};
    const WidgetRect foldedButton{foldedWidth-36,(foldedHeight-28)/2,28,28};
    const WidgetRect foldedIcon{12,(foldedHeight-16)/2,16,16};
    if(result.collapsed){
        // A resize can dispatch a paint while the expanded HWND dimensions
        // are still being retired. A collapsed header always uses strip
        // dimensions, never the middle of the old full-height window.
        result.header={0,0,foldedWidth,foldedHeight};
        result.fold=foldedButton;result.title=foldedTitle;result.headerIcon=foldedIcon;
        if(view.tabs.size()>1){result.tabStrip=foldedTitle;HeaderTabs(result,view,false);}
        return result;
    }
    const auto indices=Visible(collection,view);
    result.title={49,17,std::max(0.f,width-132),HeaderNameHeight};
    SearchGeometry(result,width,view);
    result.fold={width-44,22,28,28};
    if(width<200){result.title={12,17,std::max(0.f,width-82),HeaderNameHeight};result.fold={width-35,22,28,28};}
    const float u=std::clamp(view.unfold,0.f,1.f);
    result.title=HeaderMix(foldedTitle,result.title,u);
    result.fold=HeaderMix(foldedButton,result.fold,u);
    result.headerIcon=HeaderMix(foldedIcon,{24,28,16,16},u);
    result.header={0,0,width,58};
    if(view.tabs.size()>1){
        // 标签替代标题：位于网格图标与搜索之间，超出宽度时横向滚动。
        result.tabStrip={46,17,std::max(0.f,width-46-84),HeaderNameHeight};
        if(width<200)result.tabStrip={12,17,std::max(0.f,width-82),HeaderNameHeight};
        result.tabStrip=HeaderMix(foldedTitle,result.tabStrip,u);
        HeaderTabs(result,view,u<1.f||view.folding);
    }
    const float filterY=(view.searchOpen?101.f:59.f);
    const float side=width>=240?15.f:6.f;
    const auto count=view.filterGroups.size()+1;
    const auto filterColumns=std::min(count,std::max<std::size_t>(5,static_cast<std::size_t>(std::max(0.f,width-2*side)/56)));
    result.filterMenu={width-side-23.f,filterY,23.f,24.f};
    const float filterWidth=std::max(1.f,(width-2*side-24.f)/static_cast<float>(filterColumns));
    for(std::size_t i=0;i<count;++i)result.filters.push_back({side+static_cast<float>(i%filterColumns)*filterWidth,
        filterY+static_cast<float>(i/filterColumns)*25,filterWidth-1,24.f});
    const float top=filterY+33.f+static_cast<float>((count-1)/filterColumns)*25;
    // The icons are cut off this far above the panel's lower edge: a little
    // less than the side margin (21). It used to be 51, which cut a row off
    // while it was still well inside the glass.
    constexpr float bottomMargin=18;
    result.viewport={21,top-2,std::max(0.f,width-42),std::max(0.f,height-(top-2)-bottomMargin)};
    const bool list=collection.layout==organizer::Layout::List;
    const float iconScale=static_cast<float>(std::clamp(collection.iconScale,50,120))/100;
    const float cellWidth=list?result.viewport.width:
        std::min(result.viewport.width,44.f*iconScale);
    const float cellHeight=list?std::max(42.f,42.f*iconScale):
        collection.showNames?GridNameTop(iconScale)+GridNameHeight+3:44.f*iconScale;
    const float columnGap=static_cast<float>(collection.iconSpacing);
    const float rowGap=static_cast<float>(collection.iconRowSpacing)*(list?.5f:1.f);
    const std::size_t columns=list?1:std::max<std::size_t>(1,std::min<std::size_t>(indices.size(),
        static_cast<std::size_t>(std::max(1.f,std::floor((result.viewport.width+columnGap)/(cellWidth+columnGap))))));
    const auto rows=(indices.size()+columns-1)/columns;
    const float contentHeight=rows?static_cast<float>(rows)*(cellHeight+rowGap)-rowGap:0;
    result.maxScroll=std::max(0.f,contentHeight+6-result.viewport.height);
    const float scroll=std::clamp(view.scroll,0.f,result.maxScroll);
    const float gridWidth=static_cast<float>(columns)*cellWidth+static_cast<float>(columns-1)*columnGap;
    const float gridLeft=list?result.viewport.x:result.viewport.x+std::max(0.f,(result.viewport.width-gridWidth)/2);
    for(std::size_t i=0;i<indices.size();++i){
        const float x=gridLeft+static_cast<float>(i%columns)*(cellWidth+columnGap);
        const float y=top+static_cast<float>(i/columns)*(cellHeight+rowGap)-scroll;
        const WidgetRect cell{x,y,cellWidth,cellHeight};
        result.cells.push_back({indices[i],cell});
    }
    return result;
}
std::vector<LumeMaterialPanel> OrganizerSearchPanels(const OrganizerLayout& layout,const OrganizerViewState& view){
    if(layout.collapsed||view.unfold<=0.f)return {};
    auto button=layout.search;
    const float inset=(1-view.unfold)*button.height/2;
    button.x+=inset;button.y+=inset;button.width-=2*inset;button.height-=2*inset;
    std::vector<LumeMaterialPanel> panels{{button.x,button.y,button.width,button.height,-1}};
    if(view.searchOpen){
        const auto input=layout.searchInput;
        const float height=input.height+4;
        panels.push_back({input.x-6,input.y-2,input.width+12,height,height/2});
    }
    return panels;
}
std::vector<LumeMaterialPanel> OrganizerSearchPanels(float width,const organizer::Collection& collection,const OrganizerViewState& view){
    OrganizerLayout geometry;
    geometry.collapsed=IsCollapsed(collection,view);
    SearchGeometry(geometry,width,view);
    return OrganizerSearchPanels(geometry,view);
}
void DrawOrganizer(WidgetCanvas& canvas,float width,float height,const organizer::Collection& collection,
    std::optional<std::size_t> hover,const OrganizerImage& image,const OrganizerViewState& view,const OrganizerMotionFrame* motion,
    const OrganizerLayout* geometry){
    const auto computed=geometry?OrganizerLayout{}:LayoutOrganizer(width,height,collection,view);
    const auto& layout=geometry?*geometry:computed;
    if(view.mergeTarget||(layout.collapsed&&view.dropTarget)){
        // 另一个收纳拖到这里松手即合并为标签。
        const float inset=layout.collapsed?2.f:8.f,radius=layout.collapsed?8.f:18.f;
        canvas.Rounded({inset,inset,width-2*inset,height-2*inset},radius,0x8bc8ff,.10f);
        Outline(canvas,{inset+.5f,inset+.5f,width-2*inset-1,height-2*inset-1},radius-.5f,.85f,1.6f);
    }
    if(!layout.tabs.empty()){
        // Renaming covers the whole strip with a translucent editor.
        if(!view.titleEditing&&canvas.PushClip(layout.tabStrip)){
            for(std::size_t i=0;i<layout.tabs.size()&&i<view.tabs.size();++i){
                const auto r=layout.tabs[i];
                const bool active=i==view.activeTab,lifted=view.liftedTab&&*view.liftedTab==i;
                const bool hot=(view.hoverTab&&*view.hoverTab==i)||(view.dropTab&&*view.dropTab==i);
                if(lifted)canvas.Rounded(r,9,0x8bc8ff,.30f);
                else if(active||hot)canvas.Rounded(r,9,0xffffff,active?.16f:.08f);
                if(lifted||(view.dropTab&&*view.dropTab==i))
                    Outline(canvas,{r.x+.5f,r.y+.5f,r.width-1,r.height-1},8.5f,lifted?.95f:.8f,lifted?1.6f:1.2f);
                Name(canvas,view.tabs[i],{r.x+10,r.y,r.width-20,r.height},13,WidgetTextAlign::Center,true);
            }
            if(view.tabInsert){
                // Insertion bar between tabs where the lifted tab will land.
                const auto slot=std::min(*view.tabInsert,layout.tabs.size());
                const auto& edge=slot<layout.tabs.size()?layout.tabs[slot]:layout.tabs.back();
                const float x=slot<layout.tabs.size()?edge.x-2.f:edge.x+edge.width+1.f;
                canvas.Rounded({x-1.5f,edge.y+3,3,edge.height-6},1.5f,0x8bc8ff,1);
            }
            canvas.PopClip();
        }
    }else{
        auto title=layout.title;title.x+=4;title.width-=8;
        if(!view.titleEditing){
            const auto weight=layout.collapsed||width<200?WidgetTextWeight::Normal:WidgetTextWeight::Semibold;
            Name(canvas,OrganizerWide(collection.title),title,14,WidgetTextAlign::Left,true,weight);
        }
    }
    if(layout.collapsed||width>=200){
        constexpr float scale=16.f/24;
        const float x=layout.headerIcon.x,y=layout.headerIcon.y;
        for(unsigned i=0;i<4;++i){
            const WidgetRect cell{x+(3+static_cast<float>(i%2)*11)*scale,
                y+(3+static_cast<float>(i/2)*11)*scale,7*scale,7*scale};
            Outline(canvas,cell,2*scale,.8f,1.6f*scale);
        }
    }
    // A folded organizer is only its title/tab bar. Ignore any motion frame
    // retained from the expanded view and never ask for item icons here.
    {
        const auto r = layout.fold;
        const float x=r.x+r.width*.5f,y=r.y+r.height*.5f;
        const float sign=layout.collapsed?1.f:-1.f;
        canvas.Rounded(r,9,0x0f243a,.32f);
        canvas.Line(x-5,y-2*sign,x,y+2*sign,0xffffff,1.f,1.8f);
        canvas.Line(x,y+2*sign,x+5,y-2*sign,0xffffff,1.f,1.8f);
    }
    if(layout.collapsed)return;
    SearchGlyph(canvas,layout.search,view.unfold);
    if(view.searchOpen){
        if(!view.searchEditing){
            if(view.query.empty())canvas.Text(L"搜索名称或关键词",layout.searchInput,12,0xffffff,.6f,false,WidgetTextAlign::Center);
            else canvas.Text(OrganizerWide(view.query),layout.searchInput,12,0xffffff,1,false,WidgetTextAlign::Center);
        }
    }
    for(std::size_t i=0;i<layout.filters.size();++i){
        const auto slot=layout.filters[i];
        const auto id=i?view.filterGroups[i-1].id:0;
        const bool active=view.category==id;
        const wchar_t* labels[]={L"全部",width<236?L"目录":L"文件夹",L"软件",L"游戏",L"其他"};
        if(id&&id==view.overCategory)Outline(canvas,{slot.x+.5f,slot.y+.5f,slot.width-1,slot.height-1},7,.9f,1.f);
        if(active||(id&&id==view.liftedCategory))canvas.Rounded(slot,8,0x2279cb,.78f*view.unfold);
        if(!id||id!=view.editingCategory){
            const auto shortFolders=i&&width<236&&id==1&&view.filterGroups[i-1].title==u8"\u6587\u4ef6\u5939";
            auto name=i&&!shortFolders?OrganizerWide(view.filterGroups[i-1].title):std::wstring(labels[shortFolders?1:0]);
            const float textSize=width<210?10.f:12.f;
            name=FitText(canvas,std::move(name),std::max(1.f,slot.width-4.f),textSize);
            canvas.Text(name,slot,textSize,0xffffff,view.unfold*(active?1.f:.89f),active,WidgetTextAlign::Center);
        }
    }
    if(!layout.filters.empty()){
        canvas.Rounded(layout.filterMenu,8,0xffffff,.13f*view.unfold);
        canvas.Text(L"\u22ef",layout.filterMenu,16.f,0xffffff,view.unfold,true,WidgetTextAlign::Center);
    }
    if(layout.cells.empty()&&!layout.collapsed){
        if(view.filtered)canvas.Text(L"没有找到匹配的项目",{29,layout.viewport.y+30,width-58,16},12,0xffffff,.7f,false,WidgetTextAlign::Center);
        else{
            const float center=(height+70)/2;
            Outline(canvas,{width/2-16,center-43.5f,32,32},10,.5f,1.3f);
            canvas.Line(width/2-7,center-27.5f,width/2+7,center-27.5f,0xffffff,.5f,1.3f);
            canvas.Line(width/2,center-34.5f,width/2,center-20.5f,0xffffff,.5f,1.3f);
            if(IsAutomaticNewEntriesCollection(collection)){
                canvas.Text(L"自动收纳桌面新项目",{24,center+8.5f,width-48,19},14,0xffffff,.83f,WidgetTextWeight::Medium,WidgetTextAlign::Center);
                canvas.Text(L"开启“自动收纳新图标”后，新出现的桌面项目会自动收集到这里",{24,center+36.5f,width-48,15},11,0xffffff,.5f,false,WidgetTextAlign::Center);
            }else{
                canvas.Text(L"把图标放进来",{24,center+8.5f,width-48,19},14,0xffffff,.83f,WidgetTextWeight::Medium,WidgetTextAlign::Center);
                canvas.Text(L"拖入快捷方式、文件或文件夹",{24,center+36.5f,width-48,15},11,0xffffff,.5f,false,WidgetTextAlign::Center);
            }
        }
    }
    if(!canvas.PushClip(layout.viewport))return;
    const bool list=collection.layout==organizer::Layout::List;
    const float iconScale=static_cast<float>(std::clamp(collection.iconScale,50,120))/100;
    if(motion){
        if(motion->external&&motion->feedback>0){
            canvas.Rounded(layout.viewport,8,0x8bc8ff,.10f*motion->feedback);
            const auto v=layout.viewport;
            Outline(canvas,{v.x+1,v.y+1,v.width-2,v.height-2},7,.8f*motion->feedback,1.5f);
        }
        for(const auto& slot:motion->slots){
            if(!Intersects(slot,layout.viewport))continue;
            canvas.Rounded(slot,8,0x8bc8ff,.075f*motion->feedback);
            Outline(canvas,{slot.x+2,slot.y+2,slot.width-4,slot.height-4},7,.45f*motion->feedback,1.2f);
        }
    }
    const auto drawCell=[&](std::size_t index,WidgetRect r,float scale,float lift,bool floating,float highlight=0,bool showName=true){
        if(index>=collection.items.size())return;
        // Shell extraction belongs to OrganizerIconCache, never this paint path.
        const bool selected=std::find(view.selection.begin(),view.selection.end(),index)!=view.selection.end();
        const bool hot=hover&&*hover==index,chosen=selected||(view.selected&&*view.selected==index);
        const auto& item=collection.items[index];
        const bool named=!layout.collapsed&&showName&&collection.showNames;
        const bool hoverEligible=!floating&&(!motion||(!motion->external&&motion->count==0&&!motion->marquee));
        const float raised=hoverEligible?(motion?highlight:(hot?1.f:0.f)):0.f;
        const float sideGap=list?0.f:std::clamp(static_cast<float>(collection.iconSpacing),0.f,8.f);
        const float rowGap=std::clamp(static_cast<float>(collection.iconRowSpacing)*(list?.5f:1.f),0.f,8.f);
        const WidgetRect exclusive{r.x-sideGap,r.y-rowGap,r.width+2*sideGap,r.height+2*rowGap};
        const auto clipped=Intersect(exclusive,layout.viewport);
        // If the user explicitly chooses zero spacing, don't paint the
        // enlarged artwork inside a neighboring item's ordinary rectangle.
        float artScale=scale;
        if(raised>.005f&&!list){
            const float baseIcon=44.f*iconScale;
            artScale=std::min(scale,std::max(1.f,clipped.width/baseIcon));
        }
        const auto icon=IconBounds(r,layout.collapsed,list,artScale,lift,
            motion&&!floating?&layout.viewport:nullptr,iconScale,collection.showNames);
        if(!Intersects(r,layout.viewport)&&(!motion||!Intersects(icon,layout.viewport)))return;
        const auto labelName=named?OrganizerWide(item.name):std::wstring{};
        const auto align=list?WidgetTextAlign::Left:WidgetTextAlign::Center;
        float size=list?14.f:11.f;
        WidgetRect label=list?WidgetRect{r.x+21+24*iconScale,r.y+1,r.width-38-24*iconScale,r.height-2}:
            WidgetRect{r.x+3,r.y+GridNameTop(iconScale),r.width-6,std::min(GridNameHeight,r.height-GridNameTop(iconScale))};
        bool hoverClip=false;
        if(raised>.005f&&clipped.width>=4&&clipped.height>=4){
            // Font and glass move with the same raised icon. Reduced motion
            // has scale=1 and lift=0, so it only shows the static glass card.
            const float zoom=1.f+std::clamp((artScale-1.f)/.16f,0.f,1.f)*.09f;
            size*=zoom;
            if(named){
                if(list){
                    label.y-=lift;
                    label.height*=zoom;
                    label.x+=std::max(0.f,(artScale-1.f)*12.f*iconScale);
                    label.width=std::max(0.f,r.x+r.width-17.f-label.x);
                }else{
                    const float growth=44.f*iconScale*(artScale-1.f);
                    const float labelWidth=std::min(exclusive.width-4.f,label.width*zoom);
                    label.x=r.x+(r.width-labelWidth)/2;label.width=std::max(0.f,labelWidth);
                    label.y=std::max(label.y-lift+growth/2,icon.y+icon.height+4.f);
                    label.height=std::max(0.f,std::min(GridNameHeight*zoom,exclusive.y+exclusive.height-2.f-label.y));
                }
            }
            // Do not extend the card into unused reserved wrapped-name
            // space; fit its body to the icon and the actual visible name.
            const float labelInk=named&&label.width>0&&label.height>0?
                std::min(label.height,std::max(size*1.25f,canvas.MeasureWrappedText(labelName,label.width,size,WidgetTextWeight::Normal,align))):0.f;
            float left=icon.x-2.5f,top=icon.y-2.5f,right=icon.x+icon.width+2.5f,bottom=icon.y+icon.height+2.5f;
            if(named&&labelInk>0){
                left=std::min(left,label.x-2.f);right=std::max(right,label.x+label.width+2.f);
                bottom=std::max(bottom,label.y+(list?label.height:labelInk)+3.f);
            }
            if(list){left=std::min(left,r.x+1.f);right=std::max(right,r.x+r.width-1.f);top=std::min(top,r.y-lift+1.f);bottom=std::max(bottom,r.y+r.height-lift-1.f);}
            const WidgetRect bounds{clipped.x+.7f,clipped.y+.7f,std::max(0.f,clipped.width-1.4f),std::max(0.f,clipped.height-1.4f)};
            const auto card=Intersect({left,top,right-left,bottom-top},bounds);
            hoverClip=canvas.PushClip(clipped);
            if(hoverClip)HoverPlaque(canvas,card,raised);
        }
        if(!canvas.ImageBitmap(image?image(item):nullptr,icon))Fallback(canvas,icon,item.kind);
        if(chosen&&!floating)SelectionMarker(canvas,icon);
        if(named)Name(canvas,labelName,label,size,align,list);
        if(hoverClip)canvas.PopClip();
    };
    if(motion){
        const auto primary=std::find_if(motion->cells.rbegin(),motion->cells.rend(),[](const auto& cell){return cell.floating;});
        // 浮动项最后绘制；移动名称但仅对图标应用缩放/抬升。
        for(const bool floating:{false,true}){
            if(floating&&motion->marquee){
                const auto r=*motion->marquee;
                canvas.Rounded(r,2,0x8bc8ff,.13f);
                Outline(canvas,r,2,.8f,1);
            }
            for(const bool raised:{false,true})for(const auto& cell:motion->cells){
                if(cell.floating!=floating)continue;
                const bool raisedCard=!floating&&!motion->external&&motion->count==0&&!motion->marquee&&cell.highlight>.005f;
                if(raisedCard!=raised)continue;
                const auto r=cell.bounds;
                const bool companion=floating&&primary!=motion->cells.rend()&&cell.index!=primary->index;
                drawCell(cell.index,r,cell.scale,cell.lift,floating,cell.highlight,!companion);
            }
        }
        if(motion->external&&motion->feedback>0){
            const auto v=layout.viewport;
            CountBadge(canvas,{v.x+v.width-34,v.y+8,20,20},motion->count,v);
        }else if(motion->count>1){
            if(primary!=motion->cells.rend())CountBadge(canvas,
                IconBounds(primary->bounds,layout.collapsed,list,primary->scale,primary->lift,nullptr,iconScale,collection.showNames),
                motion->count,layout.viewport);
        }
    }else for(const bool raised:{false,true})for(const auto& cell:layout.cells){
        if((hover&&*hover==cell.index)!=raised)continue;
        drawCell(cell.index,cell.bounds,1,0,false);
    }
    canvas.PopClip();
}
OrganizerHit HitOrganizer(float width,float height,const organizer::Collection& collection,float x,float y,const OrganizerViewState& view){
    const auto layout=LayoutOrganizer(width,height,collection,view);
    for(std::size_t i=0;i<layout.filters.size();++i)if(Contains(layout.filters[i],x,y))return {OrganizerHit::Kind::Category,i};
    if(!layout.filters.empty()&&Contains(layout.filterMenu,x,y))return {OrganizerHit::Kind::FilterMenu,0};
    if(Contains(layout.fold,x,y))return {OrganizerHit::Kind::FoldButton,0};
    if(Contains(layout.search,x,y))return {OrganizerHit::Kind::Search,0};
    if(!layout.tabs.empty()){
        if(Contains(layout.tabStrip,x,y)){
            for(std::size_t i=0;i<layout.tabs.size();++i)
                if(Contains(layout.tabs[i],x,y))return {OrganizerHit::Kind::Tab,i};
            // Empty strip space still drags the window like the old title.
            return {OrganizerHit::Kind::Title,0};
        }
    }else if(Contains(layout.title,x,y))return {OrganizerHit::Kind::Title,0};
    if(layout.collapsed&&Contains(layout.header,x,y))return {OrganizerHit::Kind::Header,0};
    if(!Contains(layout.viewport,x,y))return {};
    for(const auto& cell:layout.cells){
        if(!Intersects(cell.bounds,layout.viewport))continue;
        if(Contains(cell.bounds,x,y))return {OrganizerHit::Kind::Item,cell.index};
    }
    return {};
}
}
