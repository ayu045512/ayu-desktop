#include "platform/windows/dynamic_island/island_preview.h"
#include "platform/windows/dynamic_island/island_shape_mask.h"
#include "platform/windows/material/acrylic_background.h"
#include "platform/windows/material/glass_scope.h"
#include <wincodec.h>
#include <wincrypt.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <filesystem>

namespace lume::platform::windows {
using Microsoft::WRL::ComPtr;
namespace {
constexpr unsigned Width=960,Height=300;
WidgetBitmap Background(const std::wstring& path) {
    WidgetBitmap result{Width,Height,std::vector<std::uint32_t>(Width*Height,0xff242f2e)};
    if(path.empty())return result;
    ComPtr<IWICImagingFactory> factory;ComPtr<IWICBitmapDecoder> decoder;ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICBitmapClipper> clip;ComPtr<IWICBitmapScaler> scaler;ComPtr<IWICFormatConverter> convert;
    UINT w=0,h=0;
    if(FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)))||
       FAILED(factory->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnDemand,&decoder))||
       FAILED(decoder->GetFrame(0,&frame))||FAILED(frame->GetSize(&w,&h))||!w||!h||w>16384||h>16384)return result;
    const double factor=std::max(double(Width)/w,double(Height)/h);
    const int cropW=std::min(static_cast<int>(w),static_cast<int>(std::ceil(Width/factor)));
    const int cropH=std::min(static_cast<int>(h),static_cast<int>(std::ceil(Height/factor)));
    const WICRect rect{(static_cast<int>(w)-cropW)/2,static_cast<int>((h-cropH)*.45),cropW,cropH};
    if(FAILED(factory->CreateBitmapClipper(&clip))||FAILED(clip->Initialize(frame.Get(),&rect))||
       FAILED(factory->CreateBitmapScaler(&scaler))||FAILED(scaler->Initialize(clip.Get(),Width,Height,WICBitmapInterpolationModeFant))||
       FAILED(factory->CreateFormatConverter(&convert))||FAILED(convert->Initialize(scaler.Get(),GUID_WICPixelFormat32bppBGRA,
          WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom)))return result;
    if(FAILED(convert->CopyPixels(nullptr,Width*4,Width*Height*4,reinterpret_cast<BYTE*>(result.pixels.data()))))return {};
    return result;
}
}
struct IslandPreviewRenderer::Impl {
    std::wstring path;std::filesystem::file_time_type stamp{};WidgetBitmap background;
    IslandShapeMask acrylicMask;
    bool Backdrop(const std::wstring& value) {
        std::error_code ec;const auto modified=value.empty()?std::filesystem::file_time_type{}:std::filesystem::last_write_time(value,ec);
        if(!background.pixels.empty()&&path==value&&stamp==modified)return true;
        background=Background(value);path=value;stamp=modified;
        return !background.pixels.empty();
    }
};
IslandPreviewRenderer::IslandPreviewRenderer():impl_(std::make_unique<Impl>()){}
IslandPreviewRenderer::~IslandPreviewRenderer()=default;
WidgetBitmap IslandPreviewRenderer::Render(const IslandPreviewFrame& fg,const IslandDisplay& display,const std::wstring& wallpaper) {
    if(!fg.width||!fg.height||fg.width>Width||fg.height>Height||fg.pixels.pixels.size()!=std::size_t(fg.width)*fg.height||!impl_->Backdrop(wallpaper))return {};
    auto output=impl_->background;
    const unsigned left=(Width-fg.width)/2,top=static_cast<unsigned>(std::lround(fg.topOffset));
    const auto over=[](std::uint32_t src,std::uint32_t dst){
        const auto inverse=255-(src>>24);std::uint32_t p=0xff000000;
        for(unsigned shift:{0u,8u,16u})p|=std::min(255u,((src>>shift)&255)+(((dst>>shift)&255)*inverse+127)/255)<<shift;
        return p;
    };
    if(display.material==IslandMaterial::Acrylic||display.material==IslandMaterial::Liquid||display.material==IslandMaterial::Frosted) {
        const float radius=fg.shapeMix>0?0:fg.cornerRadius;
        auto pane=display.material==IslandMaterial::Liquid?RenderTransparentLiquidPreview(glass_scope::DynamicIsland,fg.width,fg.height,radius):
            display.material==IslandMaterial::Frosted?RenderTransparentFrostedPreview(glass_scope::DynamicIsland,fg.width,fg.height,radius):
            RenderTransparentAcrylicPreview(glass_scope::DynamicIsland,fg.width,fg.height,radius);
        if(pane.pixels.empty()||(fg.shapeMix>0&&!impl_->acrylicMask.Apply(pane,static_cast<float>(fg.width),
            static_cast<float>(fg.height),fg.cornerRadius,fg.shapeMix,fg.contentScale)))return {};
        for(unsigned y=0;y<pane.height&&y+top<Height;++y)for(unsigned x=0;x<pane.width;++x){
            const auto at=std::size_t(y+top)*Width+left+x;
            output.pixels[at]=over(pane.pixels[std::size_t(y)*pane.width+x],output.pixels[at]);
        }
    }
    for(unsigned y=0;y<fg.height&&y+top<Height;++y)for(unsigned x=0;x<fg.width;++x){
        const auto at=std::size_t(y+top)*Width+left+x;
        output.pixels[at]=over(fg.pixels.pixels[std::size_t(y)*fg.width+x],output.pixels[at]);
    }
    return output;
}
std::string IslandPreviewRenderer::PngDataUrl(const WidgetBitmap& image) {
    if(!image.width||!image.height||image.width>Width||image.height>Height||image.pixels.size()!=std::size_t(image.width)*image.height)return {};
    ComPtr<IWICImagingFactory> factory;ComPtr<IWICBitmap> bitmap;ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;ComPtr<IStream> stream;
    if(FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)))||
       FAILED(factory->CreateBitmapFromMemory(image.width,image.height,GUID_WICPixelFormat32bppPBGRA,image.width*4,
          static_cast<UINT>(image.pixels.size()*4),reinterpret_cast<BYTE*>(const_cast<std::uint32_t*>(image.pixels.data())),&bitmap))||
       FAILED(CreateStreamOnHGlobal(nullptr,TRUE,&stream))||FAILED(factory->CreateEncoder(GUID_ContainerFormatPng,nullptr,&encoder))||
       FAILED(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache))||FAILED(encoder->CreateNewFrame(&frame,nullptr))||
       FAILED(frame->Initialize(nullptr))||FAILED(frame->SetSize(image.width,image.height)))return {};
    WICPixelFormatGUID format=GUID_WICPixelFormat32bppBGRA;
    if(FAILED(frame->SetPixelFormat(&format))||FAILED(frame->WriteSource(bitmap.Get(),nullptr))||FAILED(frame->Commit())||FAILED(encoder->Commit()))return {};
    STATSTG stat{};if(FAILED(stream->Stat(&stat,STATFLAG_NONAME))||!stat.cbSize.QuadPart||stat.cbSize.QuadPart>2*1024*1024)return {};
    LARGE_INTEGER start{};ULONG read=0;std::vector<BYTE> bytes(static_cast<std::size_t>(stat.cbSize.QuadPart));
    if(FAILED(stream->Seek(start,STREAM_SEEK_SET,nullptr))||FAILED(stream->Read(bytes.data(),static_cast<ULONG>(bytes.size()),&read))||read!=bytes.size())return {};
    DWORD count=0;if(!CryptBinaryToStringA(bytes.data(),read,CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,nullptr,&count))return {};
    std::string text(count,'\0');if(!CryptBinaryToStringA(bytes.data(),read,CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,text.data(),&count))return {};
    if(!text.empty()&&text.back()=='\0')text.pop_back();return "data:image/png;base64,"+text;
}
std::string IslandPreviewRenderer::JpegDataUrl(const WidgetBitmap& image) {
    if(!image.width||!image.height||image.width>Width||image.height>Height||image.pixels.size()!=std::size_t(image.width)*image.height)return {};
    ComPtr<IWICImagingFactory> factory;ComPtr<IWICBitmap> bitmap;ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;ComPtr<IStream> stream;ComPtr<IPropertyBag2> options;
    if(FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)))||
       FAILED(factory->CreateBitmapFromMemory(image.width,image.height,GUID_WICPixelFormat32bppBGR,image.width*4,
          static_cast<UINT>(image.pixels.size()*4),reinterpret_cast<BYTE*>(const_cast<std::uint32_t*>(image.pixels.data())),&bitmap))||
       FAILED(CreateStreamOnHGlobal(nullptr,TRUE,&stream))||FAILED(factory->CreateEncoder(GUID_ContainerFormatJpeg,nullptr,&encoder))||
       FAILED(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache))||FAILED(encoder->CreateNewFrame(&frame,&options)))return {};
    PROPBAG2 property{};property.pstrName=const_cast<LPOLESTR>(L"ImageQuality");
    VARIANT quality{};quality.vt=VT_R4;quality.fltVal=.84f;
    if(options)options->Write(1,&property,&quality);
    WICPixelFormatGUID format=GUID_WICPixelFormat24bppBGR;
    if(FAILED(frame->Initialize(options.Get()))||FAILED(frame->SetSize(image.width,image.height))||
       FAILED(frame->SetPixelFormat(&format))||FAILED(frame->WriteSource(bitmap.Get(),nullptr))||
       FAILED(frame->Commit())||FAILED(encoder->Commit()))return {};
    STATSTG stat{};if(FAILED(stream->Stat(&stat,STATFLAG_NONAME))||!stat.cbSize.QuadPart||stat.cbSize.QuadPart>1024*1024)return {};
    LARGE_INTEGER start{};ULONG read=0;std::vector<BYTE> bytes(static_cast<std::size_t>(stat.cbSize.QuadPart));
    if(FAILED(stream->Seek(start,STREAM_SEEK_SET,nullptr))||FAILED(stream->Read(bytes.data(),static_cast<ULONG>(bytes.size()),&read))||read!=bytes.size())return {};
    DWORD count=0;if(!CryptBinaryToStringA(bytes.data(),read,CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,nullptr,&count))return {};
    std::string text(count,'\0');if(!CryptBinaryToStringA(bytes.data(),read,CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,text.data(),&count))return {};
    if(!text.empty()&&text.back()=='\0')text.pop_back();return "data:image/jpeg;base64,"+text;
}
bool IslandPreviewRenderer::WritePng(const WidgetBitmap& image,const std::wstring& path) {
    const auto url=PngDataUrl(image);if(url.empty())return false;
    const auto comma=url.find(',');if(comma==std::string::npos)return false;
    DWORD bytes=0;
    if(!CryptStringToBinaryA(url.data()+comma+1,static_cast<DWORD>(url.size()-comma-1),CRYPT_STRING_BASE64,nullptr,&bytes,nullptr,nullptr)||!bytes)return false;
    std::vector<BYTE> data(bytes);
    if(!CryptStringToBinaryA(url.data()+comma+1,static_cast<DWORD>(url.size()-comma-1),CRYPT_STRING_BASE64,data.data(),&bytes,nullptr,nullptr))return false;
    HANDLE output=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(output==INVALID_HANDLE_VALUE)return false;
    DWORD written=0;const bool ok=WriteFile(output,data.data(),bytes,&written,nullptr)&&written==bytes;
    CloseHandle(output);return ok;
}
}
