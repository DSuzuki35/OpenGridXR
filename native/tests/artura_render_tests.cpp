#include "../wheels/mesh_renderer.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <thread>
#include <vector>

using namespace ovrlay;
namespace fs=std::filesystem;
static void check(bool result,const char* message) {
    if(!result)throw std::runtime_error(message);
}

int main(int argc,char** argv) {
 try {
    check(argc==2,"bundled Artura AGM path required");
    const fs::path path=argv[1];
    std::ifstream mesh(path,std::ios::binary);
    char magic[8]{};uint32_t version{};
    mesh.read(magic,sizeof(magic));mesh.read(reinterpret_cast<char*>(&version),sizeof(version));
    check(mesh && std::memcmp(magic,"AGMESH1",7)==0 && version==7,"test requires actual bundled v7 Artura");

    Com<ID3D11Device> device;Com<ID3D11DeviceContext> context;
    check(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,nullptr,0,D3D11_SDK_VERSION,
        device.put(),nullptr,context.put())) || SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,
        nullptr,0,D3D11_SDK_VERSION,device.put(),nullptr,context.put())),"create graphics device");
    {
        MeshAsset asset;
        check(asset.initialize(device.get(),path.c_str(),6),"load bundled Artura asset");
        check(asset.arturaDials && asset.arturaMaterials && asset.tangents && asset.indexCount==564102,
            "v7 Artura enables reviewed dial spans and tangent material shader");
    }
    {
        MeshAsset otherKind;
        check(otherKind.initialize(device.get(),path.c_str(),8),"load same mesh with another model kind");
        check(!otherKind.arturaDials && !otherKind.arturaMaterials,"other model kinds cannot activate Artura spans");
    }
    MeshRenderer renderer;
    check(renderer.initializePipeline(device.get()),"compile integrated wheel shaders");
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(15);
    while(!renderer.selectModel(device.get(),0,path.wstring(),6,6)) {
        check(!renderer.failed(0) && std::chrono::steady_clock::now()<deadline,"load Artura renderer");
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    ModelLightsFrame lights{};renderer.setLights(false,lights,GetTickCount64());

    constexpr unsigned size=512;
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width=desc.Height=size;desc.SampleDesc.Count=desc.ArraySize=desc.MipLevels=1;
    desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;desc.BindFlags=D3D11_BIND_RENDER_TARGET;
    Com<ID3D11Texture2D> output,staging;Com<ID3D11RenderTargetView> view;
    check(SUCCEEDED(device->CreateTexture2D(&desc,nullptr,output.put())) &&
          SUCCEEDED(device->CreateRenderTargetView(output.get(),nullptr,view.put())),"create output");
    desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    check(SUCCEEDED(device->CreateTexture2D(&desc,nullptr,staging.put())),"create readback");

    MeshEyeParameters p{};
    p.eyeLocal[2]=.5f;p.model[0]=.299961552f;p.model[1]=1;
    check(renderer.aperture(p),"project bundled Artura");
    // Both eyes deliberately use exactly the same camera. Any image difference
    // in the pair must therefore be a changed dial snapshot, not stereo parallax.
    auto render=[&](unsigned eye) {
        check(renderer.render(device.get(),context.get(),output.get(),desc.Format,nullptr,p,view.get(),nullptr,eye),
            "render bundled Artura");
        context->CopyResource(staging.get(),output.get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check(SUCCEEDED(context->Map(staging.get(),0,D3D11_MAP_READ,0,&mapped)),"map full image");
        std::vector<uint8_t> pixels(size*size*4);
        for(unsigned row=0;row<size;++row)std::memcpy(pixels.data()+row*size*4,
            static_cast<const uint8_t*>(mapped.pData)+row*mapped.RowPitch,size*4);
        context->Unmap(staging.get(),0);return pixels;
    };

    // Derive a conservative screen envelope from the real knob/screw vertices,
    // allowing every rotation about each reviewed CAD pivot. This also catches
    // an accidental whole-wheel transform without relying on golden screenshots.
    float lower[2]={std::numeric_limits<float>::max(),std::numeric_limits<float>::max()};
    float upper[2]={-lower[0],-lower[1]};
    constexpr unsigned first=308298,last=315846;
    std::vector<MeshVertex> dials(last-first);
    mesh.seekg(32+std::streamoff(first)*sizeof(MeshVertex));
    mesh.read(reinterpret_cast<char*>(dials.data()),std::streamsize(dials.size()*sizeof(MeshVertex)));
    check(bool(mesh),"read actual dial vertices for localization");
    for(unsigned i=first;i<last;++i) {
        const auto& v=dials[i-first];
        const bool left=i<308736 || (i>=309174 && i<312510);
        const float pivotX=(left?-23.f:23.f)/299.961552f,pivotY=(-37.f+1.163336f)/299.961552f;
        const float radius=std::hypot(v.position[0]-pivotX,v.position[1]-pivotY);
        const float depth=p.eyeLocal[2]-v.position[2]*p.model[0];
        for(unsigned corner=0;corner<4;++corner) {
            const float xy[2]={pivotX+((corner&1)?radius:-radius),pivotY+((corner&2)?radius:-radius)};
            for(unsigned axis=0;axis<2;++axis) {
                const float plane=p.eyeLocal[2]*xy[axis]*p.model[0]/depth;
                const float normalized=(plane-p.aperture[axis])/p.aperture[axis+2];
                const float pixel=(.5f+(axis?-normalized:normalized))*size;
                lower[axis]=std::min(lower[axis],pixel);upper[axis]=std::max(upper[axis],pixel);
            }
        }
    }
    // Filtering and MSAA can extend a changed triangle by a few pixels.
    for(unsigned axis=0;axis<2;++axis){lower[axis]-=4;upper[axis]+=4;}
    auto changes=[&](const auto& a,const auto& b,bool local) {
        size_t changed=0;
        for(unsigned y=0;y<size;++y)for(unsigned x=0;x<size;++x) {
            const size_t offset=(y*size+x)*4;bool different=false;
            for(unsigned channel=0;channel<4;++channel)
                different=different || std::abs(int(a[offset+channel])-int(b[offset+channel]))>2;
            if(!different)continue;
            ++changed;
            if(local)check(x>=lower[0] && x<=upper[0] && y>=lower[1] && y<=upper[1],
                "dial movement must remain within projected knob/screw geometry");
        }
        return changed;
    };
    auto equivalent=[](const auto& a,const auto& b) {
        // Repeated identical draws exhibited one LSB of hardware RGB rounding,
        // including outside the moving parts. Allow only that measured color
        // variation at every pixel; geometry coverage (alpha) must match exactly.
        if(a.size()!=b.size())return false;
        for(size_t i=0;i<a.size();i+=4) {
            if(a[i+3]!=b[i+3])return false;
            for(unsigned c=0;c<3;++c)if(std::abs(int(a[i+c])-int(b[i+c]))>1)return false;
        }
        return true;
    };

    // Never steal the real helper's namespace. The test runner must serialize
    // this test and stop any live input helper before invoking it.
    og::artura::Writer writer;
    check(writer.acquire(),"Artura input writer is active; stop it before running this test");
    writer.publish({});const auto neutral=render(0);
    size_t covered=0;for(size_t i=3;i<neutral.size();i+=4)covered+=neutral[i]>0;
    check(covered>size*size/10,"baseline must contain the rendered wheel");
    og::artura::Positions positionA,positionB;
    positionA.position={3,11};positionB.position={8,5};
    writer.publish(positionA);const auto eye0=render(0);
    check(changes(neutral,eye0,true)>20,"absolute positions must animate the actual Artura shader");
    writer.publish(positionA);const auto repeatedEye0=render(0);
    check(equivalent(eye0,repeatedEye0),"repeated identical eye draws must remain within one RGB level");
    const auto unchangedEye1=render(1);
    check(equivalent(repeatedEye0,unchangedEye1),"unchanged-input stereo pair must preserve geometry and colors");
    writer.publish(positionB);const auto eye1=render(1);
    check(equivalent(repeatedEye0,eye1),"both eyes must retain one snapshot despite a mid-pair input change");
    writer.publish(positionB);const auto next=render(0);
    const auto changed=changes(eye0,next,true);
    check(changed>20 && changed<size*size/10,"next frame must update only a bounded dial region");
    writer.close();const auto reset=render(0);
    check(equivalent(reset,neutral),"writer shutdown must restore the authored neutral geometry");
    check(equivalent(render(1),neutral),"neutral shutdown snapshot must also reach the second eye");
    std::cout<<"PASS: bundled v7 Artura shader, localized dial motion ("<<changed
        <<" pixels), stereo snapshot coherence and writer shutdown.\n";
    return 0;
 } catch(const std::exception& error) {std::cerr<<error.what()<<'\n';return 1;}
}
