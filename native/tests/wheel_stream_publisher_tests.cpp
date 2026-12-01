#include "wheel_stream_publisher.hpp"
#include <iostream>
#include <stdexcept>
using Microsoft::WRL::ComPtr;
void check(bool value,const char* message) {if(!value)throw std::runtime_error(message);}
int main() {
    try {
        ComPtr<ID3D11Device> device;ComPtr<ID3D11DeviceContext> context;
        check(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,nullptr,0,
            D3D11_SDK_VERSION,&device,nullptr,&context)),"create publisher device");
        og::OverlayShared shared;
        shared.producerPid=shared.consumerPid=shared.streamConsumerPid=GetCurrentProcessId();
        shared.session=7;shared.producerBeat=shared.streamConsumerBeat=1000;shared.streamFps=120;
        auto& slot=shared.slots[0];slot.enabled=slot.showInStream=1;slot.wheelModel[0]='w';
        slot.sourceRevision=3;slot.revision=4;slot.frames[0].generation=11;
        og::OverlayPose pose;pose.valid=1;pose.sourceGeneration=11;pose.sourceRevision=3;pose.configRevision=4;
        pose.space=10;pose.position[0]=.2f;pose.width=.3f;pose.height=.4f;
        og::WheelStreamPublisher publisher;
        D3D11_TEXTURE2D_DESC desc{};desc.Width=desc.Height=4;desc.ArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
        desc.Format=DXGI_FORMAT_R8G8B8A8_TYPELESS;desc.BindFlags=D3D11_BIND_RENDER_TARGET;
        uint32_t pixels[16];std::fill_n(pixels,16,0x80604020);
        D3D11_SUBRESOURCE_DATA data{pixels,16,0};ComPtr<ID3D11Texture2D> source;
        check(SUCCEEDED(device->CreateTexture2D(&desc,&data,&source)),"create encoded source");
        auto refresh=[&](uint64_t now,bool enabled=true) {publisher.refresh(shared,0,7,enabled,context.Get(),now);};
        auto copy=[&](uint64_t now,unsigned eye=0) {return publisher.copy(device.Get(),context.Get(),shared,0,slot,pose,source.Get(),eye,now);};
        auto complete=[&](uint64_t now) {
            context->Flush();
            for(unsigned attempt=0;attempt<200;++attempt) {
                refresh(now);
                if(slot.wheelStreamFrames[slot.wheelStreamCurrent%2].pixels.frameId)return;
                Sleep(1);
            }
            throw std::runtime_error("completed GPU copy was never published");
        };
        slot.showInStream=0;refresh(1000);
        check(!copy(1000) && !slot.wheelStreamFrames[0].pixels.handle,"disabled stream performs no copy");
        slot.showInStream=1;refresh(1000);
        check(!copy(1000,1),"unselected eye never starts a copy");
        check(copy(1000),"selected eye starts one copy");
        check(!slot.wheelStreamFrames[0].pixels.handle,"pending copy stays unpublished");
        check(!copy(1001),"requested FPS caps copy rate");complete(1000);
        const auto first=slot.wheelStreamFrames[0];
        check(first.pixels.frameId && first.pixels.format==DXGI_FORMAT_R8G8B8A8_UNORM &&
              first.pose.position[0]==.2f && first.pose.width==.3f && first.pose.sourceGeneration==11,
              "completed image keeps encoded format and matching aperture metadata");
        ComPtr<ID3D11Device1> device1;device.As(&device1);
        ComPtr<ID3D11Texture2D> imported;ComPtr<IDXGIKeyedMutex> key;
        check(SUCCEEDED(device1->OpenSharedResource1(reinterpret_cast<HANDLE>(first.pixels.handle),IID_PPV_ARGS(&imported))) &&
              SUCCEEDED(imported.As(&key)) && key->AcquireSync(1,0)==S_OK,"output imports completed NT handle");
        D3D11_TEXTURE2D_DESC readDesc{};imported->GetDesc(&readDesc);readDesc.BindFlags=readDesc.MiscFlags=0;
        readDesc.Usage=D3D11_USAGE_STAGING;readDesc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> read;
        check(SUCCEEDED(device->CreateTexture2D(&readDesc,nullptr,&read)),"read encoded stream pixel");
        context->CopyResource(read.Get(),imported.Get());D3D11_MAPPED_SUBRESOURCE mapped{};
        check(SUCCEEDED(context->Map(read.Get(),0,D3D11_MAP_READ,0,&mapped)),"map test output");
        check(*static_cast<uint32_t*>(mapped.pData)==0x80604020,"copy preserves encoded RGB and straight alpha exactly");
        context->Unmap(read.Get(),0);
        check(copy(1009),"second buffer progresses while output holds first");
        context->Flush();
        for(unsigned attempt=0;slot.wheelStreamCurrent!=1 && attempt<200;++attempt){refresh(1009);Sleep(1);}
        check(slot.wheelStreamCurrent==1,"completed second buffer becomes current");
        check(!copy(1018),"busy old reader skips a frame without waiting");
        check(slot.wheelStreamFrames[0].pixels.frameId==first.pixels.frameId && slot.wheelStreamFrames[1].pixels.frameId,
              "publishing B preserves captured A until output acknowledges its copy");
        key->ReleaseSync(0);
        check(copy(1018),"released reader allows the next copy");
        check(!slot.wheelStreamFrames[0].pixels.frameId && slot.wheelStreamFrames[1].pixels.frameId,
              "reuse invalidates acknowledged A while preserving current completed B");
        ++slot.revision;refresh(1019);
        check(!slot.wheelStreamFrames[0].pixels.handle && !slot.wheelStreamFrames[1].pixels.handle,
              "config changes retire current and pending images");
        pose.configRevision=slot.revision;check(copy(1020),"new configuration can restart");complete(1020);
        shared.streamEye=1;refresh(1021);
        check(!slot.wheelStreamFrames[0].pixels.handle && !copy(1021),"eye change retires pixels from previous eye");
        check(copy(1021,1),"new eye starts immediately");complete(1021);
        shared.streamConsumerPid+=1;refresh(1022);
        check(!slot.wheelStreamFrames[0].pixels.handle,"new output process retires old publication");
        check(copy(1022,1),"new output process can start");complete(1022);
        refresh(4000);
        check(!slot.wheelStreamFrames[0].pixels.handle && !copy(4000,1),"expired heartbeat retires buffers and blocks copies");
        shared.streamConsumerBeat=shared.producerBeat=4000;refresh(4000);
        check(copy(4000,1),"live heartbeat resumes stream");complete(4000);
        shared.session=8;refresh(4001);
        check(!slot.wheelStreamFrames[0].pixels.handle && !copy(4001,1),"session change rejects pending and completed pixels");
        shared.session=7;refresh(4002);
        check(copy(4002,1),"restored session starts fresh");complete(4002);
        const auto abandoned=slot.wheelStreamFrames[slot.wheelStreamCurrent%2].pixels;
        check(copy(4011,1),"second frame starts without consuming the first");
        context->Flush();
        for(unsigned attempt=0;slot.wheelStreamCurrent!=1 && attempt<200;++attempt){refresh(4011);Sleep(1);}
        check(slot.wheelStreamCurrent==1 && !copy(4020,1),"unacknowledged capture is retained across append");
        check(copy(4253,1),"abandoned noncurrent capture retires after grace without blocking the ring");
        context->Flush();
        for(unsigned attempt=0;slot.wheelStreamCurrent!=0 && attempt<200;++attempt){refresh(4253);Sleep(1);}
        check(slot.wheelStreamCurrent==0 && slot.wheelStreamFrames[0].pixels.generation!=abandoned.generation,
              "abandoned publication receives a different resource identity instead of an overwrite");
        slot.frames[0].generation=12;refresh(4254);
        check(!slot.wheelStreamFrames[0].pixels.handle && !slot.wheelStreamFrames[1].pixels.handle,
              "source texture replacement invalidates publications from either ring buffer");
        pose.sourceGeneration=12;slot.opacity=0;refresh(4255);
        check(!copy(4255,1),"zero opacity disables GPU copies");
        slot.opacity=1;slot.enabled=0;refresh(4255);
        check(!copy(4255,1),"disabled wheel disables GPU copies");
        slot.enabled=1;refresh(4255,false);
        check(!copy(4255,1),"disabled renderer disables GPU copies");
        refresh(4256);desc.Width=4097;
        check(SUCCEEDED(device->CreateTexture2D(&desc,nullptr,source.ReleaseAndGetAddressOf())),"create oversized source");
        check(!copy(4256,1),"oversized wheel source cannot allocate an unbounded shared texture");
        desc.Width=4096;
        check(SUCCEEDED(device->CreateTexture2D(&desc,nullptr,source.ReleaseAndGetAddressOf())),"create supported maximum width");
        check(copy(4256,1),"4096 pixel wheel source stays supported");complete(4256);
        check(slot.wheelStreamFrames[slot.wheelStreamCurrent%2].pixels.width==4096,"maximum width is published without downscaling");
        check(og::WheelStreamPublisher::encodedFormat(DXGI_FORMAT_B8G8R8A8_UNORM_SRGB)==DXGI_FORMAT_B8G8R8A8_UNORM,
              "BGRA SRGB remains encoded in its published UNORM view");
        std::cout<<"Wheel stream GPU ring, identity, gating, encoded pixels and retirement passed\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<'\n';return 1;}
}
