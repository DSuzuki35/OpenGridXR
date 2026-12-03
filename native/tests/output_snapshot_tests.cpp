#include "output_snapshot.hpp"
#include <wrl/client.h>
#include <wincodec.h>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>
using Microsoft::WRL::ComPtr;
void require(bool ok, const char* text) { if (!ok) throw std::runtime_error(text); }
std::string read(const std::filesystem::path& path) { std::ifstream in(path); return {std::istreambuf_iterator<char>(in), {}}; }
int main() {
    const auto dir = std::filesystem::temp_directory_path() / (L"og-snapshot-test-" + std::to_wstring(GetCurrentProcessId()));
    std::filesystem::create_directory(dir);
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    try {
        ComPtr<ID3D11Device> device; ComPtr<ID3D11DeviceContext> context;
        require(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&context)),"fixture device");
        unsigned id=0;
        for (auto format : {DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,
                            DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_FORMAT_B8G8R8A8_UNORM_SRGB,
                            DXGI_FORMAT_R16G16B16A16_FLOAT}) {
            // Deliberately translucent, asymmetric RGB. Screenshot must retain
            // raw eye geometry and never apply the stream color preset.
            const bool large=format==DXGI_FORMAT_R16G16B16A16_FLOAT;
            D3D11_TEXTURE2D_DESC desc{}; desc.Width=large?4096:32;desc.Height=large?2048:16;desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
            desc.Format=format;desc.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
            ComPtr<ID3D11Texture2D> texture; ComPtr<ID3D11RenderTargetView> target;
            require(SUCCEEDED(device->CreateTexture2D(&desc,nullptr,&texture)) && SUCCEEDED(device->CreateRenderTargetView(texture.Get(),nullptr,&target)),"fixture texture");
            const float color[]{.25f,.5f,.75f,.2f};context->ClearRenderTargetView(target.Get(),color);
            og::SharedFrame frame{};frame.width=desc.Width;frame.height=desc.Height;frame.captureEye=1;frame.sequence=73;frame.session=11;frame.format=format;
            frame.crop[0]=1.1f;frame.crop[1]=12.3f;frame.crop[2]=4.5f;frame.crop[3]=6.7f;
            frame.color={true,200,30,0};
            const auto name=std::to_string(++id);
            D3D11_VIEWPORT before{3,5,17,11,.1f,.9f};context->RSSetViewports(1,&before);
            if(!og::writeSnapshot(device.Get(),context.Get(),texture.Get(),frame,dir,name,"lmu"))throw std::runtime_error("raw snapshot failed: "+read(dir/(name+".json")));
            D3D11_VIEWPORT after{};UINT count=1;context->RSGetViewports(&count,&after);
            require(count==1&&std::memcmp(&before,&after,sizeof(before))==0,"snapshot preserves live renderer state");
            const auto metadata=read(dir/(name+".json"));
            require(metadata.find("\"eye\":\"right\"")!=std::string::npos && metadata.find("\"sequence\":73")!=std::string::npos && metadata.find("\"right\":12.3")!=std::string::npos,"actual eye, frame and partial crop metadata");
            ComPtr<IWICImagingFactory> factory; ComPtr<IWICBitmapDecoder> decoder; ComPtr<IWICBitmapFrameDecode> image; ComPtr<IWICFormatConverter> convert;
            require(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory))),"WIC decode factory");
            require(SUCCEEDED(factory->CreateDecoderFromFilename((dir/(name+".png")).c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnLoad,&decoder)) && SUCCEEDED(decoder->GetFrame(0,&image)),"PNG decodes");
            UINT width{},height{};image->GetSize(&width,&height);require(width==(large?2048u:32u)&&height==(large?1024u:16u),"raw aspect preserved and longest edge bounded");
            require(SUCCEEDED(factory->CreateFormatConverter(&convert)) && SUCCEEDED(convert->Initialize(image.Get(),GUID_WICPixelFormat32bppRGBA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom)),"decode RGBA");
            std::vector<BYTE> pixels(width*height*4); require(SUCCEEDED(convert->CopyPixels(nullptr,width*4,UINT(pixels.size()),pixels.data())),"decode pixels");
            const bool linear=format==DXGI_FORMAT_R16G16B16A16_FLOAT || format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
            require(abs(int(pixels[0])-(linear?137:64))<=2 && abs(int(pixels[1])-(linear?188:128))<=2 && abs(int(pixels[2])-(linear?225:191))<=2 && pixels[3]==255,"standard sRGB, no grade, opaque alpha");
        }
        require(og::snapshotError(dir,"91","No fresh OpenXR frame."),"error published");
        require(read(dir/"91.json").find("\"error\"")!=std::string::npos&&!std::filesystem::exists(dir/"91.png"),"failure produces JSON only");
        std::filesystem::remove_all(dir); CoUninitialize(); std::cout<<"Raw eye snapshots passed\n";return 0;
    } catch (const std::exception& e) {std::filesystem::remove_all(dir);CoUninitialize();std::cerr<<e.what()<<'\n';return 1;}
}
