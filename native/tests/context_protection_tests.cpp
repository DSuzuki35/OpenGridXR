#include "../src/layer.cpp"
#include <algorithm>
#include <chrono>
#include <d3dcompiler.h>
#include <iostream>
#include <stdexcept>

namespace {
void require(bool ok, const char *message) {
    if (!ok) throw std::runtime_error(message);
}
XrFovf runtimeFov[2]{{-.91234567f, .81234567f, .87654321f, -.94321678f},
                     {-.81234567f, .91234567f, .87654321f, -.94321678f}};
XrResult XRAPI_CALL fakeCreate(XrInstance, const XrSessionCreateInfo *, XrSession *out) {
    static uintptr_t next = 100;
    *out = reinterpret_cast<XrSession>(++next);
    return XR_SUCCESS;
}
XrResult XRAPI_CALL fakeProperties(XrInstance, XrSystemId, XrViewConfigurationType type,
                                   XrViewConfigurationProperties *value) {
    value->viewConfigurationType = type;
    value->fovMutable = XR_TRUE;
    return XR_SUCCESS;
}
XrResult XRAPI_CALL fakeLocate(XrSession, const XrViewLocateInfo *, XrViewState *, uint32_t,
                               uint32_t *count, XrView *views) {
    *count = 2;
    for (unsigned eye = 0; eye < 2; ++eye) views[eye].fov = runtimeFov[eye];
    return XR_SUCCESS;
}
struct Device {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11Multithread> protection;
    explicit Device(D3D_DRIVER_TYPE type) {
        require(SUCCEEDED(D3D11CreateDevice(nullptr, type, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION,
                                            &device, nullptr, &context)) &&
                    SUCCEEDED(context.As(&protection)), "D3D11 device");
    }
};
XrSession openSession(Device &d, const std::string &game, og::Edges crop, bool protectedBefore) {
    static uintptr_t next = 1;
    const auto handle = reinterpret_cast<XrInstance>(++next);
    auto instance = std::make_unique<Instance>();
    instance->handle = handle;
    instance->game = game;
    instance->config.enabled = true;
    instance->config.crop = crop;
    instance->CreateSession = fakeCreate;
    instance->GetViewConfigurationProperties = fakeProperties;
    instance->LocateViews = fakeLocate;
    instances[handle] = std::move(instance);
    d.protection->SetMultithreadProtected(protectedBefore);
    XrGraphicsBindingD3D11KHR binding{XR_TYPE_GRAPHICS_BINDING_D3D11_KHR};
    binding.device = d.device.Get();
    XrSessionCreateInfo info{XR_TYPE_SESSION_CREATE_INFO};
    info.next = &binding;
    info.systemId = 1;
    XrSession session{};
    require(create_session(handle, &info, &session) == XR_SUCCESS, "session");
    return session;
}
void checks() {
    Device d(D3D_DRIVER_TYPE_WARP);
    auto session = openSession(d, "iracing", {}, false);
    require(!d.protection->GetMultithreadProtected(), "the game's context stays unprotected");
    openSession(d, "iracing", {}, true);
    require(d.protection->GetMultithreadProtected(), "protection the game chose is kept");
    openSession(d, "lmu", {}, false);
    require(d.protection->GetMultithreadProtected(), "LMU keeps context protection");
    XrViewLocateInfo info{XR_TYPE_VIEW_LOCATE_INFO};
    info.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    XrViewState state{XR_TYPE_VIEW_STATE};
    XrView views[2]{{XR_TYPE_VIEW}, {XR_TYPE_VIEW}};
    uint32_t count{};
    require(locate_views(session, &info, &state, 2, &count, views) == XR_SUCCESS, "locate");
    for (unsigned eye = 0; eye < 2; ++eye)
        require(!std::memcmp(&views[eye].fov, &runtimeFov[eye], sizeof(XrFovf)),
                "without a crop the runtime's view angles are returned bit for bit");
    og::Edges crop{};
    crop.left = 10;
    session = openSession(d, "iracing", crop, false);
    require(locate_views(session, &info, &state, 2, &count, views) == XR_SUCCESS, "cropped locate");
    require(views[0].fov.angleLeft > runtimeFov[0].angleLeft + .01f, "a crop still narrows the view");
}

// Submits a game-like frame and returns the CPU time on the calling thread.
struct Scene {
    Device &d;
    ComPtr<ID3D11Texture2D> target;
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11Buffer> constants;
    ComPtr<ID3D11ShaderResourceView> srv;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11Query> done;
    ComPtr<ID3D11DeviceContext1> context1;
    ComPtr<ID3DDeviceContextState> overlayState;
    static constexpr unsigned callsPerDraw = 8;
    explicit Scene(Device &value) : d(value) {
        D3D11_TEXTURE2D_DESC td{};
        td.Width = td.Height = 64;
        td.MipLevels = td.ArraySize = td.SampleDesc.Count = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.BindFlags = D3D11_BIND_RENDER_TARGET;
        ComPtr<ID3D11Texture2D> texture;
        auto sd = td;
        sd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        const char source[] =
            "cbuffer C:register(b0){float4 o;};Texture2D t:register(t0);SamplerState s:register(s0);"
            "float4 v(uint i:SV_VertexID):SV_Position{return float4(o.x+(i==1)*.02,o.y+(i==2)*.02,0,1);}"
            "float4 p(float4 q:SV_Position):SV_Target{return t.Sample(s,q.xy/64)+o;}";
        ComPtr<ID3DBlob> v, p;
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = 16;
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        D3D11_SAMPLER_DESC samplerDesc{};
        samplerDesc.AddressU = samplerDesc.AddressV = samplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        D3D11_QUERY_DESC query{D3D11_QUERY_EVENT, 0};
        ComPtr<ID3D11Device1> device1;
        const auto level = d.device->GetFeatureLevel();
        require(SUCCEEDED(d.device->CreateTexture2D(&td, nullptr, &target)) &&
                    SUCCEEDED(d.device->CreateRenderTargetView(target.Get(), nullptr, &rtv)) &&
                    SUCCEEDED(d.device->CreateTexture2D(&sd, nullptr, &texture)) &&
                    SUCCEEDED(d.device->CreateShaderResourceView(texture.Get(), nullptr, &srv)) &&
                    SUCCEEDED(D3DCompile(source, sizeof source - 1, nullptr, nullptr, nullptr, "v", "vs_5_0", 0, 0, &v, nullptr)) &&
                    SUCCEEDED(D3DCompile(source, sizeof source - 1, nullptr, nullptr, nullptr, "p", "ps_5_0", 0, 0, &p, nullptr)) &&
                    SUCCEEDED(d.device->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &vs)) &&
                    SUCCEEDED(d.device->CreatePixelShader(p->GetBufferPointer(), p->GetBufferSize(), nullptr, &ps)) &&
                    SUCCEEDED(d.device->CreateBuffer(&bd, nullptr, &constants)) &&
                    SUCCEEDED(d.device->CreateSamplerState(&samplerDesc, &sampler)) &&
                    SUCCEEDED(d.device->CreateQuery(&query, &done)) && SUCCEEDED(d.device.As(&device1)) &&
                    SUCCEEDED(d.context.As(&context1)) &&
                    SUCCEEDED(device1->CreateDeviceContextState(0, &level, 1, D3D11_SDK_VERSION,
                                                                __uuidof(ID3D11Device), nullptr, &overlayState)),
                "benchmark scene");
    }
    void draw(unsigned n) {
        auto *c = d.context.Get();
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (SUCCEEDED(c->Map(constants.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            const float value[4]{float(n % 90) / 50 - .9f, float(n % 70) / 50 - .7f, 0, 1};
            std::memcpy(mapped.pData, value, sizeof value);
            c->Unmap(constants.Get(), 0);
        }
        c->VSSetConstantBuffers(0, 1, constants.GetAddressOf());
        c->PSSetConstantBuffers(0, 1, constants.GetAddressOf());
        c->PSSetShaderResources(0, 1, srv.GetAddressOf());
        c->PSSetSamplers(0, 1, sampler.GetAddressOf());
        c->PSSetShader(ps.Get(), nullptr, 0);
        c->Draw(3, 0);
    }
    void bind() {
        const D3D11_VIEWPORT viewport{0, 0, 64, 64, 0, 1};
        d.context->OMSetRenderTargets(1, rtv.GetAddressOf(), nullptr);
        d.context->RSSetViewports(1, &viewport);
        d.context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        d.context->VSSetShader(vs.Get(), nullptr, 0);
    }
    double frame(unsigned draws, unsigned overlays) {
        const auto start = std::chrono::steady_clock::now();
        bind();
        for (unsigned n = 0; n < draws; ++n) draw(n);
        for (unsigned n = 0; n < overlays; ++n) { // The same state swap an overlay repaint uses.
            ComPtr<ID3DDeviceContextState> game;
            context1->SwapDeviceContextState(overlayState.Get(), &game);
            bind();
            for (unsigned part = 0; part < 20; ++part) draw(part);
            context1->SwapDeviceContextState(game.Get(), nullptr);
        }
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        d.context->End(done.Get());
        d.context->Flush();
        while (d.context->GetData(done.Get(), nullptr, 0, 0) == S_FALSE) SwitchToThread();
        return ms;
    }
};
double median(std::vector<double> v) {
    std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
    return v[v.size() / 2];
}
void benchmark(bool warp) {
    Device d(warp ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE);
    Scene scene(d);
    std::cout << "CPU time to submit a frame, protection off / on (median)\n";
    for (unsigned overlays : {0u, 3u})
        for (unsigned draws : {1000u, 3000u, 6000u}) {
            std::vector<double> off, on;
            for (unsigned block = 0; block < 12; ++block) { // Alternate so clocks and heat affect both.
                d.protection->SetMultithreadProtected(block & 1);
                for (unsigned n = 0; n < 16; ++n) {
                    const double ms = scene.frame(draws, overlays);
                    if (n >= 4) (block & 1 ? on : off).push_back(ms);
                }
            }
            const double a = median(off), b = median(on);
            const unsigned calls = (draws + overlays * 20) * Scene::callsPerDraw;
            std::cout << "overlays=" << overlays << " calls=" << calls << " off=" << a << "ms on=" << b
                      << "ms extra=" << b - a << "ms (" << (b - a) * 1e6 / calls << " ns per call)\n";
        }
    constexpr unsigned repeats = 1000000;
    float sum{};
    const auto start = std::chrono::steady_clock::now();
    for (unsigned n = 0; n < repeats; ++n)
        for (auto fov : runtimeFov) {
            fov.angleLeft += float(n % 7) * 1e-4f;
            sum += angles(projection(fov)).angleLeft;
        }
    std::cout << "view angle round trip: "
              << std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count() / repeats
              << " ns per frame (" << sum << ")\n";
}
} // namespace

int main(int argc, char **argv) {
    try {
        const std::string mode = argc > 1 ? argv[1] : "";
        if (mode == "--benchmark" || mode == "--benchmark-warp") benchmark(mode == "--benchmark-warp");
        else checks();
        sessions.clear();
        instances.clear();
        std::cout << "context protection passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
