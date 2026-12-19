#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

// Local CBR2 pair. Replace the EE transport tick at 0x25D870.
// Keep the original game state machines at 0x1D1A20 and 0x1D1CF0.
// No sockets, disk files, process access or shared pointers.
namespace cbrpair {
constexpr unsigned txAddr=0xc751c0, rxAddr=0xc751c4, txCount=0xc751c8, rxCount=0xc751cc;
constexpr unsigned flags=0xc741bc, cabinetId=0xcf4e1c, cabinetType=0xcf4e26;
constexpr unsigned maxData=0x7fe, bytes=0x800;
inline uint32_t get(const uint8_t* mem,unsigned at) {
    uint32_t v; std::memcpy(&v,mem+at,4); return v;
}
inline void put(uint8_t* mem,unsigned at,uint32_t v) { std::memcpy(mem+at,&v,4); }
inline bool safeBuffer(unsigned addr,unsigned size) {
    return addr>=0x100000 && addr<=0x2000000u-size;
}
struct Packet {
    uint32_t count;
    uint8_t data[bytes];
    // EE 0x25D4DC..0x25D56C. The guest hands off a length including
    // one reserved byte. An idle exchange is one byte of value 1.
    bool encode(const uint8_t* ram) {
        const auto src=get(ram,txAddr), n=get(ram,txCount);
        if(n>maxData || (n && !safeBuffer(src,n))) return false;
        count=n+1;
        data[0]=0;
        uint8_t sum=1;
        for(unsigned i=1;i<n;++i) {
            data[i]=ram[src+i-1];
            sum=uint8_t(sum+data[i]);
        }
        data[n]=sum;
        return true;
    }
    // EE 0x25D708..0x25D7DC removes byte zero and retains the checksum.
    bool deliver(uint8_t* ram) const {
        const auto dst=get(ram,rxAddr);
        if(!count || count>maxData+1 || (count>1 && !safeBuffer(dst,count-1))) return false;
        uint8_t sum=1;
        for(unsigned i=1;i<count-1;++i) sum=uint8_t(sum+data[i]);
        if(sum!=data[count-1]) return false;
        std::memcpy(ram+0xc749c0,data,count);
        put(ram,rxCount,count);
        if(count>1) std::memcpy(ram+dst,data+1,count-1);
        return true;
    }
};

struct alignas(64) Lane {
    volatile LONG pid, sequence, closed, pause;
    alignas(8) volatile LONG64 pulse;
    Packet slot[2];
};
struct Shared { Lane lane[2]; };
inline LONG acquire(volatile LONG* p) { return InterlockedCompareExchange(p,0,0); }
inline ULONGLONG pulseOf(Lane* p) { return static_cast<ULONGLONG>(InterlockedCompareExchange64(&p->pulse,0,0)); }
constexpr DWORD startupMs=30000, exchangeMs=5000;

struct Pair {
    HANDLE mapping=nullptr;
    Shared* mem=nullptr;
    Lane *ours=nullptr,*peer=nullptr;
    unsigned role=0;
    LONG step=0;
    bool trace=false;
    ULONGLONG started=0;
    Pair()=default;
    Pair(const Pair&)=delete;
    Pair& operator=(const Pair&)=delete;
    ~Pair() {
        if(ours) InterlockedExchange(&ours->closed,1);
        if(mem) UnmapViewOfFile(mem);
        if(mapping) CloseHandle(mapping);
    }
    bool open(const char* token,unsigned side) {
        if(mapping || !token || side>1 || std::strlen(token)!=32 ||
           std::strspn(token,"0123456789abcdefABCDEF")!=32) return false;
        char name[64];
        std::snprintf(name,sizeof(name),"Local\\CBR2-v2-%s",token);
        for(char* c=std::strrchr(name,'-')+1;*c;++c) if(*c>='A'&&*c<='F') *c+=32;
        mapping=CreateFileMappingA(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Shared),name);
        if(!mapping) return false;
        mem=static_cast<Shared*>(MapViewOfFile(mapping,FILE_MAP_WRITE|FILE_MAP_READ,0,0,sizeof(Shared)));
        if(!mem) return false;
        role=side;
        if(InterlockedCompareExchange(&mem->lane[role].pid,LONG(GetCurrentProcessId()),0)) return false;
        ours=&mem->lane[role]; peer=&mem->lane[1-role];
        started=GetTickCount64();
        InterlockedExchange64(&ours->pulse,static_cast<LONG64>(started));
        return true;
    }
    bool stop(const char* why) {
        if(ours && !InterlockedExchange(&ours->closed,1))
            std::fprintf(stderr,"[pair] PCB %u tick %ld stopped (%s)\n",role+1,acquire(&ours->sequence),why);
        return false;
    }
    // Called on the host thread, including during pause. Only report an
    // actual local menu here. Echoing a remote pause would latch both sides.
    int control(int state) {
        if(!ours || acquire(&ours->closed)) return -1;
        if(state!=0 && state!=1) { stop("host quit"); return -1; }
        InterlockedExchange64(&ours->pulse,static_cast<LONG64>(GetTickCount64()));
        InterlockedExchange(&ours->pause,state);
        if(acquire(&peer->closed)) { stop("peer closed"); return -1; }
        if(!acquire(&peer->sequence)) {
            if(GetTickCount64()-started>=startupMs) { stop("peer startup timeout"); return -1; }
            return 0;
        }
        const auto peerPulse=pulseOf(peer);
        if(GetTickCount64()-peerPulse>=exchangeMs) { stop("peer stalled"); return -1; }
        return acquire(&peer->pause)?2:1;
    }
    bool tick(uint8_t* ram,uint32_t gp,DWORD timeoutMs) {
        gp&=0x1fffffff;
        if(!ram || gp<0x7124 || gp>=0x2000000 || !ours) return stop("bad setup");
        // 0x25E29C sets the side flag (queried by 0x25DA10).
        // 0x303410 and 0x303420 set cabinet ID and 2 IN 1 in test mode.
        put(ram,cabinetId,role);
        ram[cabinetType]=0;
        put(ram,gp-0x7124,role);
        const uint32_t status=3|(role<<3);
        put(ram,flags,status);
        if(acquire(&ours->closed)) return false;
        if(step==0x7fffffff) return stop("tick limit");
        InterlockedExchange64(&ours->pulse,static_cast<LONG64>(GetTickCount64()));
        const auto n=++step;
        Packet& outgoing=ours->slot[n&1];
        if(!outgoing.encode(ram)) return stop("bad TX");
        std::memcpy(ram+0xc741c0,outgoing.data,outgoing.count);
        // Two slots are sufficient: neither side publishes n+2 unless the
        // other already consumed n and published n+1.
        InterlockedExchange(&ours->sequence,n);
        ULONGLONG begin=GetTickCount64();
        unsigned spins=0;
        for(;;) {
            if(acquire(&ours->closed)) return false;
            bool paused=acquire(&ours->pause)||acquire(&peer->pause);
            if(!paused && acquire(&peer->sequence)>=n) break;
            if(acquire(&peer->closed)) {
                if(!paused && acquire(&peer->sequence)>=n) break;
                return stop("peer closed");
            }
            if(paused) {
                // A live menu can stay open indefinitely. Loss of its host
                // must still unblock the EE thread even after a hard crash.
                const auto localBeat=pulseOf(ours), remoteBeat=pulseOf(peer);
                begin=GetTickCount64();
                if((acquire(&ours->pause) && begin-localBeat>=exchangeMs) ||
                   (acquire(&peer->pause) && begin-remoteBeat>=exchangeMs))
                    return stop("pause heartbeat lost");
                Sleep(4);
                continue;
            }
            if(GetTickCount64()-begin>=timeoutMs) return stop("peer timeout");
            if(spins++<64) SwitchToThread(); else Sleep(1);
        }
        const Packet received=peer->slot[n&1];
        if(!received.deliver(ram)) return stop("bad RX");
        put(ram,flags,status|0x07000060); // both transfers complete, EE 0x25D9F0
        if(trace && (n<=4 || n%120==0 || n==32)) {
            const auto v=get(ram,0x75b970);
            std::fprintf(stderr,"[pair] PCB %u tick %ld tx=%u rx=%u state=%u status=%08x\n",
                role+1,n,outgoing.count,received.count,v,get(ram,0x75b974));
        }
        return true;
    }
};

// A missing token disables the link and cannot invoke the network driver.
inline Pair& session() {
    static Pair pair;
    static const bool active=[](){
        const auto side=std::getenv("CBR_PAIR_SIDE");
        if(!side || (std::strcmp(side,"1") && std::strcmp(side,"2"))) return false;
        const auto trace=std::getenv("CBR_PAIR_TRACE");
        pair.trace=trace && !std::strcmp(trace,"1");
        return pair.open(std::getenv("CBR_PAIR_TOKEN"),unsigned(*side-'1'));
    }();
    (void)active;
    return pair;
}
inline void exchange(uint8_t* ram,uint32_t gp) {
    auto& pair=session();
    if(pair.ours) pair.tick(ram,gp,pair.step?exchangeMs:startupMs);
    else if(ram) put(ram,flags,0);
}
} // namespace cbrpair

#ifdef CBR_PAIR_EXPORT
extern "C" __declspec(dllexport) int cbrPairControl(int state) {
    return cbrpair::session().control(state);
}
#endif
