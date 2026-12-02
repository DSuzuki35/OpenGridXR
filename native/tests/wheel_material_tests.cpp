#include "wheel_model.hpp"
#include "../wheels/mesh_renderer.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace ovrlay;
namespace fs=std::filesystem;
using Pixel=std::array<uint8_t,4>;

static void check(bool result,const char* message) {
    if(!result) throw std::runtime_error(message);
}

struct Fixtures {
    fs::path directory=fs::temp_directory_path()/("opengrid-material-"+std::to_string(GetCurrentProcessId()));
    Fixtures() { check(fs::create_directory(directory),"create private fixture directory"); }
    ~Fixtures() { std::error_code ignored; fs::remove_all(directory,ignored); }
    fs::path write(const char* name,uint32_t version,uint8_t alpha,Pixel surface,float group=0,
                   Pixel bodyAlbedo=Pixel{105,110,115,255}) {
        fs::path path=directory/name;
        std::ofstream out(path,std::ios::binary);
        const char magic[8]={'A','G','M','E','S','H','1',0};
        const uint32_t header[]{version,4,6,1,1,0};
        auto bytes=[&](const auto& values){out.write(reinterpret_cast<const char*>(&values),sizeof(values));};
        bytes(magic);bytes(header);
        for(unsigned i=0;i<4;i++) {
            MeshVertex vertex{{(i&1)?.5f:-.5f,(i&2)?.5f:-.5f,0},{0,0,1},{.5f,.5f},group};
            bytes(vertex);
        }
        const uint32_t indices[]{0,1,2,1,3,2};
        Pixel albedo=group ? Pixel{255,255,255,alpha} : bodyAlbedo;
        albedo[3]=alpha;
        bytes(indices);
        if(version==7)for(unsigned i=0;i<4;++i){const float t[]{1,0,0,1};bytes(t);}
        bytes(albedo);
        if(version>=6) bytes(surface);
        check(bool(out),"write material fixture");
        return path;
    }
    // A calibrated sleeve plane in front of the opaque wheel. Its shoulder is
    // at z=.10 m; moving the plane samples the fade without relying on artwork.
    fs::path sleeve(const char* name,float z) {
        const auto path=directory/name;
        std::ofstream out(path,std::ios::binary);
        auto bytes=[&](const auto& value){out.write(reinterpret_cast<const char*>(&value),sizeof(value));};
        out.write("AGDRVR1",8);
        const uint32_t header[]{5,4,6,1,241,2,1};bytes(header);
        for(unsigned c=0;c<4;c++) {
            const float attributes[]{c&1?.5f:-.5f,c&2?.5f:-.5f,z/.3f,0,0,1,.75f,.5f,1};
            const uint32_t joints[4]{};const float weights[]{1,0,0,0};
            bytes(attributes);bytes(joints);bytes(weights);
        }
        const uint32_t indices[]{0,1,2,1,3,2};bytes(indices);
        const driver_fit::Matrix identity;
        for(unsigned f=0;f<241;f++)bytes(identity);
        const float bounds[]{-.5f,-.5f,z/.3f,.5f,.5f,z/.3f};
        for(unsigned i=0;i<241*4;i++)bytes(bounds);
        const driver_fit::Metadata metadata{.3f,{0,0,0},{.2f,.2f},{.2f,.2f}};bytes(metadata);
        const uint32_t role=0;bytes(role);
        driver_fit::Frame frame;
        for(auto& side:frame.points) {
            const driver_fit::Vec points[]{{0,0,.1f},{.132287566f,0,-.05f},{0,0,-.2f},
                {0,-.15f,0},{0,-.3f,0},{0,-.45f,0},{0,0,-.3f}};
            for(unsigned i=0;i<7;i++)side[i]=points[i]*(1/.3f);
        }
        for(unsigned f=0;f<241;f++)bytes(frame);
        const Pixel cloth{180,180,180,0},normal{128,128,255,255};
        bytes(cloth);bytes(cloth);bytes(normal);bytes(normal);
        check(bool(out),"write calibrated sleeve fixture");
        return path;
    }
};

int main() {
    try {
        Com<ID3D11Device> dev;
        Com<ID3D11DeviceContext> context;
        check(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,
            D3D11_SDK_VERSION,dev.put(),nullptr,context.put())),"create WARP device");
        {
            MeshTargetCache cache;
            const unsigned sizes[]{1024,1536,2048};
            Com<ID3D11Texture2D> originalDepth[3];
            for(unsigned slot=0;slot<3;slot++) {
                auto& targets=cache.select(false,sizes[slot],sizes[slot],true,slot);
                check(targets.prepare(dev.get(),sizes[slot],sizes[slot],false,false,1),"allocate detailed size class");
                originalDepth[slot].value=targets.depth.get();originalDepth[slot]->AddRef();
            }
            for(unsigned round=0;round<4;round++)for(unsigned slot=0;slot<3;slot++) {
                auto& targets=cache.select(false,sizes[slot],sizes[slot],true,slot);
                check(targets.prepare(dev.get(),sizes[slot],sizes[slot],false,false,1) &&
                      targets.depth.get()==originalDepth[slot].get(),
                      "alternating detailed sizes preserve each class's GPU resources");
            }
            auto& ordinary=cache.select(false,1024,1024,false,3);
            check(ordinary.prepare(dev.get(),1024,1024,false,false,1),"allocate ordinary wheel targets");
            auto* ordinaryDepth=ordinary.depth.get();
            check(ordinaryDepth!=originalDepth[0].get(),"ordinary wheel remains separate from detailed 1024 targets");
            auto& driver=cache.select(true,4096,4096,false,4);
            check(driver.prepare(dev.get(),4096,4096,true,false,og::wheel_render_samples(4096,4)),"4K driver retains separate resources");
            check(driver.samples==1 && !driver.sampleColor && !driver.sampleEmission,"4K avoids multiplying memory by four MSAA samples");
            cache.releaseDriver();
            check(cache.select(false,2048,2048,true,2).depth.get()==originalDepth[2].get(),"driver release preserves detailed targets");
            check(cache.select(false,1024,1024,true,5).depth.get()==originalDepth[0].get(),"two slots at the same size share resources");
            cache.select(false,1536,1536,true,0);
            check(cache.select(false,1024,1024,true,5).depth.get()==originalDepth[0].get(),"resizing one slot preserves a class still in use");
            cache.useDetailed(5,false);
            auto& resized=cache.select(false,1024,1024,true,5);
            check(resized.prepare(dev.get(),1024,1024,false,false,1) && resized.depth.get()!=originalDepth[0].get(),
                  "disabling the final class user releases its resources");
            cache.select(false,1536,1536,true,5);
            auto& returned=cache.select(false,1024,1024,true,0);
            check(!returned.depth,"resizing the final class user releases its resources");
            for(unsigned slot:{0u,1u,2u,5u})cache.useDetailed(slot,false);
            check(!cache.hasDetailed(),"disabling all detailed slots releases every detailed size class");
            check(cache.select(false,1024,1024,false,3).depth.get()==ordinaryDepth,"detailed release preserves ordinary wheel targets");
        }
        Fixtures fixtures;
        const Pixel polished{128,128,50,200},rough{128,128,220,200},tilted{180,170,50,200};
        const auto polishedFile=fixtures.write("polished.agm",6,0,polished);
        const auto roughFile=fixtures.write("rough.agm",6,0,rough);
        const auto tiltedFile=fixtures.write("tilted.agm",6,0,tilted);
        const auto labelFile=fixtures.write("white-label.agm",6,255,rough,201);
        const auto legacyFile=fixtures.write("legacy.agm",5,255,{});
        const auto tangentFile=fixtures.write("tangent.agm",7,0,polished);
        const auto tangentTilted=fixtures.write("tangent-tilted.agm",7,0,tilted);
        const auto invalidTangent=fixtures.write("invalid-tangent.agm",7,0,polished);
        {std::fstream file(invalidTangent,std::ios::binary|std::ios::in|std::ios::out);
         file.seekp(32+4*36+6*4+12);const float zero=0;file.write(reinterpret_cast<const char*>(&zero),4);}
        const auto truncated=fixtures.write("short.agm",6,0,polished);
        fs::resize_file(truncated,fs::file_size(truncated)-1);
        const auto extra=fixtures.write("extra.agm",6,0,polished);
        {std::ofstream trailing(extra,std::ios::binary|std::ios::app);trailing.put(0);}
        for(const auto& file:{truncated,extra,invalidTangent}) {
            MeshAsset asset;
            check(!asset.initialize(dev.get(),file.c_str(),7),"reject incorrect material payload length");
        }
        MeshRenderer renderer;
        check(renderer.initializePipeline(dev.get()),"compile material and legacy shaders");
        constexpr unsigned size=64;
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=desc.Height=size;desc.SampleDesc.Count=desc.ArraySize=desc.MipLevels=1;
        desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;desc.BindFlags=D3D11_BIND_RENDER_TARGET;
        Com<ID3D11Texture2D> target,staging;
        Com<ID3D11RenderTargetView> view;
        check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,target.put())) &&
              SUCCEEDED(dev->CreateRenderTargetView(target.get(),nullptr,view.put())),"create output");
        desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,staging.put())),"create readback");
        unsigned previousKind=7;
        auto render=[&](const fs::path& path,float eyeX,float eyeY=0,float wheelRoll=0,int redLed=-1,unsigned kind=7) {
            // The immutable asset cache keys by path. Reload when testing the
            // same bytes under a different model's material policy.
            if(kind!=previousKind) {renderer.forgetModel(0);previousKind=kind;}
            const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(4);
            while(!renderer.selectModel(dev.get(),0,path.wstring(),kind,kind)) {
                check(!renderer.failed(0) && std::chrono::steady_clock::now()<deadline,"load fixture");
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            ModelLightsFrame lights{};
            lights.count=96;lights.sampled_tick_ms=100;
            if(redLed>=0) lights.rgba[0][0]=uint8_t(redLed);
            renderer.setLights(redLed>=0,lights,100);
            MeshEyeParameters p{};
            p.eyeLocal[0]=eyeX;p.eyeLocal[1]=eyeY;p.eyeLocal[2]=.5f;p.model[0]=.3f;p.model[1]=1;
            p.lightRotation[2]=std::sin(wheelRoll*.5f);p.lightRotation[3]=std::cos(wheelRoll*.5f);
            check(renderer.aperture(p),"project fixture");
            check(renderer.render(dev.get(),context.get(),target.get(),desc.Format,nullptr,p,view.get(),nullptr,0),"render fixture");
            context->CopyResource(staging.get(),target.get());
            D3D11_MAPPED_SUBRESOURCE mapped{};
            check(SUCCEEDED(context->Map(staging.get(),0,D3D11_MAP_READ,0,&mapped)),"read back fixture");
            const auto* center=static_cast<const uint8_t*>(mapped.pData)+(size/2)*mapped.RowPitch+(size/2)*4;
            Pixel result{center[0],center[1],center[2],center[3]};
            context->Unmap(staging.get(),0);
            return result;
        };
        auto different=[](Pixel a,Pixel b) {
            for(unsigned c=0;c<3;++c) if(std::abs(int(a[c])-int(b[c]))>2) return true;
            return false;
        };
        const Pixel legacy=render(legacyFile,0),smooth=render(polishedFile,0);
        check(legacy[3]==255 && smooth[3]==255,"v5 opacity and v6 zero AO retain full coverage");
        check(different(smooth,render(polishedFile,.58f,-.375f)),"specular reflection changes with viewing angle");
        check(different(smooth,render(roughFile,0)),"roughness changes the highlight");
        check(different(smooth,render(tiltedFile,0)),"encoded normals change the highlight");
        const auto tangent=render(tangentFile,0);
        check(tangent[3]==255 && different(tangent,render(tangentTilted,0)),"source tangent normal map shades the original vertex frame");
        const Pixel upright=render(tiltedFile,.1f);
        check(different(upright,render(tiltedFile,.1f,0,1.57079633f)),"steering rotation changes cockpit reflections");
        const Pixel unlit=render(labelFile,0);
        const Pixel black=render(labelFile,0,0,0,0),red=render(labelFile,0,0,0,255);
        check(black[3]==255 && black[0]>0 && black[0]+10<unlit[0] && black[0]<145,
              "a live black LED leaves a dim opaque substrate on printed white ink");
        check(red[0]>black[0]+60 && red[1]==black[1] && red[2]==black[2],"live red follows the selected cap channel");

        const Pixel darkAlbedo{5,5,5,255},gripSurface{128,128,150,0};
        const auto gripFile=fixtures.write("dark-grip.agm",7,255,gripSurface,0,darkAlbedo);
        auto profile=[&](const fs::path& path,unsigned kind,float eyeX=.58f,float eyeY=-.375f) {
            return render(path,eyeX,eyeY,0,-1,kind);
        };
        const auto ordinaryGrip=profile(gripFile,0);
        for(unsigned kind:{7u,8u}) {
            const auto grip=profile(gripFile,kind);
            check(grip[3]==255,"GSI matte response preserves opaque coverage");
            for(unsigned c=0;c<3;++c)
                check(grip[c]+4<ordinaryGrip[c],"GSI dark rough dielectric reduces off-axis glare");
            check(std::abs(int(grip[0])-int(grip[2]))<=2,
                  "neutral GSI grip does not acquire a blue reflection tint");
        }
        check(profile(gripFile,0)==ordinaryGrip,"switching away from GSI clears its material response");

        const auto metalFile=fixtures.write("dark-metal.agm",7,255,{128,128,150,255},0,darkAlbedo);
        const auto glassFile=fixtures.write("dark-glass.agm",7,255,{128,128,13,0},0,darkAlbedo);
        const auto brightFile=fixtures.write("bright-print.agm",7,255,gripSurface,0,{160,160,160,255});
        const auto faceFile=fixtures.write("source-face.agm",7,255,{128,128,105,78},0,darkAlbedo);
        const auto oldMaterial=fixtures.write("old-dark-material.agm",6,255,gripSurface,0,darkAlbedo);
        const auto oldDiffuse=fixtures.write("old-dark-diffuse.agm",5,255,{},0,darkAlbedo);
        for(const auto& file:{metalFile,glassFile,brightFile,faceFile,oldMaterial,oldDiffuse}) {
            const auto ordinary=profile(file,0);
            for(unsigned kind:{7u,8u})
                check(!different(ordinary,profile(file,kind)),
                      "GSI policy preserves metals, glass, printing, source face and legacy formats");
        }

        // Adjacent encoded texels can straddle these values after filtering.
        // Check the blend ends, its middle and the former hard thresholds;
        // allow six sRGB levels for legitimate slope and 8-bit quantization.
        unsigned sweepId=0;
        auto adjacent=[&](unsigned channel,unsigned first) {
            Pixel samples[2];
            for(unsigned side=0;side<2;++side) {
                Pixel albedo=darkAlbedo,surface=gripSurface;
                const auto value=static_cast<uint8_t>(first+side);
                if(channel==0) albedo={value,value,value,255};
                else surface[channel]=value;
                const auto name="blend-"+std::to_string(sweepId++)+".agm";
                samples[side]=profile(fixtures.write(name.c_str(),7,255,surface,0,albedo),7);
            }
            for(unsigned c=0;c<3;++c)
                check(std::abs(int(samples[0][c])-int(samples[1][c]))<=6,
                      "adjacent GSI material texels have no abrupt shading contour");
        };
        for(unsigned value:{32u,41u,48u}) adjacent(0,value); // sRGB albedo: linear .015 to .03
        for(unsigned value:{114u,127u,140u}) adjacent(2,value); // roughness: .45 to .55
        for(unsigned value:{4u,15u,25u}) adjacent(3,value); // metalness: .02 to .10
        for(unsigned value:{203u,216u,229u}) adjacent(2,value); // rough rubber: .80 to .90

        check(render(legacyFile,0)==legacy,"switching back to v5 clears material state");
        const auto hiddenSleeve=fixtures.sleeve("hidden.agd",.10f);
        const auto partialSleeve=fixtures.sleeve("partial.agd",.265f);
        const auto solidSleeve=fixtures.sleeve("solid.agd",.40f);
        // Exercise both the MSAA wheel path and the single-sample driver path.
        for(unsigned dimension:{64u,2052u}) {
            desc.Width=desc.Height=dimension;desc.Usage=D3D11_USAGE_DEFAULT;
            desc.BindFlags=D3D11_BIND_RENDER_TARGET;desc.CPUAccessFlags=0;
            check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,target.put())) &&
                  SUCCEEDED(dev->CreateRenderTargetView(target.get(),nullptr,view.put())),"create shoulder overlap target");
            desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,staging.put())),"create shoulder readback");
            auto overlap=[&](const fs::path& sleeve,bool torso) {
                renderer.forgetDriver(0);
                if(!sleeve.empty()) {
                    const float mount[]{1,0,0,0,0,1,0,0,0,0,1,0};
                    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(4);
                    while(!renderer.selectDriver(dev.get(),0,sleeve.wstring(),0,mount,0,2,torso,false,{},.3f,{})) {
                        check(!renderer.driverFailed(0) && !renderer.driverFitLimited() &&
                              std::chrono::steady_clock::now()<deadline,"load calibrated shoulder fixture");
                        std::this_thread::sleep_for(std::chrono::milliseconds(2));
                    }
                }
                MeshEyeParameters p{};p.eyeLocal[2]=.5f;p.model[0]=.3f;p.model[1]=1;
                check(renderer.aperture(p),"project shoulder fixture");
                p.aperture[0]=p.aperture[1]=0;p.aperture[2]=p.aperture[3]=.3f;
                check(renderer.render(dev.get(),context.get(),target.get(),desc.Format,nullptr,p,view.get(),nullptr,0),"render shoulder overlap");
                context->CopyResource(staging.get(),target.get());
                D3D11_MAPPED_SUBRESOURCE mapped{};
                check(SUCCEEDED(context->Map(staging.get(),0,D3D11_MAP_READ,0,&mapped)),"read shoulder overlap");
                std::array<Pixel,64> pixels;
                for(unsigned y=0;y<8;y++)for(unsigned x=0;x<8;x++) {
                    const auto* at=static_cast<const uint8_t*>(mapped.pData)+(dimension/2-4+y)*mapped.RowPitch+(dimension/2-4+x)*4;
                    std::copy_n(at,4,pixels[y*8+x].begin());
                }
                context->Unmap(staging.get(),0);return pixels;
            };
            const auto background=overlap({},false);
            const auto hidden=overlap(hiddenSleeve,false);
            check(hidden==background,"fully faded shoulder reveals the wheel without erasing its pixels");
            const auto partial=overlap(partialSleeve,false),solid=overlap(partialSleeve,true);
            unsigned revealed=0,covered=0;
            for(unsigned i=0;i<partial.size();i++) {
                check(partial[i][3]==255,"partial shoulder fade never punches an alpha hole in the wheel");
                revealed+=partial[i]==background[i];covered+=partial[i]==solid[i];
            }
            check(revealed>16 && covered>16 && revealed+covered==64,
                  "partial shoulder coverage reveals both the opaque wheel and sleeve");
            check(overlap(solidSleeve,false)==overlap(solidSleeve,true),"sleeves away from the shoulder remain solid");
            renderer.forgetDriver(0);
        }
        std::cout<<"PASS: WARP material shading, detailed size-class reuse/release, shoulder overlap coverage, legacy fallback and payload validation.\n";
        return 0;
    } catch(const std::exception& error) {std::cerr<<error.what()<<'\n';return 1;}
}
