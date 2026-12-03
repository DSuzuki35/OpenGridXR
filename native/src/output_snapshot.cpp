#include "output_snapshot.hpp"
#include <d3dcompiler.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <vector>
namespace og {
using Microsoft::WRL::ComPtr;
namespace {
void check(HRESULT result) { if (FAILED(result)) throw std::runtime_error("Screenshot conversion failed."); }
bool destination(const std::filesystem::path& dir, const std::string& id) {
    std::error_code error;
    return snapshotId(id) && dir.is_absolute() && std::filesystem::is_directory(dir,error);
}
void removeFile(const std::filesystem::path& file) { std::error_code error; std::filesystem::remove(file,error); }
bool atomicJson(const std::filesystem::path& dir, const std::string& id, const std::string& json) {
    if (!destination(dir,id)) return false;
    const auto temp=dir/(id+".json.tmp"), final=dir/(id+".json");
    {std::ofstream file(temp,std::ios::binary|std::ios::trunc);file<<json;file.flush();if(!file){removeFile(temp);return false;}}
    if (MoveFileExW(temp.c_str(),final.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) return true;
    removeFile(temp);return false;
}
constexpr char sourceShader[]=R"(
Texture2D eye:register(t0); SamplerState sampleEye:register(s0);
struct V {float4 position:SV_Position;float2 uv:TEXCOORD0;};
V vs(uint id:SV_VertexID){V v;v.uv=float2((id<<1)&2,id&2);v.position=float4(v.uv*float2(2,-2)+float2(-1,1),0,1);return v;}
float4 ps(V v):SV_Target {float3 rgb=eye.Sample(sampleEye,v.uv).rgb;
#ifdef LINEAR_COLOR
 rgb=lerp(rgb*12.92,1.055*pow(max(rgb,0),1.0/2.4)-.055,step(.0031308,rgb));
#endif
 return float4(saturate(rgb),1);}
)";
struct ComScope { HRESULT result{CoInitializeEx(nullptr,COINIT_MULTITHREADED)}; ~ComScope(){if(SUCCEEDED(result))CoUninitialize();} };
}
bool snapshotError(const std::filesystem::path& dir, const std::string& id, const std::string& error) {
    if (!destination(dir,id)) return false;
    removeFile(dir/(id+".png.tmp"));removeFile(dir/(id+".png"));
    std::ostringstream json;json<<"{\"version\":1,\"error\":"<<std::quoted(error)<<"}";
    return atomicJson(dir,id,json.str());
}
bool writeSnapshot(ID3D11Device* device, ID3D11DeviceContext* immediate, ID3D11Texture2D* source, const SharedFrame& frame,
                   const std::filesystem::path& dir, const std::string& id, const std::string& game) {
    if (!destination(dir,id)) return false;
    try {
        if (!device || !immediate || !source) throw std::runtime_error("No raw eye texture is available.");
        D3D11_TEXTURE2D_DESC desc{};source->GetDesc(&desc);
        if (!desc.Width || !desc.Height || desc.Width>16384 || desc.Height>16384 || desc.ArraySize!=1 || desc.SampleDesc.Count!=1)
            throw std::runtime_error("Unsupported eye texture dimensions.");
        bool linear{};
        switch(desc.Format) {
        case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_B8G8R8A8_UNORM: case DXGI_FORMAT_B8G8R8X8_UNORM: break;
        case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB:
        case DXGI_FORMAT_R16G16B16A16_FLOAT: case DXGI_FORMAT_R32G32B32A32_FLOAT: case DXGI_FORMAT_R10G10B10A2_UNORM: linear=true;break;
        default:throw std::runtime_error("Unsupported eye texture format.");
        }
        const double scale=std::min(1.0,2048.0/std::max(desc.Width,desc.Height));
        const UINT width=std::max(1u,UINT(desc.Width*scale+.5)),height=std::max(1u,UINT(desc.Height*scale+.5));
        D3D11_TEXTURE2D_DESC out{};out.Width=width;out.Height=height;out.MipLevels=out.ArraySize=out.SampleDesc.Count=1;
        out.Format=DXGI_FORMAT_R8G8B8A8_UNORM;out.BindFlags=D3D11_BIND_RENDER_TARGET;
        ComPtr<ID3D11Texture2D> image,staging;ComPtr<ID3D11RenderTargetView> target;ComPtr<ID3D11ShaderResourceView> view;
        check(device->CreateTexture2D(&out,nullptr,&image));check(device->CreateRenderTargetView(image.Get(),nullptr,&target));
        check(device->CreateShaderResourceView(source,nullptr,&view));
        out.BindFlags=0;out.Usage=D3D11_USAGE_STAGING;out.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        check(device->CreateTexture2D(&out,nullptr,&staging));
        ComPtr<ID3DBlob> vsCode,psCode,error;const D3D_SHADER_MACRO macros[]={{"LINEAR_COLOR","1"},{nullptr,nullptr}};
        check(D3DCompile(sourceShader,sizeof(sourceShader),nullptr,nullptr,nullptr,"vs","vs_4_0",0,0,&vsCode,&error));
        check(D3DCompile(sourceShader,sizeof(sourceShader),nullptr,linear?macros:nullptr,nullptr,"ps","ps_4_0",0,0,&psCode,&error));
        ComPtr<ID3D11VertexShader> vs;ComPtr<ID3D11PixelShader> ps;ComPtr<ID3D11SamplerState> sampler;
        check(device->CreateVertexShader(vsCode->GetBufferPointer(),vsCode->GetBufferSize(),nullptr,&vs));
        check(device->CreatePixelShader(psCode->GetBufferPointer(),psCode->GetBufferSize(),nullptr,&ps));
        D3D11_SAMPLER_DESC sample{};sample.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sample.AddressU=sample.AddressV=sample.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;sample.MaxLOD=D3D11_FLOAT32_MAX;
        check(device->CreateSamplerState(&sample,&sampler));
        // Deferred commands isolate all screenshot state from the live renderer.
        ComPtr<ID3D11DeviceContext> context;check(device->CreateDeferredContext(0,&context));
        D3D11_VIEWPORT viewport{0,0,float(width),float(height),0,1};context->RSSetViewports(1,&viewport);
        auto* rt=target.Get();context->OMSetRenderTargets(1,&rt,nullptr);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->VSSetShader(vs.Get(),nullptr,0);context->PSSetShader(ps.Get(),nullptr,0);
        auto* srv=view.Get();auto* ss=sampler.Get();context->PSSetShaderResources(0,1,&srv);context->PSSetSamplers(0,1,&ss);
        context->Draw(3,0);context->CopyResource(staging.Get(),image.Get());
        ComPtr<ID3D11CommandList> commands;check(context->FinishCommandList(FALSE,&commands));
        immediate->ExecuteCommandList(commands.Get(),TRUE);
        D3D11_MAPPED_SUBRESOURCE mapped{};check(immediate->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped));
        std::vector<BYTE> pixels(size_t(width)*height*4);
        for(UINT row=0;row<height;++row)std::memcpy(pixels.data()+size_t(row)*width*4,static_cast<const BYTE*>(mapped.pData)+size_t(row)*mapped.RowPitch,width*4);
        immediate->Unmap(staging.Get(),0);
        ComScope com;
        ComPtr<IWICImagingFactory> factory;check(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)));
        const auto temporary=dir/(id+".png.tmp");
        {
            ComPtr<IWICStream> stream;ComPtr<IWICBitmapEncoder> encoder;ComPtr<IWICBitmapFrameEncode> png;
            check(factory->CreateStream(&stream));check(stream->InitializeFromFilename(temporary.c_str(),GENERIC_WRITE));
            check(factory->CreateEncoder(GUID_ContainerFormatPng,nullptr,&encoder));check(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache));
            check(encoder->CreateNewFrame(&png,nullptr));check(png->Initialize(nullptr));check(png->SetSize(width,height));
            WICPixelFormatGUID format=GUID_WICPixelFormat32bppBGRA;check(png->SetPixelFormat(&format));
            if(format!=GUID_WICPixelFormat32bppBGRA)throw std::runtime_error("PNG color format unavailable.");
            for(size_t pixel=0;pixel<pixels.size();pixel+=4)std::swap(pixels[pixel],pixels[pixel+2]);
            check(png->WritePixels(height,width*4,UINT(pixels.size()),pixels.data()));check(png->Commit());check(encoder->Commit());
        }
        if(!MoveFileExW(temporary.c_str(),(dir/(id+".png")).c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
            throw std::runtime_error("Could not save the eye screenshot.");
        std::ostringstream json;json.imbue(std::locale::classic());json<<std::setprecision(7)
            <<"{\"version\":1,\"game\":"<<std::quoted(game)<<",\"eye\":\""<<(frame.captureEye?"right":"left")
            <<"\",\"width\":"<<width<<",\"height\":"<<height<<",\"crop\":{\"left\":"<<frame.crop[0]
            <<",\"right\":"<<frame.crop[1]<<",\"top\":"<<frame.crop[2]<<",\"bottom\":"<<frame.crop[3]
            <<"},\"sequence\":"<<frame.sequence<<",\"session\":"<<frame.session<<",\"published\":"<<frame.published<<"}";
        if(!atomicJson(dir,id,json.str()))throw std::runtime_error("Could not save screenshot metadata.");
        return true;
    }catch(const std::exception& error){snapshotError(dir,id,error.what());return false;}
}
}
