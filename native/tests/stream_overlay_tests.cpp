#include "channel.hpp"
#include "core.hpp"
#include "overlay_geometry.hpp"
#include "overlay_transport.hpp"
#include "stream_overlay_renderer.hpp"
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <d3d11_1.h>
#include <dxgi1_2.h>
#include <future>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <thread>
#include <vector>
#include <wrl/client.h>
using Microsoft::WRL::ComPtr;
void check(bool value, const char *message) {
    if (!value)
        throw std::runtime_error(message);
}
struct Texture {
    ComPtr<ID3D11Texture2D> image;
    ComPtr<IDXGIKeyedMutex> key;
    HANDLE handle{};
    ~Texture() {
        if (handle)
            CloseHandle(handle);
    }
};
og::CapturedOverlay panel() {
    og::CapturedOverlay p{};
    p.valid = 1;
    p.sourceRevision = 1;
    p.pixelWidth = 32;
    p.pixelHeight = 16;
    for (unsigned i = 0; i < 4; ++i) {
        p.corners[i][0] = (i & 1) ? .4f : -.4f;
        p.corners[i][1] = (i & 2) ? -.2f : .2f;
        p.corners[i][2] = -1;
    }
    return p;
}
int listen(ID3D11Device *device, ID3D11DeviceContext *context, unsigned seconds) {
    og::StreamOverlayRenderer renderer;
    check(renderer.initialize(device, context, "test"), "listener initializes");
    og::OverlayChannel poses;
    check(poses.open("test"), "listener pose mapping");
    og::SharedFrame captured{};
    vrst::Warp warp{};
    D3D11_TEXTURE2D_DESC d{};
    d.Width = d.Height = 100;
    d.ArraySize = d.MipLevels = d.SampleDesc.Count = 1;
    d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.BindFlags = D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> target, read;
    ComPtr<ID3D11RenderTargetView> rtv;
    check(SUCCEEDED(device->CreateTexture2D(&d, nullptr, &target)) &&
              SUCCEEDED(device->CreateRenderTargetView(target.Get(), nullptr, &rtv)),
          "listener canvas");
    d.BindFlags = 0;
    d.Usage = D3D11_USAGE_STAGING;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    check(SUCCEEDED(device->CreateTexture2D(&d, nullptr, &read)), "listener readback");
    std::cout << "{\"op\":\"stream-fixture\",\"ready\":true}" << std::endl;
    auto end = GetTickCount64() + seconds * 1000;
    unsigned frame = 0;
    while (GetTickCount64() < end) {
        float bg[]{0, 0, 0, 1};
        context->ClearRenderTargetView(rtv.Get(), bg);
        captured.overlays = {};
        // The listener's synthetic raw camera and receiver spaces are identity.
        // Production instead gets these corners atomically with captured pixels.
        if (poses.lock()) {
            auto snapshot = *poses.data();
            poses.unlock();
            captured.producer = snapshot.consumerPid;
            captured.overlaySession = snapshot.session;
            captured.overlayConsumerPid = snapshot.consumerPid;
            captured.overlayProducerPid = snapshot.producerPid;
            XrPosef identity{{0, 0, 0, 1}, {}};
            for (unsigned i = 0; i < 15; ++i)
                if (snapshot.slots[i].pose.valid)
                    og::capture_overlay_corners(snapshot.slots[i].pose, identity, identity,
                                                captured.overlays[i]);
        }
        renderer.draw(rtv.Get(), 100, 100, captured, warp);
        if ((frame++ % 30) == 0) {
            context->CopyResource(read.Get(), target.Get());
            D3D11_MAPPED_SUBRESOURCE m{};
            check(SUCCEEDED(context->Map(read.Get(), 0, D3D11_MAP_READ, 0, &m)),
                  "listener readback maps");
            auto at = [&](unsigned x, unsigned y) {
                return reinterpret_cast<uint32_t *>(static_cast<char *>(m.pData) +
                                                    y * m.RowPitch)[x];
            };
            std::cout << "{\"op\":\"stream-frame\",\"pixelCenter\":" << at(50, 50)
                      << ",\"pixelDefault\":" << at(50, 75) << ",\"pixelCorner\":" << at(0, 0)
                      << "}" << std::endl;
            context->Unmap(read.Get(), 0);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
    renderer.reset();
    return 0;
}
int main(int argc, char **argv) {
    try {
        std::string wanted;
        bool listener = false;
        unsigned seconds = 30;
        for (int i = 1; i < argc; ++i) {
            std::string arg = argv[i];
            if (arg == "--listen")
                listener = true;
            else if (arg == "--seconds" && i + 1 < argc) {
                auto value = std::stoul(argv[++i]);
                check(value >= 1 && value <= 300, "listener duration1..300s");
                seconds = unsigned(value);
            } else if (arg == "--adapter" && i + 1 < argc)
                wanted = argv[++i];
            else if (arg == "NVIDIA")
                wanted = arg;
            else
                throw std::runtime_error("invalid test argument");
        }
        ComPtr<IDXGIFactory1> factory;
        check(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))), "DXGI factory");
        ComPtr<IDXGIAdapter1> adapter;
        for (UINT i = 0;; ++i) {
            ComPtr<IDXGIAdapter1> a;
            if (factory->EnumAdapters1(i, &a) == DXGI_ERROR_NOT_FOUND)
                break;
            DXGI_ADAPTER_DESC1 d{};
            a->GetDesc1(&d);
            std::string name;
            for (auto c : d.Description) {
                if (!c)
                    break;
                name += c < 128 ? char(c) : '?';
            }
            if (!(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) &&
                (wanted.empty() || name.find(wanted) != std::string::npos)) {
                adapter = a;
                std::cout << "Adapter: " << name << '\n';
                break;
            }
        }
        check(bool(adapter), "requested hardware adapter available");
        ComPtr<ID3D11Device> device;
        ComPtr<ID3D11DeviceContext> context;
        check(SUCCEEDED(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr,
                                          D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                                          D3D11_SDK_VERSION, &device, nullptr, &context)),
              "D3D11 device");
        if (listener)
            return listen(device.Get(), context.Get(), seconds);
        og::OverlayChannel channel;
        check(channel.open("test") && channel.lock(1000), "isolated test mapping");
        *channel.data() = og::OverlayShared{};
        channel.data()->producerPid = GetCurrentProcessId();
        channel.data()->producerBeat = GetTickCount64();
        channel.data()->session = 1;
        channel.unlock();
        std::array<std::array<Texture, 2>, 2> textures;
        for (unsigned slot = 0; slot < 2; ++slot)
            for (unsigned index = 0; index < 2; ++index) {
                auto &t = textures[slot][index];
                D3D11_TEXTURE2D_DESC d{};
                d.Width = 32;
                d.Height = 16;
                d.ArraySize = d.MipLevels = d.SampleDesc.Count = 1;
                d.Format = slot ? DXGI_FORMAT_B8G8R8A8_TYPELESS : DXGI_FORMAT_R8G8B8A8_TYPELESS;
                d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                d.MiscFlags =
                    D3D11_RESOURCE_MISC_SHARED_NTHANDLE | D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
                check(SUCCEEDED(device->CreateTexture2D(&d, nullptr, &t.image)) &&
                          SUCCEEDED(t.image.As(&t.key)),
                      "shared source allocation");
                ComPtr<IDXGIResource1> r;
                t.image.As(&r);
                check(SUCCEEDED(r->CreateSharedHandle(
                          nullptr, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, nullptr,
                          &t.handle)),
                      "shared source handle");
            }
        auto publish = [&](unsigned slot, unsigned index, uint64_t frame, uint32_t color,
                           bool ramp = false) {
            auto &t = textures[slot][index];
            check(t.key->AcquireSync(0, 1000) == S_OK, "producer owns independent stream key");
            std::vector<uint32_t> pixels(32 * 16, color);
            if (ramp)
                for (unsigned y = 0; y < 16; ++y)
                    for (unsigned x = 0; x < 32; ++x)
                        pixels[y * 32 + x] = 0xff000000 | uint32_t(std::lround(x * 255. / 31));
            context->UpdateSubresource(t.image.Get(), 0, nullptr, pixels.data(), 32 * 4, 0);
            context->Flush();
            t.key->ReleaseSync(1);
            check(channel.lock(1000), "publish lock");
            auto &s = channel.data()->slots[slot];
            s.streamCurrent = index;
            s.streamFrames[index] = {
                uint64_t(slot * 2 + index + 1),
                reinterpret_cast<uint64_t>(t.handle),
                frame,
                32,
                16,
                uint32_t(slot ? DXGI_FORMAT_B8G8R8A8_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM)};
            channel.data()->producerBeat = GetTickCount64();
            channel.unlock();
        };
        auto edit = [&](auto fn) {
            check(channel.lock(1000), "configure lock");
            fn(*channel.data());
            channel.unlock();
        };
        edit([](auto &d) {
            for (unsigned i = 0; i < 2; ++i) {
                auto &s = d.slots[i];
                s.enabled = 1;
                s.opacity = 1;
                s.sourceRevision = 1;
            }
        });
        D3D11_TEXTURE2D_DESC d{};
        d.Width = d.Height = 100;
        d.ArraySize = d.MipLevels = d.SampleDesc.Count = 1;
        d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        d.BindFlags = D3D11_BIND_RENDER_TARGET;
        ComPtr<ID3D11Texture2D> target, read;
        ComPtr<ID3D11RenderTargetView> rtv;
        check(SUCCEEDED(device->CreateTexture2D(&d, nullptr, &target)) &&
                  SUCCEEDED(device->CreateRenderTargetView(target.Get(), nullptr, &rtv)),
              "canvas allocation");
        d.BindFlags = 0;
        d.Usage = D3D11_USAGE_STAGING;
        d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        check(SUCCEEDED(device->CreateTexture2D(&d, nullptr, &read)), "test readback allocation");
        og::StreamOverlayRenderer renderer;
        check(channel.lock(), "hold Clean Output overlay startup handshake");
        auto starting=std::async(std::launch::async,[&]{return renderer.initialize(device.Get(),context.Get(),"test");});
        check(starting.get(), "contended stream renderer retains its device");
        channel.unlock();
        Sleep(275);
        og::SharedFrame captured{};
        captured.overlays[0] = panel();
        captured.overlays[1] = panel();
        vrst::Warp warp{};
        captured.overlaySession = 1;
        captured.overlayProducerPid = GetCurrentProcessId();
        ComPtr<ID3D11ShaderResourceView> depthView;
        auto render = [&](bool blue = false) {
            float bg[]{0, 0, blue ? 1.f : 0.f, 1};
            context->ClearRenderTargetView(rtv.Get(), bg);
            renderer.draw(rtv.Get(), 100, 100, captured, warp, depthView.Get());
            context->CopyResource(read.Get(), target.Get());
            D3D11_MAPPED_SUBRESOURCE m{};
            check(SUCCEEDED(context->Map(read.Get(), 0, D3D11_MAP_READ, 0, &m)), "readback maps");
            std::vector<uint32_t> result(10000);
            for (unsigned y = 0; y < 100; ++y)
                memcpy(result.data() + y * 100, static_cast<char *>(m.pData) + y * m.RowPitch, 400);
            context->Unmap(read.Get(), 0);
            return result;
        };
        auto pixel = [](const auto &p, unsigned x = 50, unsigned y = 50) { return p[y * 100 + x]; };
        publish(0, 0, 1, 0xff0000ff);
        publish(1, 0, 1, 0xff00ff00);
        check(pixel(render()) == 0xff000000, "private overlays are never composed");
        edit([](auto &d) { d.slots[0].showInStream = 1; });
        auto pixels = render();
        check(pixel(pixels) == 0xff0000ff, "selected RGBA source appears");
        publish(0, 1, 2, 0xff00ff00);
        check(textures[0][1].key->AcquireSync(1, 0) == S_OK, "hold next flat stream transfer");
        check(pixel(render()) == 0xff0000ff,
              "busy next flat frame preserves the last completed dashboard without flicker");
        textures[0][1].key->ReleaseSync(1);
        check(pixel(render()) == 0xff00ff00, "flat dashboard advances when next transfer is readable");
        publish(0, 0, 3, 0xff0000ff);
        check(pixel(render()) == 0xff0000ff, "flat stream ring rotates back without a blank frame");
        // A wheel source must not silently become its flat dashboard in Output.
        edit([](auto &d) { d.slots[0].wheelModel[0] = 'w'; });
        check(pixel(render()) == 0xff000000, "wheel without rendered pixels never falls back to dashboard");
        // The XR consumer owns these NT handles. Use an invalid web owner PID
        // so opening from the dashboard producer cannot accidentally pass.
        Texture wheelTexture;
        D3D11_TEXTURE2D_DESC wheelDesc{};
        wheelDesc.Width = 4096;
        wheelDesc.Height = 16;
        wheelDesc.ArraySize = wheelDesc.MipLevels = wheelDesc.SampleDesc.Count = 1;
        wheelDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        wheelDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        wheelDesc.MiscFlags = D3D11_RESOURCE_MISC_SHARED_NTHANDLE | D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
        check(SUCCEEDED(device->CreateTexture2D(&wheelDesc, nullptr, &wheelTexture.image)) &&
                  SUCCEEDED(wheelTexture.image.As(&wheelTexture.key)), "4096 wheel shared texture");
        ComPtr<IDXGIResource1> wheelResource;
        wheelTexture.image.As(&wheelResource);
        check(SUCCEEDED(wheelResource->CreateSharedHandle(nullptr,
                  DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, nullptr,
                  &wheelTexture.handle)), "wheel shared handle");
        check(wheelTexture.key->AcquireSync(0, 0) == S_OK, "wheel producer owns key");
        std::vector<uint32_t> wheelPixels(4096 * 16, 0x800000ff);
        for (unsigned y = 0; y < 16; ++y)
            std::fill_n(wheelPixels.data() + y * 4096 + 3072, 1024, 0x8000ff00);
        context->UpdateSubresource(wheelTexture.image.Get(), 0, nullptr, wheelPixels.data(), 4096 * 4, 0);
        context->Flush();
        wheelTexture.key->ReleaseSync(1);
        captured.overlays[0].pixelWidth = 4096;
        captured.overlays[0].wheelGeneration = 30;
        captured.overlays[0].wheelFrameId = 40;
        captured.overlayConsumerPid = GetCurrentProcessId();
        captured.overlayProducerPid = 0xfffffffe;
        ComPtr<ID3D11Texture2D> wheelDepth;
        D3D11_TEXTURE2D_DESC wheelDepthDesc{};
        wheelDepthDesc.Width = wheelDepthDesc.Height = wheelDepthDesc.ArraySize =
            wheelDepthDesc.MipLevels = wheelDepthDesc.SampleDesc.Count = 1;
        wheelDepthDesc.Format = DXGI_FORMAT_R32_FLOAT;
        wheelDepthDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        float foreground = 0;
        D3D11_SUBRESOURCE_DATA wheelDepthData{&foreground, sizeof(float), 0};
        check(SUCCEEDED(device->CreateTexture2D(&wheelDepthDesc, &wheelDepthData, &wheelDepth)) &&
                  SUCCEEDED(device->CreateShaderResourceView(wheelDepth.Get(), nullptr, &depthView)),
              "foreground depth for wheel already masked in XR");
        captured.depth.texture = captured.depth.generation = 1;
        captured.depth.width = captured.depth.height = 1;
        captured.depth.fov[0] = captured.depth.fov[3] = -1;
        captured.depth.fov[1] = captured.depth.fov[2] = 1;
        captured.depth.maxDepth = 1;
        captured.depth.invNear = 2;
        auto publishWheel = [&](unsigned eye) {
            edit([&](auto &state) {
                state.producerPid = captured.overlayProducerPid;
                state.producerBeat = state.consumerBeat = GetTickCount64();
                state.consumerPid = GetCurrentProcessId();
                auto &slot = state.slots[0];
                slot.opacity = .25f; // Already applied to rendered mesh pixels.
                slot.cockpitOcclusion = 1;
                slot.wheelStreamCurrent = 1; // Matching prior frame remains in buffer 0.
                auto &w = slot.wheelStreamFrames[0];
                w.pixels = {30, reinterpret_cast<uint64_t>(wheelTexture.handle), 40,
                            4096, 16, DXGI_FORMAT_R8G8B8A8_UNORM};
                w.eye = eye;
                w.tick = GetTickCount64();
                w.pose.valid = 1;
                w.pose.pixelWidth = 4096;
                w.pose.pixelHeight = 16;
                w.pose.sourceRevision = slot.sourceRevision;
                slot.frames[0].generation = w.pose.sourceGeneration = 50;
                w.pose.configRevision = slot.revision;
                w.pose.recenter = slot.recenter;
                slot.wheelStreamFrames[1] = w;
                slot.wheelStreamFrames[1].pixels.frameId = 41;
            });
        };
        for (unsigned eye : {0u, 1u}) {
            captured.captureEye = eye;
            captured.fps = eye ? 999 : 0;
            publishWheel(eye);
            auto wheelColor = pixel(render(true));
            check((wheelColor & 255) >= 127 && (wheelColor & 255) <= 128 &&
                      ((wheelColor >> 16) & 255) >= 127 && ((wheelColor >> 16) & 255) <= 128,
                  "both eyes import XR wheel pixels and premultiply alpha once without second opacity");
            check(((pixel(render(), 65, 50) >> 8) & 255) >= 127,
                  "4096 wheel texture retains pixels beyond the desktop stream size limit");
            edit([](auto &state) { state.slots[0].frames[0] = {50}; });
            check((pixel(render()) & 255) >= 127,
                  "completed wheel remains visible while its dashboard resource receives a new paint");
            edit([](auto &state) { state.slots[0].frames[0] = {51}; });
            check(pixel(render()) == 0xff000000,
                  "replaced dashboard resource cannot retain old wheel pixels");
            publishWheel(eye);
            check((pixel(render()) & 255) >= 127, "matching source identity restores wheel pixels");
            renderer.suspend();
            edit([](auto &state) {
                check(!state.streamConsumerPid && !state.streamConsumerBeat,
                      "suspend withdraws stream demand during pause and fallback");
                state.slots[0].wheelStreamFrames = {};
            });
            check(pixel(render()) == 0xff000000,
                  "suspend discards cached wheel pixels even when capture still references them");
            publishWheel(eye);
            check((pixel(render()) & 255) >= 127,
                  "resume reacquires wheel textures without rebuilding the output renderer");
            edit([](auto &state) { state.slots[0].wheelStreamFrames[0] = {}; });
            check((pixel(render()) & 255) >= 127,
                  "capture A survives publication B and reclamation of acknowledged ring A");
            // Change the requested eye too: a cached exact frame from the old
            // eye must not survive the selected camera change.
            captured.captureEye = 1 - eye;
            edit([&](auto &state) {
                check(state.streamEye == eye && state.streamFps == (eye ? 120u : 1u),
                      "Output advertises selected capture eye and bounded output rate");
            });
            check(pixel(render()) == 0xff000000, "opposite wheel eye cannot use cached pixels");
            captured.captureEye = eye;
        }
        publishWheel(1);
        edit([](auto &state) { state.slots[0].wheelStreamFrames[0].tick -= 251; });
        check(pixel(render()) == 0xff000000, "stale wheel frames never use dashboard fallback");
        publishWheel(1);
        edit([](auto &state) { ++state.slots[0].revision; });
        check(pixel(render()) == 0xff000000, "changed wheel placement rejects old aperture");
        publishWheel(1);
        edit([](auto &state) { ++state.slots[0].recenter; });
        check(pixel(render()) == 0xff000000, "recenter rejects old wheel aperture");
        publishWheel(1);
        ++captured.overlays[0].wheelFrameId;
        // Current buffer has frame 41: first prove the exact captured identity is usable.
        check((pixel(render()) & 255) >= 127, "matching current wheel frame is usable");
        ++captured.overlays[0].wheelFrameId;
        check(pixel(render()) == 0xff000000, "unpublished captured wheel identity cannot draw");
        captured.overlays[0].wheelFrameId = 40;
        publishWheel(1);
        edit([](auto &state) { state.slots[0].showInStream = 0; });
        check(pixel(render()) == 0xff000000, "disabled wheel clears immediately");
        edit([](auto &state) { state.slots[0].showInStream = 1; state.consumerBeat = 0; });
        check(pixel(render()) == 0xff000000, "expired XR producer clears wheel imports");
        captured.overlays[0] = panel();
        captured.overlayConsumerPid = 0;
        captured.overlayProducerPid = GetCurrentProcessId();
        captured.captureEye = 0;
        captured.fps = 60;
        captured.depth = {};
        depthView.Reset();
        edit([](auto &state) {
            state.producerPid = GetCurrentProcessId();
            state.consumerPid = 0;
            state.slots[0].wheelStreamFrames = {};
            state.slots[0].opacity = 1;
            state.slots[0].cockpitOcclusion = 0;
        });
        edit([](auto &d) { d.slots[0].wheelModel = {}; });
        {
            D3D11_TEXTURE2D_DESC depthDesc{};
            depthDesc.Width = 4;
            depthDesc.Height = depthDesc.ArraySize = depthDesc.MipLevels = 1;
            depthDesc.SampleDesc.Count = 1;
            depthDesc.Format = DXGI_FORMAT_R32_FLOAT;
            depthDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            ComPtr<ID3D11Texture2D> depth;
            check(SUCCEEDED(device->CreateTexture2D(&depthDesc, nullptr, &depth)) &&
                      SUCCEEDED(device->CreateShaderResourceView(depth.Get(), nullptr, &depthView)),
                  "captured eye depth allocation");
            auto setDepth = [&](const std::array<float, 4> &values) {
                context->UpdateSubresource(depth.Get(), 0, nullptr, values.data(),
                                           UINT(sizeof(values)), 0);
            };
            auto &eye = captured.depth;
            eye.texture = eye.generation = 1;
            eye.width = 4;
            eye.height = 1;
            eye.fov[0] = eye.fov[3] = -1;
            eye.fov[1] = eye.fov[2] = 1;
            eye.minDepth = .2f;
            eye.maxDepth = .8f;
            eye.invNear = 2;
            eye.invFar = 0;
            setDepth({.2f, .2f, .8f, .8f});
            edit([](auto &d) { d.slots[0].cockpitOcclusion = 1; });
            auto masked = render();
            check(pixel(masked, 40, 50) == 0xff000000 && pixel(masked, 60, 50) == 0xff0000ff,
                  "cockpit foreground hides the dashboard while distant geometry leaves it visible");
            edit([](auto &d) { d.slots[1].showInStream = 1; });
            check(pixel(render(), 40, 50) == 0xff00ff00,
                  "another dashboard can draw in front of the same cockpit depth");
            edit([](auto &d) { d.slots[1].showInStream = 0; });
            std::swap(eye.invNear, eye.invFar);
            masked = render();
            check(pixel(masked, 40, 50) == 0xff0000ff && pixel(masked, 60, 50) == 0xff000000,
                  "reverse Z uses the reciprocal distances at the configured depth endpoints");
            std::swap(eye.invNear, eye.invFar);
            setDepth({.497f, .497f, .4997f, .4997f});
            masked = render();
            check(pixel(masked, 40, 50) == 0xff000000 && pixel(masked, 60, 50) == 0xff0000ff,
                  "coplanar surfaces use the headset's two millimeter depth bias");
            setDepth({.445f, .445f, .445f, .445f});
            for (unsigned i = 0; i < 4; ++i)
                captured.overlays[0].corners[i][2] = (i & 1) ? -1.5f : -.5f;
            masked = render();
            check(pixel(masked, 40, 50) == 0xff0000ff && pixel(masked, 44, 50) == 0xff000000,
                  "slanted panel depth interpolates perspective-correctly across the canvas");
            captured.overlays[0] = panel();
            setDepth({.2f, .2f, .8f, .8f});
            eye.fov[0] = -.2f;
            eye.fov[1] = .6f;
            warp.uv_left = .1;
            warp.uv_right = .9;
            warp.correction = vrst::axis_angle({0, 0, 1}, vrst::pi / 2);
            masked = render();
            check(pixel(masked, 53, 60) == 0xff000000 && pixel(masked, 53, 65) == 0xff0000ff &&
                      pixel(masked, 53, 32) == 0xff0000ff,
                  "cropping and stabilization sample the asymmetric depth FOV in raw eye space");
            warp = {};
            eye.fov[0] = -1;
            eye.fov[1] = 1;
            setDepth({0, 0, std::numeric_limits<float>::quiet_NaN(), 1});
            masked = render();
            check(pixel(masked, 40, 50) == 0xff0000ff && pixel(masked, 60, 50) == 0xff0000ff,
                  "out-of-range and nonfinite depth samples leave the dashboard visible");
            setDepth({.2f, .2f, .2f, .2f});
            eye.maxDepth = eye.minDepth;
            check(pixel(render(), 40, 50) == 0xff0000ff, "unusable depth range draws plain");
            eye.maxDepth = .8f;
            depthView.Reset();
            check(pixel(render(), 40, 50) == 0xff0000ff, "missing depth draws the plain dashboard");
            eye = {};
            edit([](auto &d) { d.slots[0].cockpitOcclusion = 0; });
        }
        check(channel.lock(), "hold stream metadata during presentation");
        auto contendedPixel = [&] {
            return std::async(std::launch::async, [&] { return pixel(render()); }).get();
        };
        auto retained = contendedPixel();
        channel.data()->invalidatePresentation();
        auto invalidated = contendedPixel();
        channel.unlock();
        check(retained == 0xff0000ff, "metadata contention preserves the permitted dashboard");
        check(invalidated == 0xff000000, "invalidated presentation cannot survive contention");
        check(pixel(pixels, 29, 50) == 0xff000000 && pixel(pixels, 30, 40) == 0xff0000ff &&
                  pixel(pixels, 69, 59) == 0xff0000ff && pixel(pixels, 70, 50) == 0xff000000 &&
                  pixel(pixels, 50, 60) == 0xff000000,
              "captured VR geometry retains physical aspect and exact projected edges");
        auto original = panel();
        captured.overlays[0].corners[0][2] = captured.overlays[0].corners[2][2] = -.5f;
        captured.overlays[0].corners[1][2] = captured.overlays[0].corners[3][2] = -1.5f;
        pixels = render();
        check(pixel(pixels, 11, 32) == 0xff0000ff && pixel(pixels, 62, 45) == 0xff0000ff &&
                  pixel(pixels, 62, 35) == 0xff000000 && pixel(pixels, 64, 50) == 0xff000000,
              "slanted VR panel uses depth-dependent perspective silhouette");
        publish(0, 1, 2, 0, true);
        auto perspectivePixel = pixel(render());
        check((perspectivePixel & 255) >= 128 && (perspectivePixel & 255) <= 135,
              "slanted panel texture coordinates interpolate in perspective, not screen space");
        publish(0, 0, 3, 0xff0000ff);
        captured.overlays[0] = original;
        for (auto &c : captured.overlays[0].corners) {
            auto v = vrst::rotate(vrst::axis_angle({0, 0, 1}, vrst::pi / 2), {c[0], c[1], c[2]});
            c[0] = float(v.x);
            c[1] = float(v.y);
            c[2] = float(v.z);
        }
        pixels = render();
        check(pixel(pixels, 50, 31) == 0xff0000ff && pixel(pixels, 31, 50) == 0xff000000,
              "VR panel roll is preserved");
        captured.overlays[0] = original;
        for (auto &c : captured.overlays[0].corners)
            c[0] += .4f;
        warp.correction = vrst::axis_angle({0, 0, 1}, vrst::pi / 2);
        pixels = render();
        check(pixel(pixels, 50, 85) == 0xff0000ff && pixel(pixels, 50, 15) == 0xff000000 &&
                  pixel(pixels, 85, 50) == 0xff000000,
              "quad follows inverse of the game shader's stabilization correction");
        warp = {};
        captured.overlays[0] = original;
        captured.fov[0] = -2;
        captured.fov[1] = 1;
        captured.fov[2] = 1.5f;
        captured.fov[3] = -.5f;
        warp.input = {-1.4, .7, 1.3, -.1};
        warp.output = warp.input;
        warp.uv_left = .2;
        warp.uv_right = .9;
        warp.uv_top = .1;
        warp.uv_bottom = .8;
        for (unsigned i = 0; i < 4; ++i) {
            auto &c = captured.overlays[0].corners[i];
            c[0] = (i & 1) ? .21f : -.21f;
            c[1] = .3f + ((i & 2) ? -.14f : .14f);
        }
        pixels = render();
        check(pixel(pixels, 67, 71) == 0xff0000ff && pixel(pixels, 55, 71) == 0xff000000 &&
                  pixel(pixels, 78, 71) == 0xff000000 && pixel(pixels, 67, 59) == 0xff000000,
              "expanded asymmetric eye FOV and nonuniform crop match final game framing");
        captured.fov[0] = captured.fov[3] = -1;
        captured.fov[1] = captured.fov[2] = 1;
        warp = {};
        captured.overlays[0] = original;
        for (auto &c : captured.overlays[0].corners)
            c[2] = 1;
        check(pixel(render()) == 0xff000000, "panel entirely behind eye is clipped");
        captured.overlays[0] = original;
        for (auto &c : captured.overlays[0].corners)
            c[0] = -c[0];
        check(pixel(render()) == 0xff000000, "back face is hidden like the VR quad");
        captured.overlays[0] = original;
        for (unsigned i : {0u, 2u}) {
            captured.overlays[0].corners[i][0] = -.2f;
            captured.overlays[0].corners[i][2] = .1f;
        }
        pixels = render();
        check(pixel(pixels, 10, 50) == 0xff0000ff && pixel(pixels, 90, 50) == 0xff000000,
              "quad crossing near plane clips with homogeneous coordinates");
        captured.overlays[0] = original;
        captured.overlays[0].pixelWidth = 64;
        check(pixel(render()) == 0xff000000,
              "geometry with a mismatched source aspect is rejected");
        captured.overlays[0] = original;
        D3D11_VIEWPORT previousViewport{7, 8, 17, 19, .2f, .8f};
        context->RSSetViewports(1, &previousViewport);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP);
        context->OMSetRenderTargets(1, rtv.GetAddressOf(), nullptr);
        check(pixel(render()) == 0xff0000ff, "overlay draw ignores caller viewport and topology");
        UINT viewportCount = 1;
        D3D11_VIEWPORT restored{};
        context->RSGetViewports(&viewportCount, &restored);
        D3D11_PRIMITIVE_TOPOLOGY topology{};
        context->IAGetPrimitiveTopology(&topology);
        ComPtr<ID3D11RenderTargetView> restoredTarget;
        context->OMGetRenderTargets(1, &restoredTarget, nullptr);
        check(viewportCount == 1 && memcmp(&restored, &previousViewport, sizeof(restored)) == 0 &&
                  topology == D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP &&
                  restoredTarget.Get() == rtv.Get(),
              "caller pipeline state restored for the display pass");
        context->OMSetRenderTargets(0, nullptr, nullptr);
        edit([](auto &d) {
            d.streamConsumerPid = GetCurrentProcessId() + 1;
            d.streamConsumerBeat = GetTickCount64();
        });
        check(pixel(render()) == 0xff000000, "another live output consumer owns stream ring");
        edit([](auto &d) { d.streamConsumerPid = 0; });
        check(pixel(render()) == 0xff0000ff, "consumer ownership recovery reads static pixels");
        std::promise<void> locked, release;
        auto unlock = release.get_future();
        std::thread blocker([&] {
            check(channel.lock(1000), "fixture holds metadata lock");
            locked.set_value();
            unlock.wait();
            channel.unlock();
        });
        locked.get_future().wait();
        auto start = std::chrono::steady_clock::now();
        auto busyPixels = render();
        auto elapsed = std::chrono::steady_clock::now() - start;
        Sleep(225);
        auto expiredPixels = render();
        release.set_value();
        blocker.join();
        check(pixel(busyPixels) == 0xff0000ff && elapsed < std::chrono::milliseconds(200),
              "metadata contention retains the current panel without waiting on producer");
        check(pixel(expiredPixels) == 0xff000000, "a sustained stall expires the retained panel");
        check(pixel(render()) == 0xff0000ff, "panel resumes after metadata contention");
        edit([](auto &d) { d.slots[0].opacity = .5f; });
        auto color = pixel(render(true));
        check((color & 255) >= 127 && (color & 255) <= 128 && ((color >> 16) & 255) >= 127 &&
                  ((color >> 16) & 255) <= 128 && (color >> 24) == 255,
              "opacity blends premultiplied encoded color over game canvas");
        publish(0, 1, 4, 0x80000080);
        color = pixel(render(true));
        check((color & 255) >= 63 && (color & 255) <= 65 && ((color >> 16) & 255) >= 190 &&
                  ((color >> 16) & 255) <= 192 && (color >> 24) == 255,
              "source alpha is not multiplied twice");
        edit([](auto &d) {
            d.slots[0].opacity = 1;
            d.slots[1].showInStream = 1;
            d.slots[1].opacity = .5f;
        });
        color = pixel(render());
        check(((color >> 8) & 255) >= 127 && (color & 255) >= 63 && (color & 255) <= 65,
              "later BGRA slot stacks above earlier transparent slot");
        edit([](auto &d) { d.slots[1].showInStream = 0; });
        for (auto &corner : captured.overlays[0].corners)
            corner[0] -= 1;
        pixels = render();
        check((pixel(pixels, 0, 50) & 255) == 128 && (pixel(pixels, 19, 50) & 255) == 128 &&
                  pixel(pixels, 20, 50) == 0xff000000,
              "partly outside canvas clips without changing aspect");
        captured.overlays[0] = panel();
        publish(0, 0, 5, 0xff00ff00);
        D3D11_QUERY_DESC predicateDesc{D3D11_QUERY_OCCLUSION_PREDICATE, 0};
        ComPtr<ID3D11Predicate> predicate;
        check(SUCCEEDED(device->CreatePredicate(&predicateDesc, &predicate)),
              "predicate allocation");
        context->Begin(predicate.Get());
        context->End(predicate.Get());
        context->Flush();
        BOOL predicateResult = TRUE;
        auto predicateDeadline = GetTickCount64() + 2000;
        HRESULT predicateStatus = S_FALSE;
        while ((predicateStatus = context->GetData(predicate.Get(), &predicateResult,
                                                   sizeof(predicateResult), 0)) == S_FALSE &&
               GetTickCount64() < predicateDeadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        check(predicateStatus == S_OK && !predicateResult,
              "empty occlusion predicate suppresses commands");
        context->SetPredication(predicate.Get(), FALSE);
        renderer.draw(rtv.Get(), 100, 100, captured, warp);
        ComPtr<ID3D11Predicate> restoredPredicate;
        BOOL restoredValue = TRUE;
        context->GetPredication(&restoredPredicate, &restoredValue);
        check(restoredPredicate.Get() == predicate.Get() && !restoredValue,
              "caller predicate restored");
        context->SetPredication(nullptr, FALSE);
        check(pixel(render()) == 0xff00ff00,
              "new ring copy is not suppressed by caller predication");
        check(pixel(render()) == 0xff00ff00,
              "static local frame persists without reacquiring producer key");
        renderer.reset();
        edit([](auto &d) {
            check(d.streamConsumerPid == 0 && d.streamConsumerBeat == 0,
                  "reset relinquishes consumer heartbeat");
        });
        check(renderer.initialize(device.Get(), context.Get(), "test"),
              "same process renderer restart");
        check(pixel(render()) == 0xff00ff00,
              "restart reads already-consumed current static frame on key zero");
        edit([](auto &d) {
            ++d.slots[0].sourceRevision;
            d.slots[0].streamFrames = {};
        });
        check(pixel(render()) == 0xff000000, "cleared source never shows cached pixels");
        publish(0, 1, 6, 0xff0000ff);
        check(pixel(render()) == 0xff000000,
              "old captured source epoch cannot show replacement content");
        captured.overlays[0].sourceRevision = 2;
        check(pixel(render()) == 0xff0000ff, "replacement source recovers after clear");
        edit([](auto &d) { d.producerPid = 0; });
        check(pixel(render()) == 0xff000000, "producer disappearance clears cached content");
        edit([](auto &d) {
            d.producerPid = GetCurrentProcessId();
            ++d.session;
        });
        check(pixel(render()) == 0xff000000,
              "old captured receiver session cannot use a new session's texture");
        ++captured.overlaySession;
        check(pixel(render()) == 0xff0000ff,
              "producer/session restart can reuse static source safely");
        edit([](auto &d) { d.slots[0].showInStream = 0; });
        check(pixel(render()) == 0xff000000, "turning stream selection off clears immediately");
        edit([](auto &d) { d.slots[0].showInStream = 1; });
        captured.overlays[0].corners[0][0] = std::numeric_limits<float>::quiet_NaN();
        check(pixel(render()) == 0xff000000, "invalid metadata cannot enter GPU placement");
        edit([](auto &d) { d.producerBeat = 0; });
        check(pixel(render()) == 0xff000000,
              "expired producer cannot retain apparently live content");
        renderer.reset();
        edit([](auto &d) {
            check(!d.streamConsumerPid && !d.streamConsumerBeat,
                  "shutdown removes consumer ownership");
            d = og::OverlayShared{};
        });
        std::cout
            << "Stream selection, placement, clipping, alpha, update, restart and cleanup passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
