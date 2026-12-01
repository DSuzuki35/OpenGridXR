// Included in namespace ovrlay. Font rasterization and texture creation run on
// one background worker; a frame only selects a completed immutable atlas.
struct WheelLabelImage {Com<ID3D11Texture2D> texture;Com<ID3D11ShaderResourceView> view;};
struct WheelLabelAsset {
    og::WheelUltraLinkFrame source;
    std::shared_ptr<WheelLabelImage> names,caps;
};
struct WheelLabels {
    struct Slot {og::WheelUltraLinkFrame source;std::shared_ptr<WheelLabelAsset> asset;bool live{},failed{};};
    std::array<Slot,15> slots;
    std::future<std::shared_ptr<WheelLabelAsset>> pending;
    std::mutex workerMutex;
    std::condition_variable workerWake;
    std::thread worker;
    std::function<void()> job;
    bool stopping{};
    og::WheelUltraLinkFrame loading;
    unsigned active{};
    ~WheelLabels() {
        {std::lock_guard<std::mutex> lock(workerMutex);stopping=true;}
        workerWake.notify_one();if(worker.joinable())worker.join();
    }
    template<class Task> std::future<std::shared_ptr<WheelLabelAsset>> submit(Task task) {
        auto promise=std::make_shared<std::promise<std::shared_ptr<WheelLabelAsset>>>();auto future=promise->get_future();
        if(!worker.joinable())worker=std::thread([this] {
            for(;;) {
                std::function<void()> next;
                {std::unique_lock<std::mutex> lock(workerMutex);workerWake.wait(lock,[&]{return stopping || bool(job);});
                    if(!job && stopping)return;next=std::move(job);job={};}
                next();
            }
        });
        {std::lock_guard<std::mutex> lock(workerMutex);job=[promise,task] {
            try{promise->set_value(task());}catch(...){promise->set_exception(std::current_exception());}
        };}
        workerWake.notify_one();return future;
    }
    static bool equal(const og::WheelUltraLinkFrame& a,const og::WheelUltraLinkFrame& b) {
        for(unsigned ring=0;ring<3;ring++) {
            const auto& x=a.encoders[ring];const auto& y=b.encoders[ring];
            if(x.enabled!=y.enabled || x.mode!=y.mode || x.count!=y.count || x.names!=y.names || x.value!=y.value)return false;
        }
        return true;
    }
    static bool sameNames(const og::WheelUltraLinkFrame& a,const og::WheelUltraLinkFrame& b) {
        for(unsigned ring=0;ring<3;ring++)if(a.encoders[ring].names!=b.encoders[ring].names ||
            a.encoders[ring].count!=b.encoders[ring].count)return false;
        return true;
    }
    bool idle() const {return !pending.valid() || pending.wait_for(std::chrono::seconds(0))==std::future_status::ready;}
    template<size_t N> static std::wstring wide(const std::array<char,N>& utf8) {
        const auto size=strnlen_s(utf8.data(),N);if(!size || size==N)return {};
        int count=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,utf8.data(),int(size),nullptr,0);
        std::wstring text(size_t(count),0);
        if(count)MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,utf8.data(),int(size),text.data(),count);
        return text;
    }
    static void text(HDC dc,const std::wstring& value,RECT box,int maximum) {
        if(value.empty())return;
        HFONT font{};HGDIOBJ original{};
        for(int size=maximum;size>=24;size-=2) {
            font=CreateFontW(-size,0,0,0,FW_SEMIBOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
                OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,L"Segoe UI");
            if(!font)return;
            original=SelectObject(dc,font);
            SIZE extent{};GetTextExtentPoint32W(dc,value.data(),int(value.size()),&extent);
            if(extent.cx<=box.right-box.left || size==24)break;
            SelectObject(dc,original);DeleteObject(font);font=nullptr;
        }
        DrawTextW(dc,value.data(),int(value.size()),&box,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
        SelectObject(dc,original);DeleteObject(font);
    }
    static std::shared_ptr<WheelLabelImage> raster(ID3D11Device* device,const og::WheelUltraLinkFrame& frame,bool caps) {
        constexpr unsigned width=768;const unsigned height=caps?128:768;
        HDC dc=CreateCompatibleDC(nullptr);if(!dc)return {};
        BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=width;
        info.bmiHeader.biHeight=-LONG(height);info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
        void* bits{};HBITMAP bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);
        if(!bitmap){DeleteDC(dc);return {};}
        auto prior=SelectObject(dc,bitmap);std::memset(bits,caps?0:255,size_t(width)*height*4);
        SetBkMode(dc,TRANSPARENT);SetTextColor(dc,caps?RGB(235,240,246):RGB(0,0,0));
        for(unsigned ring=0;ring<3;ring++) {
            const auto& encoder=frame.encoders[ring];
            if(caps) {
                const auto value=wide(encoder.value);
                // Only the game value is printed on the knob itself. Its
                // selected mode name already appears in the ring windows.
                text(dc,value,{LONG(ring*256+8),8,LONG(ring*256+248),120},74);
            } else for(unsigned mode=0;mode<8;mode++) {
                auto label=wide(encoder.names[mode]);
                if(mode>=encoder.count)label.clear();
                else if(label.empty())label=L"M"+std::to_wstring(mode+1);
                text(dc,label,{LONG(ring*256+10),LONG(mode*96+3),LONG(ring*256+246),LONG(mode*96+93)},52);
            }
        }
        GdiFlush();
        const auto* pixel=static_cast<const uint8_t*>(bits);
        std::vector<uint8_t> coverage(size_t(width)*height);
        for(size_t i=0;i<coverage.size();i++)coverage[i]=pixel[4*i];
        const auto mips=wheelLabelMips(coverage,width,height,3,caps?1:8);
        std::vector<D3D11_SUBRESOURCE_DATA> data{{coverage.data(),width,0}};
        for(const auto& mip:mips)data.push_back({mip.pixels.data(),mip.width,0});
        auto image=std::make_shared<WheelLabelImage>();
        D3D11_TEXTURE2D_DESC desc{};desc.Width=width;desc.Height=height;desc.MipLevels=UINT(data.size());desc.ArraySize=desc.SampleDesc.Count=1;
        desc.Format=DXGI_FORMAT_R8_UNORM;desc.Usage=D3D11_USAGE_IMMUTABLE;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        const bool ok=SUCCEEDED(device->CreateTexture2D(&desc,data.data(),image->texture.put())) &&
            SUCCEEDED(device->CreateShaderResourceView(image->texture.get(),nullptr,image->view.put()));
        SelectObject(dc,prior);DeleteObject(bitmap);DeleteDC(dc);
        return ok?image:nullptr;
    }
    static std::shared_ptr<WheelLabelAsset> load(ID3D11Device* device,const og::WheelUltraLinkFrame& frame,
                                               const std::shared_ptr<WheelLabelAsset>& previous) {
        auto result=std::make_shared<WheelLabelAsset>();result->source=frame;
        bool namesEqual=!!previous,capsEqual=!!previous;
        if(previous)for(unsigned ring=0;ring<3;ring++) {
            const auto& before=previous->source.encoders[ring];const auto& after=frame.encoders[ring];
            namesEqual=namesEqual && before.names==after.names && before.count==after.count;
            capsEqual=capsEqual && before.value==after.value;
        }
        result->names=namesEqual?previous->names:raster(device,frame,false);
        result->caps=capsEqual?previous->caps:raster(device,frame,true);
        return result->names && result->caps?result:nullptr;
    }
    void select(ID3D11Device* device,unsigned slot,const og::WheelUltraLinkFrame& frame,bool fresh) {
        active=slot;auto& state=slots[slot];
        if(!equal(state.source,frame))state.failed=false;
        state.source=frame;state.live=fresh;
        if(pending.valid() && idle()) {
            std::shared_ptr<WheelLabelAsset> completed;
            try{completed=pending.get();}catch(...){}
            for(auto& entry:slots)if(entry.live && sameNames(entry.source,loading)) {
                // Values may arrive faster than a slow machine can rasterize.
                // Publish each coherent completion before requesting the latest
                // state, rather than starving forever on an exact-value match.
                if(completed)entry.asset=completed;
                entry.failed=!completed;
            }
        }
        if(!fresh || state.failed || (state.asset && equal(state.asset->source,frame)))return;
        for(const auto& entry:slots)if(entry.asset && equal(entry.asset->source,frame)){state.asset=entry.asset;return;}
        if(!pending.valid()) {
            loading=frame;
            pending=submit([retained=Microsoft::WRL::ComPtr<ID3D11Device>(device),frame,previous=state.asset] {
                return load(retained.Get(),frame,previous);
            });
        }
    }
};
bool MeshRenderer::labelsIdle() const noexcept {return !labels || labels->idle();}
void MeshRenderer::forgetLabels(unsigned slot) noexcept {if(labels && slot<15)labels->slots[slot]={};}
void MeshRenderer::setUltraLink(ID3D11Device* device,bool enabled,const og::WheelUltraLinkFrame& frame,uint64_t now) noexcept {
    if(!labels)return;
    const bool any=std::any_of(frame.encoders.begin(),frame.encoders.end(),[](const auto& e){return e.enabled && e.mode>=1 && e.mode<=e.count && e.count<=8;});
    try {labels->select(device,activeSlot,frame,enabled && activeKind==7 && any && og::wheel_ultralink_fresh(frame,now));}
    catch(...) {labels->slots[activeSlot].live=false;}
}
