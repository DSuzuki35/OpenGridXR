#include "../wheels/mesh_renderer.h"
#include "../wheels/wheel_label_mips.hpp"
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <vector>

using namespace ovrlay;
namespace fs=std::filesystem;
static void check(bool result,const char* message) {if(!result)throw std::runtime_error(message);}
int main(int argc,char** argv) {
 try {
    std::vector<uint8_t> coverage(12*8);
    for(unsigned y=0;y<8;y++)for(unsigned x=0;x<12;x++)coverage[y*12+x]=x<4?255:x<8?0:((x+y)%2?255:0);
    const auto levels=wheelLabelMips(coverage,12,8,3,2);
    check(levels.size()==2 && levels.back().width==3 && levels.back().height==2,"coverage mips stop before tile boundaries merge");
    for(unsigned row=0;row<2;row++) {
        const auto& end=levels.back().pixels;
        check(end[row*3]==255 && end[row*3+1]==0,"empty/full text cells stay independent");
        check(end[row*3+2]==128,"text coverage averages linearly rather than as gamma-encoded colour");
    }
    check(argc>=2,"Artemis asset path required");
    Com<ID3D11Device> device;Com<ID3D11DeviceContext> context;
    check(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,nullptr,0,D3D11_SDK_VERSION,
        device.put(),nullptr,context.put())) || SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,
        nullptr,0,D3D11_SDK_VERSION,device.put(),nullptr,context.put())),"create graphics device");
    MeshRenderer renderer;check(renderer.initializePipeline(device.get()),"compile wheel shaders");
    constexpr unsigned width=1536,height=960;
    D3D11_TEXTURE2D_DESC desc{};desc.Width=width;desc.Height=height;desc.SampleDesc.Count=desc.ArraySize=desc.MipLevels=1;
    desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;desc.BindFlags=D3D11_BIND_RENDER_TARGET;
    Com<ID3D11Texture2D> output,staging;Com<ID3D11RenderTargetView> view;
    check(SUCCEEDED(device->CreateTexture2D(&desc,nullptr,output.put())) &&
        SUCCEEDED(device->CreateRenderTargetView(output.get(),nullptr,view.put())),"create output");
    desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    check(SUCCEEDED(device->CreateTexture2D(&desc,nullptr,staging.put())),"create readback");
    auto select=[&](unsigned slot,unsigned kind=7) {
        auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
        while(!renderer.selectModel(device.get(),slot,fs::path(argv[1]).wstring(),kind,kind)) {
            check(!renderer.failed(slot) && std::chrono::steady_clock::now()<deadline,"load Artemis");
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        ModelLightsFrame lights{};renderer.setLights(false,lights,1000);
    };
    auto render=[&](bool closeup=false,bool angled=false) {
        MeshEyeParameters p{};p.eyeLocal[0]=angled?.18f:0;p.eyeLocal[1]=angled?.08f:0;
        p.eyeLocal[2]=angled?.32f:.5f;p.model[0]=.2894436f;p.model[1]=1;
        check(renderer.aperture(p),"project model");
        if(closeup){p.aperture[0]=angled?-.013f:0;p.aperture[1]=angled?-.055f:-.047f;p.aperture[2]=.14f;p.aperture[3]=.0875f;}
        check(renderer.render(device.get(),context.get(),output.get(),desc.Format,nullptr,p,view.get(),nullptr,0),"render model");
        context->CopyResource(staging.get(),output.get());D3D11_MAPPED_SUBRESOURCE mapped{};
        check(SUCCEEDED(context->Map(staging.get(),0,D3D11_MAP_READ,0,&mapped)),"map screenshot");
        std::vector<uint8_t> pixels(width*height*4);
        for(unsigned row=0;row<height;row++)std::memcpy(pixels.data()+row*width*4,
            static_cast<const uint8_t*>(mapped.pData)+row*mapped.RowPitch,width*4);
        context->Unmap(staging.get(),0);return pixels;
    };
    auto differences=[](const auto& a,const auto& b) {size_t n=0;for(size_t i=0;i<a.size();i+=4)
        if(std::abs(int(a[i])-b[i])>2 || std::abs(int(a[i+1])-b[i+1])>2 || std::abs(int(a[i+2])-b[i+2])>2)n++;return n;};
    auto save=[&](const auto& pixels,const char* suffix) {
        if(argc<3)return;std::ofstream file(std::string(argv[2])+suffix+".ppm",std::ios::binary);
        file<<"P6\n"<<width<<" "<<height<<"\n255\n";
        for(size_t i=0;i<pixels.size();i+=4)file.write(reinterpret_cast<const char*>(pixels.data()+i),3);
        check(bool(file),"write native render");
    };
    og::WheelUltraLinkFrame frame{};frame.sampledTick=1000;
    const char* names[]={"BIAS","TC","ABS","MAP","DIFF","WET","PIT","ERS"};
    for(unsigned ring=0;ring<3;ring++) {
        auto& e=frame.encoders[ring];e.enabled=1;e.mode=ring+1;e.count=8;
        for(unsigned mode=0;mode<8;mode++)strcpy_s(e.names[mode].data(),65,names[mode]);
        strcpy_s(e.value.data(),33,ring==0?"54.2":ring==1?"3":"2");
    }
    auto settle=[&](const auto& source) {
        auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
        for(;;) {
            renderer.setUltraLink(device.get(),true,source,1000);
            if(renderer.idle()) {
                renderer.setUltraLink(device.get(),true,source,1000);
                if(renderer.idle())break;
            }
            check(std::chrono::steady_clock::now()<deadline,"label worker completes");
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    };
    select(0);auto original=render();save(original,"-original");
    settle(frame);auto live=render();save(live,"-live");
    save(render(true),"-closeup");
    save(render(true,true),"-angled");
    check(differences(original,live)>500,"live ring and cap labels replace static art");
    for(size_t i=3;i<live.size();i+=4)check(live[i]==original[i],"surface values do not add geometry or change wheel coverage");
    ModelLightsFrame colors{};colors.count=96;colors.sampled_tick_ms=1000;
    for(auto& color:colors.rgba)color[0]=color[1]=color[2]=80;
    colors.rgba[24][0]=255;colors.rgba[24][1]=colors.rgba[24][2]=30;
    colors.rgba[33][1]=255;colors.rgba[33][0]=colors.rgba[33][2]=30;
    colors.rgba[42][2]=255;colors.rgba[42][0]=colors.rgba[42][1]=30;
    renderer.setLights(true,colors,1000);auto colored=render();save(render(true,true),"-colored-values");
    int redDifference=0;
    for(unsigned y=528;y<548;y++)for(unsigned x=548;x<580;x++)
        redDifference+=int(colored[(y*width+x)*4])-colored[(y*width+x)*4+1];
    check(redDifference>100,"center value follows its selected sector RGB color");
    renderer.setLights(false,colors,1000);
    check(differences(live,render())==0,"readable accent returns when hardware RGB is unavailable");
    auto rapid=frame;strcpy_s(rapid.encoders[0].value.data(),33,"54.3");
    renderer.setUltraLink(device.get(),true,rapid,1000);
    const auto rapidDeadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
    while(!renderer.idle()) {
        check(std::chrono::steady_clock::now()<rapidDeadline,"pending value completes");
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    strcpy_s(rapid.encoders[0].value.data(),33,"54.4");
    renderer.setUltraLink(device.get(),true,rapid,1000);
    check(differences(live,render())>10,"newer incoming values do not discard an already completed coherent snapshot");
    settle(frame);check(differences(live,render())==0,"value pipeline catches up to the latest snapshot");
    auto changed=frame;changed.encoders[0].mode=2;strcpy_s(changed.encoders[0].value.data(),33,"4");
    renderer.setUltraLink(device.get(),true,changed,1000);
    check(differences(live,render())==0,"pending mode change keeps cap and ring on one completed snapshot");
    settle(changed);auto next=render();save(next,"-mode2");
    check(differences(live,next)>50,"mode change updates cap and highlighted sector");
    auto value=changed;strcpy_s(value.encoders[0].value.data(),33,"5");settle(value);
    check(differences(next,render())>10,"game-value-only update changes center cap");
    auto empty=frame;for(auto& encoder:empty.encoders)encoder.value.fill(0);
    settle(empty);auto emptyValues=render();save(emptyValues,"-empty-values");
    check(differences(live,emptyValues)>50,"missing values leave knob centers blank");
    auto renamed=empty;
    for(auto& encoder:renamed.encoders)strcpy_s(encoder.names[encoder.mode-1].data(),65,"NEW");
    settle(renamed);auto renamedEmpty=render();
    // Knob center lies strictly inside the ring; names must never be copied
    // back onto it even when the current mode name changes without a value.
    for(unsigned y=528;y<548;y++)for(unsigned x=548;x<580;x++)for(unsigned c=0;c<3;c++) {
        const auto i=(y*width+x)*4+c;
        check(original[i]==emptyValues[i],"missing value restores original knob surface");
        check(emptyValues[i]==renamedEmpty[i],"blank center is independent of mode name");
    }
    renderer.setUltraLink(device.get(),false,value,1000);
    check(differences(original,render())==0,"disable immediately restores original static legends");
    renderer.setUltraLink(device.get(),true,value,2501);
    check(differences(original,render())==0,"expired values immediately restore original static legends");
    select(1);renderer.setUltraLink(device.get(),false,frame,1000);
    check(differences(original,render())==0,"second disabled Artemis does not inherit labels");
    select(0);settle(frame);check(differences(live,render())==0,"re-enabled first slot preserves its labels");
    select(0,8);renderer.setUltraLink(device.get(),true,frame,1000);auto other=render();
    renderer.setUltraLink(device.get(),false,frame,1000);
    check(differences(other,render())==0,"changing model clears old label state");
    std::cout<<"PASS: native UltraLink rendering, snapshot coherence, values, slot isolation, disable and expiry.\n";
    return 0;
 } catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
