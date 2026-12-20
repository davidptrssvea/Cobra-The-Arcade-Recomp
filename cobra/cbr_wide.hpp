#pragma once
// CBR2 World, single-cabinet widescreen mode.
// Include after tc4_aim.h. Keep tc4wide::requested, media and menu inactive.
#include <atomic>
#include "aim.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <initializer_list>

namespace cbrwide {
using U = std::uint32_t;
using Tick = unsigned long long;
inline bool flag(const char* key) {
    const auto p=std::getenv(key);
    return p && p[0]=='1' && p[1]=='\0';
}
inline Tick ticks(const char* key) {
    const auto p=std::getenv(key);
    if(!p || *p<'0' || *p>'9') return 0;
    char* end=nullptr;
    const auto n=std::strtoull(p,&end,10);
    return end && *end=='\0' && n<10000000 ? n : 0;
}
struct Trial {
    const Tick from=ticks("CBR_WIDE_FROM"), until=ticks("CBR_WIDE_UNTIL");
    const bool qa=std::getenv("VPN3_HIDDEN_PROBE") && !std::getenv("CBR_PAIR_SIDE")
                  && from && from<until;
    const bool trace=qa && flag("CBR_WIDE_TRACE");
    const bool enabled=!std::getenv("CBR_PAIR_SIDE") && flag("CBR_WIDE");
    const bool ultra=enabled && flag("CBR_ULTRAWIDE");
    const bool change=enabled || (qa && flag("CBR_WIDE_TEST"));
    bool contains(Tick t) const {return enabled || (qa && t>=from && t<until);}
};
inline const Trial& test(){static const Trial config;return config;}
// Keep the display and input rectangle constant even when no 3D camera exists.
inline bool displayWide(){return test().enabled || tc4wide::wideOutput();}
// Match 2560x1080 and 3440x1440 panels. Only widen a validated gameplay camera.
inline std::atomic<float> panelRatio{21.f/9.f};
inline bool ultraView(){return test().ultra && tc4wide::active.load();}
inline float wideRatio(){return ultraView()?panelRatio.load():16.f/9.f;}
inline float cameraScale(){return test().ultra?(4.f/3.f)/panelRatio.load():.75f;}
// The EE runtime allocates 64 MiB on this board. Require a physical pointer,
// never fold a bad pointer back into RAM with the alias mask.
inline constexpr bool inRam(U a,U need,U bytes) {
    return a>=0x100000u && need<=bytes && a<=bytes-need && !(a&3u);
}
static_assert(inRam(0x03efffd0,64,0x04000000) && !inRam(0x03efffd0,64,0x02000000));
static_assert(inRam(0x03ffffc0,64,0x04000000) && !inRam(0x03ffffc4,64,0x04000000));
static_assert(!inRam(0xfffffff0,64,0x04000000) && !inRam(0x00100000,64,32));
template<class T> inline T get(const std::uint8_t* mem,U a) {
    T x; std::memcpy(&x,mem+a,sizeof(x));return x;
}
inline void write(std::uint8_t* mem,U a,float x) {std::memcpy(mem+a,&x,4);}

// A 3D camera also runs behind title cards and menus. Require both the score
// and clock seen by the GS. Briefly bridge queue latency and missing fields.
// The EE alone decides the aspect, projection, aim and cursor for the frame.
inline std::atomic<Tick> scoreSeen{0}, timeSeen{0};
// Do not enter gameplay on stale evidence. While playing, bridge the short
// gaps during a hit effect without re-arming on a stale or future timestamp.
inline bool gameplay(Tick t) {
    const Tick age=tc4wide::active.load(std::memory_order_relaxed) ? 16 : 6;
    const auto fresh=[t,age](Tick v){return v && v<=t && t-v<=age;};
    return fresh(scoreSeen.load(std::memory_order_relaxed)) &&
           fresh(timeSeen.load(std::memory_order_relaxed));
}
// The following state is local to the EE thread.
struct State {
    Tick fresh=0, applied=0;
    bool armed=false, changed=false;
    U lastReject=~0u;
    unsigned cameras=0, posts=0, inputs=0, otherViews=0, failures=0;
    unsigned rays[4]{}, failedRays[4]{};
    Tick ringTick[7]{};
    unsigned rings[7]{}, failedRings[7]{};
};
// Keep later shots visible even when the game sets the camera every field.
inline bool sample(unsigned& count,bool changed=false) {
    const unsigned i=count++;
    return i<8 || (i<7200 && (changed || i%30==0));
}
inline State& state(){static State instance;return instance;}
inline void publish(bool active,Tick frame) {
    if(active) tc4wide::cameraFrame.store(frame,std::memory_order_relaxed);
    if(tc4wide::active.load()!=active) {
        static const bool watch=flag("VPN3_HIDDEN_PROBE") && flag("CBR_WIDE_LOG");
        if(watch)std::fprintf(stderr,"[CBR view] frame=%llu aspect=%s camera=%u\n",frame,(test().enabled || active)?(active && test().ultra?"21:9":"16:9"):"4:3",unsigned(active));
        tc4wide::setActive(active);
    }
}
inline void onFrame(Tick frame) {
    auto& s=state();
    // The renderer can repeat the last projected field while the game pauses
    // camera updates. Keep the viewport, aim and HUD together for that field.
    const bool recent=s.changed && frame>=s.applied && frame-s.applied<=12 && gameplay(frame);
    if(!test().change || !test().contains(frame) || frame<s.applied || (frame-s.applied>2 && !recent)) {
        s.armed=s.changed=false;
        if(tc4wide::active.load()) publish(false,frame);
    }
}
inline bool nearValue(float a,float b) {return std::isfinite(a) && std::abs(a-b)<0.001f*(1.f+std::abs(b));}
inline constexpr U slotAddress=0x59B138, desc=0xBCB500, focal=0xBCB470;
inline constexpr U visibility=0xBC6780, proj=0xBC6A80, clip=0xBC6D80;
inline constexpr U screen=0xBC7080, viewport=0xBC7380, lens=0xBC7980, view=0xBC7C80;


// A projected marker is not a fixed HUD sprite. Scale its local X extent once,
// around the guest's own centre. Do not edit projection, target selection or JVS.
inline void ring(std::uint8_t* mem,U ramSize,U pc,U target,U sp,U arg,U arg1,
                 U reg16,U reg17,U slot,Tick t,State& s,const Trial& opt) {
    unsigned path;
    switch(pc) {
        case 0x26B0C8: path=0; break; // whole, centred cursor quad
        case 0x26B120: path=1; break; // four independently rotated quadrants
        case 0x25F438: path=2; break; // target rim and segments
        case 0x25FD90: path=3; break; // two strips, settled
        case 0x25FDE8: path=4; break;
        case 0x25FF44: path=5; break; // two strips, expanding
        case 0x25FF9C: path=6; break;
        default: return;
    }
    if(target!=(path<2 ? 0x274230u : 0x25F4B0u)) return;
    const bool adjust=opt.change && s.changed && tc4wide::active.load(std::memory_order_relaxed);
    if(!adjust && !opt.trace && !(path<2 && cbrSightHidden().load(std::memory_order_relaxed))) return;
    const auto f=[&](U a){return get<float>(mem,a);};
    const auto fail=[&](const char* reason,float a=0,float b=0,float c=0,float d=0){
        if(opt.trace && s.failedRings[path]++<6)
            std::fprintf(stderr,"[CBR wide] frame=%llu ringReject=%s pc=%06x slot=%u sp=%08x "
                "a0=%08x a1=%08x s0=%08x s1=%08x values=%.5f,%.5f,%.5f,%.5f\n",
                t,reason,pc,slot,sp,arg,arg1,reg16,reg17,a,b,c,d);
    };
    const auto report=[&](const char* kind,float cx,float cy,float before,float after){
        if(!opt.trace || s.rings[path]>=128) return;
        // Keep the first few non-central vertices, then one per sampled field.
        if(std::abs(before)<0.001f || (s.rings[path]>=4 && (s.ringTick[path]==t || t%3))) return;
        s.ringTick[path]=t;
        ++s.rings[path];
        std::fprintf(stderr,"[CBR wide] frame=%llu ring=%s pc=%06x center=%.4f,%.4f "
            "before=%.6f after=%.6f wide=%u\n",t,kind,pc,cx-1728.f,2.f*(cy-1936.f),
            before,after,unsigned(adjust));
    };
    if(slot!=0) return fail("slot");
    if((sp&15u) || !inRam(sp,0x180,ramSize)) return fail("stack");
    if(path<2) {
        // 26ABB0 constructs a fresh local matrix at sp+B0. 2741A0 calls
        // 274280 before each submission, including every 90-degree rotation.
        // Scale *after* rotation so quarters join and translation stays fixed.
        if(arg!=sp+0xB0u) return fail("matrix");
        const U mode=get<U>(mem,arg+0xB0), corners=get<U>(mem,arg+0xB8);
        if(mode!=(path==0 ? 1u : 0u) || corners!=0x5827B0u+mode*64u)
            return fail("corners",float(mode),float(corners));
        const float cx=f(arg+48),cy=f(arg+52),w=f(arg+96),h=f(arg+100);
        if(w==0.f && h==0.f) return; // Hidden cursor with no drawable area.
        const float u=f(arg),v=f(arg+16);
        if(!nearValue(cx,1728.f+f(arg+80)) || !nearValue(cy,1936.f+f(arg+84)) ||
           !(w>0 && w<=2048 && h==w) || f(arg+32)!=0)
            return fail("cursor",cx,cy,w,h);
        const float extent=std::sqrt(u*u+v*v);
        if(!std::isfinite(extent) || std::abs(extent-w)>.02f*w)
            return fail("basis",u,v,extent,w);
        if(cbrSightHidden().load(std::memory_order_relaxed)) {
            // The whole cursor and each rotated quadrant have their own
            // temporary XY matrix. Collapse only the emitted quad's width.
            // Never change input, hit testing, lock rims or the stored scale.
            write(mem,arg,0.f);
            write(mem,arg+16,0.f);
            static unsigned seen=0;
            if(!(seen & (1u<<path))){
                seen |= 1u<<path;
                std::fprintf(stderr,"[CBR sight] guest cursor %06x hidden at %llu\n",pc,t);
            }
        } else if(adjust) {
            write(mem,arg,u*cameraScale());
            write(mem,arg+16,v*cameraScale());
        }
        if(opt.trace) report("cursor",cx,cy,extent,std::sqrt(f(arg)*f(arg)+f(arg+16)*f(arg+16)));
        return;
    }
    // 260360 projects the enemy through BC7080 and divides by W *before*
    // building any rings. 25F4B0 converts one XYZW in place to fixed point.
    // Accept only the known in-place vertices, including EE direct RAM mirrors.
    if(arg!=arg1 || (arg&15u)) return fail("packet");
    const U region=arg & 0xE0000000u;
    if(region && region!=0x20000000u && region!=0x80000000u && region!=0xA0000000u)
        return fail("region");
    // System 256 command buffers use the 0x30000000 EE RAM mirror.
    // Accept only this verified 64 MiB segment, then recheck the full point.
    const U point=(arg>=0x30000000u && arg-0x30000000u<ramSize) ? arg-0x30000000u : arg-region;
    if(!inRam(point,16,ramSize)) return fail("address");
    const bool rim=path==2;
    if(rim) {
        // 25F4D0 passes sp+A8 to 25EED0, whose own stack frame is C0 bytes.
        if(reg16!=sp+0x168u || arg!=reg17+16u) return fail("rim");
    } else {
        if(reg17>1 || arg!=reg16+((path==3 || path==5) ? 16u : 48u))
            return fail("strip");
    }
    const U center=rim ? reg16 : sp+0xF0u;
    const float cx=f(center),cy=f(center+4);
    const float x=f(point),y=f(point+4),z=f(point+8),w=f(point+12);
    // 25F9D0 adds two homogeneous vectors with W=1 (11DD30 VADD.xyzw).
    if(z!=16777215.f || w!=(rim ? 1.f : 2.f)) return fail("zw",x,y,z,w);
    if(!(cx>=100.f && cx<=4000.f && std::abs(cy)<8192.f &&
         std::abs(x-cx)<=512.f && std::abs(y-cy)<=256.f)) return fail("extent",cx,cy,x,y);
    if(adjust) write(mem,point,cx+cameraScale()*(x-cx));
    if(opt.trace) report(rim ? "rim" : "strip",cx,cy,x-cx,f(point)-cx);
}

inline void branch(std::uint8_t* mem,U ramSize,U pc,U target,U gp,U sp,U arg,U arg1,
                   U reg16,U reg17,U reg20,U reg21) {
    const Tick t=tc4wide::tick.load(std::memory_order_relaxed);
    const auto& opt=test();
    const bool hideCursor=target==0x274230u && cbrSightHidden().load(std::memory_order_relaxed);
    if(!mem || (!hideCursor && ((!opt.trace && !opt.change) || !opt.contains(t))) || gp!=0x5A1EF0u ||
       !inRam(desc,0x54,ramSize)) return;
    auto& s=state();
    const auto good=[&](U a,U n){return inRam(a,n,ramSize);};
    const auto f=[&](U a){return get<float>(mem,a);};
    const U slot=get<U>(mem,slotAddress);
    const bool tracing=opt.trace;
    if(target==0x274230u || target==0x25F4B0u)
        return ring(mem,ramSize,pc,target,sp,arg,arg1,reg16,reg17,slot,t,s,opt);
    if(pc==0x146790 && target==0x23F1F0) {
        // A fresh JAL to the FOV builder must precede every attempted edit.
        s.fresh=t;
        s.armed=slot==0 && arg==0;
        if(tracing && !s.armed && s.otherViews++<8){
            std::fprintf(stderr,"[CBR wide] frame=%llu otherView=%u index=%u\n",t,slot,arg);
        }
        return;
    }
    if(pc==0x1467E4 && target==0x2380F0) {
        const float k=f(focal);
        U reject=0;
        if(!s.armed) reject|=1;
        if(s.fresh!=t) reject|=2;
        if(slot) reject|=4;
        if(arg!=sp+0x30u) reject|=8;
        if(!good(arg,64)) reject|=0x10;
        if(get<U>(mem,desc+0x30)!=0x00E00280u || get<U>(mem,desc+0x34)!=2000 ||
           get<U>(mem,desc+0x38)!=1000) reject|=0x20;
        if(get<std::uint16_t>(mem,desc+0x50)) reject|=0x40;
        if(!(k>1.f && k<10000.f)) reject|=0x80;
        if(f(lens+44)!=-1.f || f(viewport+44)!=-1.f ||
           f(proj+44)!=1.f || f(visibility+44)!=1.f) reject|=0x100;
        if(!nearValue(f(lens),k) || !nearValue(f(viewport),k) ||
           !nearValue(f(proj),-k/2000.f) || !nearValue(f(visibility),-k/640.f)) reject|=0x200;
        const bool valid=reject==0;
        if(tracing && sample(s.cameras,s.lastReject!=reject)){
            std::fprintf(stderr,"[CBR wide] frame=%llu camera slot=%u valid=%u geom=%08x range=%u,%u "
                "mirror=%u fov=%u focal=%.5f lens=%.5f viewport=%.5f proj=%.7f vis=%.7f "
                "reject=%03x ram=%08x sp=%08x a0=%08x fresh=%llu armed=%u w=%.3f,%.3f,%.3f,%.3f\n",
                t,slot,unsigned(valid),get<U>(mem,desc+0x30),get<U>(mem,desc+0x34),
                get<U>(mem,desc+0x38),unsigned(get<std::uint16_t>(mem,desc+0x50)),
                unsigned(get<std::uint16_t>(mem,desc+0x52)),k,f(lens),f(viewport),f(proj),f(visibility),
                reject,ramSize,sp,arg,s.fresh,unsigned(s.armed),f(lens+44),f(viewport+44),f(proj+44),f(visibility+44));
        }
        s.lastReject=reject;
        s.armed=false;
        s.changed=valid && opt.change && gameplay(t);
        if(s.changed) {
            // All four inputs were freshly generated at 0x146790. Do not edit k.
            // The very next callee rebuilds clip and screen for this camera.
            for(U a : {lens,viewport,proj,visibility}) write(mem,a,f(a)*cameraScale());
            s.applied=t;
        }
        publish(s.changed,t);
        return;
    }
    if(tracing && pc==0x13DC48 && target==0x1400E0) {
        // Check the whole X column, using the guest's own centre and W.
        bool matches=slot==0;
        for(U i=0;i<64;i+=16) {
            const float expected=f(view+i)*f(viewport)+f(screen+i+12)*float(get<int>(mem,desc+12));
            matches=matches && nearValue(f(clip+i),f(view+i)*f(proj)) && nearValue(f(screen+i),expected);
        }
        if(sample(s.posts) || (!matches && s.failures++<24))
            std::fprintf(stderr,"[CBR wide] frame=%llu post slot=%u wide=%u products=%u x=%.5f y=%.5f\n",
                     t,slot,unsigned(s.changed),unsigned(matches),f(viewport),f(viewport+20));
        return;
    }
    if(tracing && pc==0x142248 && target==0x14A9F0 && good(reg21,0x14)) {
        const U pad=get<U>(mem,reg21+8);
        if(good(pad,12) && s.inputs++<128) {
            std::fprintf(stderr,"[CBR wide] frame=%llu input x=%d y=%d valid=%u norm=%.6f,%.6f\n",
                         t,get<int>(mem,pad),get<int>(mem,pad+4),get<U>(mem,pad+8),f(reg21+12),f(reg21+16));
        }
        return;
    }
    if(target!=0x105EA0) return;
    const U off=pc==0x14284C ? 0x30u : pc==0x1428E4 ? 0x40u :
                (pc==0x1429F8 || pc==0x142C50) ? 0xA0u : 0u;
    if(!off) return;
    const unsigned path=pc==0x14284C ? 0u : pc==0x1428E4 ? 1u : pc==0x1429F8 ? 2u : 3u;
    const auto failed=[&](const char* reason,float x=0,float y=0,float z=0){
        if(tracing && s.failedRays[path]++<8)
            std::fprintf(stderr,"[CBR wide] frame=%llu rayReject=%s pc=%06x slot=%u sp=%08x a1=%08x s4=%08x x=%.7f y=%.7f z=%.7f\n",
                         t,reason,pc,slot,sp,arg1,reg20,x,y,z);
    };
    if(slot!=0) return failed("slot");
    if(arg1!=sp+off || !good(arg1,16) || (arg1&15u)) return failed("stack");
    const float x=f(arg1),y=f(arg1+4),z=f(arg1+8);
    if(!std::isfinite(x) || !std::isfinite(y) || std::abs(x)>1.1f ||
       !nearValue(z,-2.41421356f)) return failed("vector",x,y,z);
    // Alternate rays already include the guest's spread. Expand only their base.
    // Leave the validated input record and the original UI positions unchanged.
    if(pc==0x142C50 && !good(reg20,0x1C)) return failed("owner",x,y,z);
    const float base=pc==0x142C50 ? f(reg20+0x14) : x;
    if(!std::isfinite(base) || std::abs(base)>1.1f) return failed("base",base,y,z);
    const bool adjust=opt.change && s.changed && tc4wide::active.load();
    if(adjust) write(mem,arg1,x+base*(1.f/cameraScale()-1.f));
    if(tracing && s.rays[path]++<64){
        std::fprintf(stderr,"[CBR wide] frame=%llu ray pc=%06x x=%.7f base=%.7f adjusted=%.7f y=%.7f z=%.7f wide=%u\n",
                     t,pc,x,base,f(arg1),y,z,unsigned(adjust));
    }
}
}
