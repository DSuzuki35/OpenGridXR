#pragma once
#include "overlay_transport.hpp"
#include <algorithm>
#include <atomic>
#include <d3d11_1.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

namespace og {
// All metadata operations run under the channel mutex. The caller also owns the
// immediate-context guard. Nothing in this ring waits for the GPU or a reader.
class WheelStreamPublisher {
    template<class T> using ComPtr = Microsoft::WRL::ComPtr<T>;
    struct Buffer {
        ComPtr<ID3D11Texture2D> texture;
        ComPtr<IDXGIKeyedMutex> key;
        ComPtr<ID3D11Query> query;
        HANDLE handle{};
        WheelStreamFrame frame;
        bool pending{};
        void reset() {
            if (pending && key) key->ReleaseSync(0);
            pending=false;
            if (handle) CloseHandle(handle);
            handle=nullptr;
            query.Reset();key.Reset();texture.Reset();frame={};
        }
        ~Buffer() { reset(); }
    };
    std::array<Buffer,2> buffers_;
    uint64_t session_{}, sourceRevision_{}, revision_{}, recenter_{}, nextCopy_{}, nextFrame_{};
    uint32_t producer_{}, consumer_{}, eye_{};
    LONG64 epoch_{};
    bool active_{};
    inline static std::atomic<uint64_t> nextGeneration_{GetTickCount64()<<16};
    static bool sourceMatches(const OverlaySlot& slot,uint64_t generation) {
        return generation && (slot.frames[0].generation==generation || slot.frames[1].generation==generation);
    }
    bool matches(const OverlayShared& shared,const OverlaySlot& slot,uint64_t session) const {
        return active_ && session_==session && shared.session==session &&
            shared.consumerPid==GetCurrentProcessId() && producer_==shared.producerPid &&
            consumer_==shared.streamConsumerPid && eye_==std::min(shared.streamEye,1u) &&
            epoch_==shared.presentationEpoch && sourceRevision_==slot.sourceRevision &&
            revision_==slot.revision && recenter_==slot.recenter;
    }
  public:
    static bool wanted(const OverlayShared& shared,const OverlaySlot& slot,bool enabled,uint64_t now) {
        return enabled && slot.enabled && slot.showInStream && slot.wheelModel[0] && slot.opacity>0 &&
            shared.producerPid && now>=shared.producerBeat && now-shared.producerBeat<3000 &&
            shared.streamConsumerPid && now>=shared.streamConsumerBeat && now-shared.streamConsumerBeat<3000;
    }
    static DXGI_FORMAT encodedFormat(DXGI_FORMAT format) {
        switch(format) {
        case DXGI_FORMAT_R8G8B8A8_TYPELESS:case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:case DXGI_FORMAT_R8G8B8A8_UNORM:
            return DXGI_FORMAT_R8G8B8A8_UNORM;
        case DXGI_FORMAT_B8G8R8A8_TYPELESS:case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:case DXGI_FORMAT_B8G8R8A8_UNORM:
            return DXGI_FORMAT_B8G8R8A8_UNORM;
        default:return DXGI_FORMAT_UNKNOWN;
        }
    }
    void reset(OverlaySlot* slot=nullptr) {
        if(slot) {slot->wheelStreamFrames={};slot->wheelStreamCurrent=0;}
        for(auto& buffer:buffers_)buffer.reset();
        active_=false;nextCopy_=0;
    }
    void refresh(OverlayShared& shared,unsigned index,uint64_t session,bool enabled,
                 ID3D11DeviceContext* context,uint64_t now) {
        auto& slot=shared.slots[index];
        if(!wanted(shared,slot,enabled,now) || !matches(shared,slot,session)) {
            reset(&slot);
            if(!wanted(shared,slot,enabled,now) || shared.session!=session ||
               shared.consumerPid!=GetCurrentProcessId())return;
            active_=true;session_=session;producer_=shared.producerPid;consumer_=shared.streamConsumerPid;
            eye_=std::min(shared.streamEye,1u);epoch_=shared.presentationEpoch;
            sourceRevision_=slot.sourceRevision;revision_=slot.revision;recenter_=slot.recenter;
        }
        for(unsigned i=0;i<buffers_.size();++i) {
            auto& buffer=buffers_[i];
            if(buffer.frame.pixels.generation && !sourceMatches(slot,buffer.frame.pose.sourceGeneration)) {
                slot.wheelStreamFrames[i]={};buffer.reset();continue;
            }
            if(!buffer.pending || !context)continue;
            BOOL complete=FALSE;
            const auto result=context->GetData(buffer.query.Get(),&complete,sizeof(complete),D3D11_ASYNC_GETDATA_DONOTFLUSH);
            if(result==S_FALSE || (result==S_OK && !complete))continue;
            if(FAILED(result)) {slot.wheelStreamFrames[i]={};buffer.reset();continue;}
            // Key 1 is an unconsumed publication; output acknowledges its copy
            // with key 0. Preserve it across the next append/capture handoff.
            const auto released=buffer.key->ReleaseSync(1);
            buffer.pending=false;
            if(FAILED(released)) {slot.wheelStreamFrames[i]={};buffer.reset();continue;}
            slot.wheelStreamFrames[i]=buffer.frame;
            slot.wheelStreamCurrent=i;
        }
    }
    bool copy(ID3D11Device* device,ID3D11DeviceContext* context,OverlayShared& shared,unsigned index,
              const OverlaySlot& config,const OverlayPose& pose,ID3D11Texture2D* source,unsigned eye,uint64_t now) {
        auto& slot=shared.slots[index];
        if(!source || !device || !context || !wanted(shared,slot,true,now) ||
           !matches(shared,slot,session_) || eye!=eye_ || now<nextCopy_ ||
           slot.revision!=config.revision || slot.sourceRevision!=config.sourceRevision ||
           slot.recenter!=config.recenter || !pose.valid || !sourceMatches(slot,pose.sourceGeneration))return false;
        D3D11_TEXTURE2D_DESC desc{};source->GetDesc(&desc);
        const auto format=encodedFormat(desc.Format);
        if(!desc.Width || !desc.Height || desc.Width>4096 || desc.Height>4096 || desc.ArraySize!=1 ||
           desc.MipLevels!=1 || desc.SampleDesc.Count!=1 || format==DXGI_FORMAT_UNKNOWN)return false;
        const unsigned current=slot.wheelStreamCurrent%2;
        const unsigned indexToWrite=slot.wheelStreamFrames[current].pixels.frameId?1-current:current;
        auto& buffer=buffers_[indexToWrite];
        if(buffer.pending)return false;
        if(buffer.texture && (buffer.frame.pixels.width!=desc.Width || buffer.frame.pixels.height!=desc.Height ||
                              buffer.frame.pixels.format!=uint32_t(format) ||
                              now-buffer.frame.tick>250)) {
            // A capture can be dropped entirely. Retire its resource instead of
            // reclaiming an unacknowledged texture underneath an old reader.
            slot.wheelStreamFrames[indexToWrite]={};buffer.reset();
        }
        if(!buffer.texture) {
            desc.Format=format;desc.Usage=D3D11_USAGE_DEFAULT;desc.CPUAccessFlags=0;
            desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            desc.MiscFlags=D3D11_RESOURCE_MISC_SHARED_NTHANDLE|D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
            ComPtr<IDXGIResource1> resource;
            D3D11_QUERY_DESC query{D3D11_QUERY_EVENT,0};
            if(FAILED(device->CreateTexture2D(&desc,nullptr,&buffer.texture)) ||
               FAILED(buffer.texture.As(&buffer.key)) || FAILED(buffer.texture.As(&resource)) ||
               FAILED(resource->CreateSharedHandle(nullptr,DXGI_SHARED_RESOURCE_READ|DXGI_SHARED_RESOURCE_WRITE,nullptr,&buffer.handle)) ||
               FAILED(device->CreateQuery(&query,&buffer.query))) {buffer.reset();return false;}
            buffer.frame.pixels={++nextGeneration_,reinterpret_cast<uint64_t>(buffer.handle),0,desc.Width,desc.Height,uint32_t(format)};
        }
        if(buffer.key->AcquireSync(0,0)!=S_OK)return false;
        // A frozen capture must stop finding the old identity before it can be overwritten.
        slot.wheelStreamFrames[indexToWrite]={};
        // Mesh rendering restores the application's predication. Copies must not
        // inherit an occlusion predicate that can silently suppress the transfer.
        ComPtr<ID3D11Predicate> predicate;BOOL predicateValue=FALSE;
        context->GetPredication(&predicate,&predicateValue);
        context->SetPredication(nullptr,FALSE);
        context->CopyResource(buffer.texture.Get(),source);
        context->End(buffer.query.Get());
        context->SetPredication(predicate.Get(),predicateValue);
        buffer.frame.pixels.frameId=++nextFrame_;
        buffer.frame.pose=pose;
        buffer.frame.pose.pixelWidth=desc.Width;buffer.frame.pose.pixelHeight=desc.Height;
        buffer.frame.tick=now;buffer.frame.eye=eye;
        buffer.pending=true;
        nextCopy_=now+(1000+std::clamp(shared.streamFps,1u,120u)-1)/std::clamp(shared.streamFps,1u,120u);
        return true;
    }
};
} // namespace og
