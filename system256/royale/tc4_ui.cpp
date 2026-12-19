// Drop-in implementation of the existing r14 DX11 UI callbacks. No guest writes.
// Both texture updates and draws are dispatched on the GS thread.
#define NOMINMAX
#include "tc4_ui.h"
#include "tc4_wide.h"
#include <d3d11.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <list>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#include <future>
#include <chrono>

namespace tc4ui {
namespace {
using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;
using Byte = unsigned char;
using Bytes = std::vector<Byte>;
using U64 = std::uint64_t;
constexpr size_t MiB = 1024 * 1024;
constexpr size_t maxSheets = 192, maxKeys = 2048;
constexpr size_t maxRaw = 24 * MiB, maxPending = 24 * MiB, maxHD = 96 * MiB;
constexpr unsigned scale = 5;

bool flag(const char* key) {
    const auto* s = std::getenv(key);
    return s && s[0] == '1' && s[1] == 0;
}
U64 setting(const char* key, U64 fallback) {
    const auto* s = std::getenv(key);
    return s && *s ? std::strtoull(s,nullptr,10) : fallback;
}
bool valid(int w, int h) { return w >= 8 && h >= 8 && w <= 1024 && h <= 1024; }
U64 frame() { return tc4wide::tick.load(std::memory_order_relaxed); }
U64 digest(int w, int h, const Byte* src, int pitch) {
    // Hash only occupied RGBA bytes, never padding in the upload.
    U64 v = 14695981039346656037ull;
    for (int y=0; y<h; ++y) {
        const auto* p = src + size_t(y)*pitch;
        for (int x=0; x<w*4; ++x) v = (v ^ p[x]) * 1099511628211ull;
    }
    return v;
}
unsigned sample(int w, int h, const Byte* src, int pitch) {
    unsigned s = 2166136261u;
    for (int i=1; i<=7; ++i) {
        const auto* p = src + size_t(h*i/8)*pitch + 4*(w*((3*i)%8)/8);
        for (int j=0; j<4; ++j) s = (s ^ p[j]) * 16777619u;
    }
    return s;
}
std::string name(int w, int h, U64 hash) {
    char file[64];
    std::snprintf(file,sizeof(file),"%dx%d-%016llx.rgba",w,h,(unsigned long long)hash);
    return file;
}
struct Sheet {
    int w=0, h=0;
    unsigned signature=0;
    U64 hash=0, first=0, last=0, fixed=0, other=0;
    Bytes raw;
    bool scheduled=false;
    std::future<Bytes> result;
    ComPtr<ID3D11ShaderResourceView> view;
};
struct Binding {
    const void* key;
    int w, h;
    Bytes pending;
    Sheet* sheet = nullptr;
    U64 other = 0;
};
using Entries = std::list<Binding>;
struct State {
    bool capture = !std::getenv("CBR_PAIR_SIDE") && flag("VPN3_HIDDEN_PROBE") && flag("CBR_HUD_CAPTURE");
    bool hd = false, configured = false;
    bool loaded = false, reported = false;
    U64 from = setting("CBR_HUD_FROM",5000), to = setting("CBR_HUD_TO",6400);
    size_t pending=0, retained=0;
    U64 partial=0, evictions=0, dropped=0, hits=0, misses=0;
    ID3D11Device* owner = nullptr;
    Entries entries;
    std::unordered_map<const void*,Entries::iterator> keys;
    std::list<Sheet> sheets;

    void forget(Entries::iterator i) {
        pending -= i->pending.size();
        keys.erase(i->key);
        entries.erase(i);
    }
    void bind(const void* key,int w,int h,Sheet* sheet,const Byte* src,int pitch) {
        const size_t n = src ? size_t(w)*h*4 : 0;
        while (pending+n>maxPending || entries.size()>=maxKeys) {
            forget(entries.begin());
            ++evictions;
        }
        entries.push_back({key,w,h,{},sheet});
        auto i=std::prev(entries.end());
        keys.emplace(key,i);
        if (src) {
            i->pending.resize(n);
            for (int y=0; y<h; ++y)
                std::memcpy(i->pending.data()+size_t(y)*w*4,src+size_t(y)*pitch,w*4);
            pending += n;
        }
    }
    void observe(Binding& b, U64 t) {
        if (!b.sheet) {
            const auto hash=digest(b.w,b.h,b.pending.data(),4*b.w);
            for (auto& s:sheets)
                if (b.w==s.w && b.h==s.h && hash==s.hash && b.pending==s.raw) {
                    b.sheet=&s;
                    break;
                }
            if (!b.sheet) {
                if (sheets.size()>=maxSheets || retained+b.pending.size()>maxRaw) {
                    ++dropped;
                    forget(keys.at(b.key));
                    return;
                }
                auto& s=sheets.emplace_back();
                s.w=b.w; s.h=b.h; s.hash=hash; s.first=t;
                s.signature=sample(b.w,b.h,b.pending.data(),4*b.w);
                retained+=b.pending.size();
                b.sheet=&s;
            }
            pending-=b.pending.size();
            if (b.sheet->raw.empty()) b.sheet->raw.swap(b.pending);
            else Bytes().swap(b.pending);
            b.sheet->other+=b.other;
        }
        ++b.sheet->fixed;
        b.sheet->last=t;
    }
    void save() {
        capture=false;
        const auto dir=fs::current_path()/"hud-raw";
        if (!fs::create_directory(dir)) {
            std::fprintf(stderr,"[CBR HUD] capture skipped (hud-raw already exists)\n");
            return;
        }
        std::ofstream index(dir/"index.tsv");
        index.exceptions(std::ios::badbit | std::ios::failbit);
        index<<"file\twidth\theight\tsignature\tfixed\tother\tfirst\tlast\tempty\tmax_alpha\n";
        for (auto& s:sheets) {
            auto file=name(s.w,s.h,s.hash);
            std::ofstream f(dir/file,std::ios::binary);
            f.exceptions(std::ios::badbit | std::ios::failbit);
            f.write(reinterpret_cast<const char*>(s.raw.data()),s.raw.size());
            f.close();
            unsigned empty=0, high=0;
            for (size_t j=3;j<s.raw.size();j+=4) {
                empty+=s.raw[j]==0;
                high=std::max(high,unsigned(s.raw[j]));
            }
            index<<file<<'\t'<<s.w<<'\t'<<s.h<<'\t'<<s.signature<<'\t'<<s.fixed<<'\t'
                 <<s.other<<'\t'<<s.first<<'\t'<<s.last<<'\t'<<empty<<'\t'<<high<<'\n';
        }
        index.close();
        std::fprintf(stderr,"[CBR HUD] captured=%zu bytes=%zu partial=%llu evicted=%llu dropped=%llu unbound=%llu\n",
            sheets.size(),retained,partial,evictions,dropped,misses);
        clear();
    }
    void clear() {
        keys.clear(); entries.clear(); sheets.clear();
        owner=nullptr; pending=retained=hits=0; loaded=reported=false;
    }
    void load(ID3D11Device* dev) {
        loaded=true; owner=dev;
        // Keys identify local uploads only. No original or enhanced pixels here.
        auto add=[&](int w,int h,unsigned sig,U64 key){
            auto& sheet=sheets.emplace_back();
            sheet.w=w;sheet.h=h;sheet.signature=sig;sheet.hash=key;
        };
        add(64,64,2938174016u,0x9cc348379055e143ull);
        add(128,64,3018749864u,0x9f0d25d84e6ca348ull);
        add(128,128,1441266010u,0x7e48d09399447ae6ull);
        add(128,64,1635223625u,0x1746039357cdc751ull);
        add(64,64,1459939132u,0x62ac51969c63db9eull);
        add(32,32,3705385208u,0x066a1979643adf95ull);
        add(128,128,4160704026u,0x3e50e87f173d7877ull);
        add(64,64,208002761u,0xdca6124163549e3cull);
        add(128,128,2657422770u,0x95a8bed3ee11f59full);
        add(128,128,2190604427u,0x0d73e25a52f8753dull);
        add(128,128,4039225971u,0xd4e53c0cafb42092ull);
        add(128,128,3674910617u,0x9174f2f4a820573bull);
        add(128,128,3440596086u,0x0ee20bba4bccd039ull);
        add(128,128,590142319u,0x74699eeae42b1c95ull);
        add(128,64,2367896550u,0xa61e5b46a7a3af5aull);
        add(128,64,3565932564u,0x1f03070db8600eefull);
        add(128,64,2687479045u,0x7a20ff8c2cc17782ull);
        add(128,64,4123948963u,0xa9c7e214885087bcull);
        std::fprintf(stderr,"[CBR HUD] local keys=%zu\n",sheets.size());
    }
    static Bytes upscale(Bytes source,int w,int h){
        const int W=w*scale,H=h*scale,pitch=w*4;
        const Byte* src=source.data();
        const size_t bytes=size_t(W)*H*4;
        // Two separable bounded cubic passes. Preserve alpha and pixel centres.
        auto cubic=[](float a,float b,float c,float d,float t){
            const auto v=b+.5f*t*(c-a+t*(2*a-5*b+4*c-d+t*(3*(b-c)+d-a)));
            return (std::clamp)(v,(std::min)(b,c),(std::max)(b,c));
        };
        std::vector<float> rows(size_t(W)*4*h);
        for(int y=0;y<h;y++)for(int x=0;x<W;x++){
            int i=(x+3)/5-1;
            float t=((x+3)%5)*.2f;
            for(int k=0;k<4;k++){
                auto at=[&](int j){const auto* p=src+y*pitch+4*std::clamp(j,0,w-1);
                    return k==3?float(p[3]):float(p[k])*p[3];};
                rows[(y*W+x)*4+k]=cubic(at(i-1),at(i),at(i+1),at(i+2),t);
            }
        }
        Bytes data(bytes);
        for(int y=0;y<H;y++){
            int i=(y+3)/5-1;
            float t=((y+3)%5)*.2f;
            auto at=[&](int j){return rows.data()+4*W*std::clamp(j,0,h-1);};
            auto a=at(i-1),b=at(i),c=at(i+1),d=at(i+2);
            // Filter premultiplied colour. Upload straight alpha to the original blend path.
            for(int x=0;x<W*4;x+=4){
                auto sample=[&](int i){return cubic(a[i],b[i],c[i],d[i],t);};
                const float alpha=sample(x+3);
                auto* pixel=data.data()+y*W*4+x;
                pixel[3]=Byte(alpha+.5f);
                for(int k=0;k<3;k++) pixel[k]=pixel[3]?Byte(std::clamp(sample(x+k)/alpha,0.f,255.f)+.5f):0;
            }
        }
        return data;
    }
    // Never pass a game pointer or COM object to a worker. Bind the original
    // resolution immediately and replace it only after all pixels are ready.
    void generate(Sheet& sheet,const Byte* src,int pitch){
        if(!owner || sheet.scheduled)return;
        const int w=sheet.w,h=sheet.h;
        size_t bytes=size_t(w)*h*scale*scale*4;
        if(retained+bytes>maxHD)return;
        sheet.raw.resize(size_t(w)*h*4);
        for(int y=0;y<h;++y)
            std::memcpy(sheet.raw.data()+size_t(y)*w*4,src+y*pitch,w*4);
        retained+=bytes;
        sheet.scheduled=true;
    }
    void pump(){
        unsigned inflight=0,uploaded=0;
        for(auto& sheet:sheets){
            if(!sheet.result.valid())continue;
            if(uploaded<2 && sheet.result.wait_for(std::chrono::seconds(0))==std::future_status::ready){
                upload(sheet,sheet.result.get());
                ++uploaded;
            }else ++inflight;
        }
        for(auto& sheet:sheets){
            if(inflight>=2)break;
            if(!sheet.scheduled || sheet.raw.empty() || sheet.result.valid() || sheet.view)continue;
            Bytes owned;owned.swap(sheet.raw);
            sheet.result=std::async(std::launch::async,&State::upscale,std::move(owned),sheet.w,sheet.h);
            ++inflight;
        }
    }
    void upload(Sheet& sheet,Bytes data){
        int w=sheet.w,h=sheet.h,W=w*scale,H=h*scale;
        auto dev=owner;
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width=w*scale; desc.Height=h*scale;
            desc.ArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
            desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
            desc.Usage=D3D11_USAGE_IMMUTABLE;
            desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            D3D11_SUBRESOURCE_DATA init{data.data(),desc.Width*4,0};
            ComPtr<ID3D11Texture2D> texture;
            ComPtr<ID3D11ShaderResourceView> view;
            if (FAILED(dev->CreateTexture2D(&desc,&init,&texture)) ||
                FAILED(dev->CreateShaderResourceView(texture.Get(),nullptr,&view))) return;

        sheet.view=std::move(view);
        std::fprintf(stderr,"[CBR HUD] generated locally %dx%d\n",W,H);
    }
    void fail() {
        capture=hd=false;
        clear();
        std::fprintf(stderr,"[CBR HUD] disabled after error, using original textures\n");
    }
} state;
} // namespace

void invalidate(const void* key) {
    if (state.keys.empty()) return;
    auto i=state.keys.find(key);
    if (i!=state.keys.end()) state.forget(i->second);
}
void uploaded(const void* key,int w,int h,int x,int y,int right,int bottom,const void* src,int pitch) {
    if (!state.capture && (!state.hd || state.sheets.empty())) return;
    invalidate(key); // including partial updates and reuse of a texture address
    if (!key || !valid(w,h) || !src || pitch<w*4) return;
    if (x || y || right!=w || bottom!=h) { ++state.partial; return; }
    const auto* p=static_cast<const Byte*>(src);
    try {
        if (state.capture) {
            // A cached atlas may have been uploaded long before the observation window.
            if (frame()<=state.to) state.bind(key,w,h,nullptr,p,pitch);
            return;
        }
        bool sampled=false, hashed=false;
        unsigned sig=0; U64 hash=0;
        for (auto& s:state.sheets) {
            if (w!=s.w || h!=s.h) continue;
            if (!sampled) { sig=sample(w,h,p,pitch); sampled=true; }
            if (sig!=s.signature) continue;
            if (!hashed) { hash=digest(w,h,p,pitch); hashed=true; }
            if (hash==s.hash) {
                state.generate(s,p,pitch);
                state.bind(key,w,h,&s,nullptr,0);
                break;
            }
        }
    } catch (...) { state.fail(); }
}
ID3D11ShaderResourceView* lookup(const void* key,ID3D11Device* device,bool fixedUV) {
    if (!state.capture && (!state.hd || !fixedUV || device!=state.owner)) return nullptr;
    const U64 t=state.capture ? frame() : 0;
    if (state.capture && (t<state.from || t>state.to)) return nullptr;
    auto it=state.keys.find(key);
    if (it==state.keys.end()) {
        if (state.capture && fixedUV) ++state.misses;
        return nullptr;
    }
    auto& b=*it->second;
    if (state.capture) {
        try {
            if (fixedUV) state.observe(b,t);
            else if (b.sheet) ++b.sheet->other;
            else ++b.other;
        } catch (...) { state.fail(); }
        return nullptr;
    }
    if (!b.sheet || !b.sheet->view) return nullptr;
    ++state.hits;
    ++b.sheet->fixed;
    return b.sheet->view.Get();
}
void prepare(ID3D11Device* device) {
    try {
        // The interactive host reads cobra.ini after CRT static initializers.
        // Set this once, on the GS thread after host setup and before loading.
        if (!state.configured) {
            state.hd=!state.capture && flag("CBR_HUD");
            state.configured=true;
        }
        if (state.capture && frame()>state.to) state.save();
        if (state.hd && device && !state.loaded) state.load(device);
        if (state.hd && state.loaded && device==state.owner) state.pump();
        if (state.hd && state.hits && !state.reported) {
            std::fprintf(stderr,"[CBR HUD] first hits=%llu\n",state.hits);
            state.reported=true;
        }
    } catch (...) { state.fail(); }
}
void release() {
    try {
        if (state.capture && frame()>=state.from) state.save();
        if (state.hd && state.loaded) {
            for (auto& s:state.sheets)
                std::fprintf(stderr,"[CBR HUD] %s draws=%llu\n",name(s.w,s.h,s.hash).c_str(),s.fixed);
            std::fprintf(stderr,"[CBR HUD] hits=%llu\n",state.hits);
        }
        state.clear();
    } catch (...) { state.fail(); }
}
} // namespace tc4ui
