#pragma once
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstdio>
#include <cstring>
namespace cbr_meter {
inline bool option(const char *key){
    auto p=std::getenv(key);return p && !std::strcmp(p,"1");
}
inline long long now(){
    return std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
struct Stats{
    // One writer per metric, one OSD reader. Publish a complete snapshot.
    unsigned ring[32]{},sum=0,n=0;
    std::atomic<unsigned long long> value{0};
    void sample(long long us,const char* label){
        if(us<0 || us>250000)return;
        auto& old=ring[n%32];sum-=old;
        old=static_cast<unsigned>(us);sum+=old;++n;
        unsigned count=n<32?n:32;
        value.store((static_cast<unsigned long long>(count)<<40) |
          (static_cast<unsigned long long>(sum/count)<<20) | old,std::memory_order_relaxed);
        if(std::getenv("PS2X_PERF_LOG"))std::fprintf(stderr,"[CBR latency] %s us=%u avg=%u samples=%u\n",label,old,sum/count,count);
    }
};
struct Meter{
    std::atomic<bool> enabled{option("CBR_LATENCY_METER")};
    std::atomic<long long> pending{0},armed{0};
    Stats bus,shot;
    void clear(){pending.store(0);armed.store(0);}
    // Each cabinet runs in a separate process. Only track the rising edge.
    void input(bool down){
        static thread_local bool held=false;
        if(!enabled.load(std::memory_order_relaxed)){held=down;return;}
        if(down&&!held){armed.store(0);pending.store(now());}
        held=down;
    }
    void read(bool fire){
        if(!fire || !enabled.load(std::memory_order_relaxed))return;
        auto t=pending.exchange(0);
        if(t){auto delta=now()-t;if(delta<=250000){armed.store(t);bus.sample(delta,"JVS");}}
    }
    void accepted(bool normal){
        if(!enabled.load(std::memory_order_relaxed))return;
        auto t=armed.exchange(0);
        if(t && normal)shot.sample(now()-t,"shot");
    }
};
inline Meter& get(){static Meter meter;return meter;}
inline std::atomic<bool>& p2Hidden(){
    static std::atomic<bool> flag{option("CBR_P2_HIDE_SIGHT")};return flag;
}
}
