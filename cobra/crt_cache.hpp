// Included by the private tc4_royale.cpp only. This cache owns one command
// list, never a copy of the input or output pixels. KzGS has one GS worker.
#pragma once
#include <cstdlib>
#include <utility>
#ifdef CBR_CRT_DIAGNOSTIC
#include "gs_probe.hpp"
#endif

namespace cbrcrt {
using Microsoft::WRL::ComPtr;

inline bool enabled() noexcept {
    static const bool setting=[] {
        const char* v=std::getenv("CBR_CRT_LIST");
        return !v || std::strcmp(v,"1")==0;
    }();
    return setting;
}

struct NativeList {
    // The D3D objects are explicitly pinned until the matching lifecycle hook.
    // Neither raw pointer recycling nor unchanged dimensions establish identity.
    ComPtr<ID3D11ShaderResourceView> source;
    ComPtr<ID3D11RenderTargetView> dest;
    ComPtr<ID3D11CommandList> recorded;
    ID3D11DeviceContext* immediate=nullptr;
    ID3D11DeviceContext* deferred=nullptr;
    ID3D11RenderTargetView* next=nullptr;
    int mode=0;
    float src[4]{}, dst[4]{};
#ifdef CBR_CRT_DIAGNOSTIC
    unsigned long long eligible=0, hits=0, recordings=0, drops=0;
#endif
    void clear() noexcept {
        next=nullptr;
        if(!recorded.Get()) return;
        // Release the list before either view and before any ResizeBuffers.
        recorded.Reset();
        dest.Reset(); source.Reset();
        deferred=nullptr; immediate=nullptr;
#ifdef CBR_CRT_DIAGNOSTIC
        ++drops;
#endif
    }
    bool accept(ID3D11RenderTargetView* out, int profile) noexcept {
        const bool ok=out && out==next && (profile==5 || profile==6);
        next=nullptr;
#ifdef CBR_CRT_DIAGNOSTIC
        if(ok)++eligible;
        if(ok && cbrgs::local && cbrgs::local->active)cbrgs::local->frame.listPath=1;
#endif
        return ok && enabled();
    }
    bool replay(ID3D11DeviceContext* ctx, ID3D11DeviceContext* cmd,
                ID3D11ShaderResourceView* game, ID3D11RenderTargetView* target,
                const float* uv, const float* rect, int profile) noexcept {
        if(!recorded.Get() || ctx!=immediate || cmd!=deferred || game!=source.Get() ||
           target!=dest.Get() || mode!=profile || std::memcmp(src,uv,sizeof(src)) ||
           std::memcmp(dst,rect,sizeof(dst))) return false;
#ifdef CBR_CRT_DIAGNOSTIC
        ++hits;
        if(cbrgs::local && cbrgs::local->active)cbrgs::local->frame.listPath=3;
        cbrgs::Slice cbrMeasure(cbrgs::Part::execute);
#endif
        // Restore the immediate context exactly as on the recording path.
        ctx->ExecuteCommandList(recorded.Get(),TRUE);
        return true;
    }
    void save(ID3D11DeviceContext* ctx, ID3D11DeviceContext* cmd,
              ID3D11ShaderResourceView* game, ID3D11RenderTargetView* target,
              const float* uv, const float* rect, int profile,
              ComPtr<ID3D11CommandList>&& list) noexcept {
        if(!list.Get())return;
        source=game; dest=target; immediate=ctx; deferred=cmd; mode=profile;
        std::memcpy(src,uv,sizeof(src));
        std::memcpy(dst,rect,sizeof(dst));
        recorded=std::move(list);
#ifdef CBR_CRT_DIAGNOSTIC
        ++recordings;
        if(cbrgs::local && cbrgs::local->active)cbrgs::local->frame.listPath=2;
#endif
    }
};
static thread_local NativeList commands;
}

// Only GSDevice11 may arm the next native CRT draw, never off-screen captures.
extern "C" void cbrCrtArm(ID3D11RenderTargetView* back) noexcept {
    if(!back)cbrcrt::commands.clear();
    else cbrcrt::commands.next=back;
}
extern "C" void cbrCrtDrop() noexcept {
    cbrcrt::commands.clear();
}
static void cbrCrtClose() noexcept {
    cbrCrtDrop();
#ifdef CBR_CRT_DIAGNOSTIC
    auto& c=cbrcrt::commands;
    if (std::getenv("VPN3_HIDDEN_PROBE")) {
        std::fprintf(stderr,
            "[CBR CRT list] enabled=%u eligible=%llu hits=%llu recorded=%llu released=%llu\n",
            unsigned(cbrcrt::enabled()),c.eligible,c.hits,c.recordings,c.drops);
    }
    c.eligible=c.hits=c.recordings=c.drops=0;
#endif
}
