#pragma once
#include <d3d11.h>
#include "wheel_resources.hpp"
#include "driver_fit.h"
#include "wheel_ultralink.hpp"
#include "../include/artura_dials.hpp"
#include <array>
#include <cstdint>
#include <future>
#include <memory>
#include <string>

namespace ovrlay {
constexpr unsigned kWheelModels=5, kLightCount=88, kModelLightCount=96, kRingCount=17;
struct ModelLightsFrame { uint64_t sampled_tick_ms{}; uint32_t count{},ring_rotation{}; uint8_t rgba[96][4]{}; };
template<class T> struct Com {
    T* value{};
    Com()=default; ~Com(){reset();}
    Com(const Com&)=delete; Com& operator=(const Com&)=delete;
    void reset(){if(value)value->Release();value=nullptr;}
    T** put(){reset();return &value;}
    T* get() const{return value;}
    T* operator->() const{return value;}
    explicit operator bool() const{return value!=nullptr;}
};
struct MeshVertex { float position[3], normal[3], uv[2], lightGroup; };
static_assert(sizeof(MeshVertex)==36);
struct MeshEyeParameters {
    float modelToEye[12]{};
    float eyeLocal[4]{}; // xyz metres in shaft coordinates, w scene lighting strength (0..1)
    float aperture[4]{}; // centre x,y and full width,height at local z=0
    float fov[4]{}, rectangle[4]{}, depth[4]{};
    float model[4]{}; // model width metres, alpha, depth bias, depth array slice
    float clip[4]{}; // near, far, game depth enabled, reserved
    float effects[4]{1,0,0,1}; // Ring gain, glow strength, radius px, dot gain.
    float body[4]{1,1,1,1}; // brightness, contrast, saturation, gamma.
    float target[4]{}; // full width/height, quarter width/height.
    float probeUv[4]{}; // scale.xy and offset.zw from model XY to probe UV.
    float lightRotation[4]{0,0,0,1}; // rotating wheel into its neutral cockpit lighting frame
    float dialAngles[4]{}; // left/right radians; z enables reviewed Artura CAD spans
};
static_assert(sizeof(MeshEyeParameters)==256);
struct MeshLightsParameters {
    float colors[kModelLightCount][4]{};
    float centers[kRingCount][4]{};
    float options[4]{}; // enabled, quarter-turn offset (+4: material atlas), physical dot start, control mean (7/8: authored CAD ink).
};
static_assert(sizeof(MeshLightsParameters)==1824);
struct MeshTargets {
    Com<ID3D11Texture2D> depth,color,emission,blur[2],sampleColor,sampleEmission,sampleOcclusion;
    Com<ID3D11DepthStencilView> depthView;
    Com<ID3D11ShaderResourceView> colorSource,emissionSource,blurSource[2];
    Com<ID3D11RenderTargetView> colorTarget,emissionTarget,blurTarget[2];
    Com<ID3D11RenderTargetView> sampleColorTarget,sampleEmissionTarget,sampleOcclusionTarget;
    Com<ID3D11Texture2D> occlusion[2];
    Com<ID3D11ShaderResourceView> occlusionSource[2];
    Com<ID3D11RenderTargetView> occlusionTarget[2];
    uint32_t width{},height{},samples{};
    bool prepare(ID3D11Device*,uint32_t,uint32_t,bool bloom,bool masks,uint32_t sampleCount) noexcept;
};

// Intermediate targets are shared by slots at the same size, never across
// different detailed-wheel sizes. Retire a class when its final slot leaves it.
class MeshTargetCache {
    MeshTargets ordinary;
    std::unique_ptr<MeshTargets> driver;
    std::array<std::unique_ptr<MeshTargets>,3> detailed;
    std::array<unsigned,15> detailedUsers{};
    void useClass(unsigned slot,unsigned sizeClass) {
        if(detailedUsers.at(slot)==sizeClass)return;
        detailedUsers.at(slot)=sizeClass;
        for(unsigned i=0;i<detailed.size();++i) {
            bool used=false;for(unsigned user:detailedUsers)used|=user==i+1;
            if(!used)detailed[i].reset();
        }
    }
public:
    void useDetailed(unsigned slot,bool enabled) {
        if(!enabled)useClass(slot,0);
    }
    bool hasDetailed() const {for(const auto& item:detailed)if(item)return true;return false;}
    void releaseDriver() {driver.reset();}
    MeshTargets& select(bool withDriver,unsigned width,unsigned height,bool detailedModel=false,unsigned slot=0) {
        const unsigned sizeClass=width!=height?0:width==1024?1:width==1536?2:width==2048?3:0;
        if(sizeClass && ((detailedModel && !withDriver) || width==2048)) {
            useClass(slot,sizeClass);
            auto& item=detailed[sizeClass-1];
            if(!item)item=std::make_unique<MeshTargets>();
            return *item;
        }
        useClass(slot,0);
        if(withDriver) {
            if(!driver)driver=std::make_unique<MeshTargets>();
            return *driver;
        }
        return ordinary;
    }
};

struct MeshAsset {
    bool arturaMaterials{};
    bool gsiMaterials{};
    bool arturaDials{};
    Com<ID3D11Buffer> vertices,indices,tangents;
    Com<ID3D11Texture2D> atlas,material;
    Com<ID3D11ShaderResourceView> atlasView,materialView;
    uint32_t indexCount{},bodyIndexCount{};
    bool taggedLights{};
    float minimum[3]{},maximum[3]{},centers[kRingCount][4]{},probeUv[4]{};
    bool initialize(ID3D11Device*,const wchar_t*,uint32_t) noexcept;
};

// Shaders and per-slot targets are shared. Only requested immutable models get
// GPU resources; one background load may be pending, never waited on a frame.
struct DriverAsset;
struct WheelLabels;
class MeshRenderer {
    Com<ID3D11DeviceContext> deferred;
    Com<ID3D11VertexShader> vertex,tangentVertex,postVertex;
    Com<ID3D11PixelShader> pixel,emissionPixel,downsamplePixel,horizontalPixel,verticalPixel,compositePixel,copyPixel;
    Com<ID3D11PixelShader> bodyPixel,bodyEmissionPixel;
    Com<ID3D11InputLayout> layout,tangentLayout;
    Com<ID3D11Buffer> constants,lightConstants,labelConstants;
    Com<ID3D11SamplerState> sampler,labelSampler;
    Com<ID3D11RasterizerState> rasterizer;
    Com<ID3D11DepthStencilState> depthState,noDepthState;
    uint32_t samples{1};
    MeshTargetCache targetCache;
    bool coloredLights{},pipelineReady{},lightsNeedUpload{};
    MeshLightsParameters lights{};
    WheelMeshCache<MeshAsset> models;
    MeshAsset* active{};
    og::artura::Reader dialInput;
    WheelMeshCache<DriverAsset> drivers;
    DriverAsset* driver{};
    bool fitLimitedState{};
    unsigned activeSlot{},activeKind{};
    std::shared_ptr<WheelLabels> labels;
    bool labelsIdle() const noexcept;
    void forgetLabels(unsigned slot) noexcept;
public:
    bool initializePipeline(ID3D11Device*) noexcept;
    bool selectModel(ID3D11Device*,unsigned slot,const std::wstring& path,unsigned kind,unsigned deviceKind) noexcept;
    bool selectDriver(ID3D11Device*,unsigned slot,const std::wstring& path,float radians,
                      const float (&neutralToWheel)[12],unsigned glove,unsigned suit,bool torso,bool legs,
                      const DriverFit& fit={},float wheelWidth=.3f,const DriverMount& mountSettings={}) noexcept;
    bool driverFitLimited() const noexcept;
    void forgetDriver(unsigned slot) {
        drivers.forget(slot);driver=nullptr;fitLimitedState=false;drivers.collect();
        if(!drivers.hasAssets())targetCache.releaseDriver();
    }
    bool driverFailed(unsigned slot) const {return drivers.failed(slot);}
    bool failed(unsigned slot) const {return models.failed(slot);}
    void releaseDetailedTargets(unsigned slot) {targetCache.useDetailed(slot,false);}
    void forgetModel(unsigned slot) {models.forget(slot);forgetDriver(slot);forgetLabels(slot);targetCache.useDetailed(slot,false);active=nullptr;}
    bool ready() const noexcept { return pipelineReady && active && active->indexCount && active->atlasView; }
    bool idle() const {
        return models.idle() && drivers.idle() && labelsIdle();
    }
    // Called per selected model/stereo pair. Both eyes use the same snapshot,
    // including when IPC is contended and the previous sample has expired.
    void setLights(bool enabled,const ModelLightsFrame&,uint64_t now) noexcept;
    void setUltraLink(ID3D11Device*,bool enabled,const og::WheelUltraLinkFrame&,uint64_t now) noexcept;
    // Derive the exact aperture for this eye from all eight model box corners.
    // Eye position, size and model transform must already be populated.
    bool aperture(MeshEyeParameters&,const float* visiblePlane=nullptr) const noexcept;
    bool render(ID3D11Device*,ID3D11DeviceContext*,ID3D11Texture2D*,DXGI_FORMAT,
                ID3D11ShaderResourceView* depth,const MeshEyeParameters&,ID3D11RenderTargetView*,
                ID3D11ShaderResourceView* screen,uint32_t eye,
                ID3D11ShaderResourceView* sceneProbe=nullptr,float ambientLight=0) noexcept;
};
}
