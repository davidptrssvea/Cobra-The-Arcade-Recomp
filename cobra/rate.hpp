#ifndef CBR_WORLD_RATE_HPP
#define CBR_WORLD_RATE_HPP
#include <atomic>
#include <cstdlib>
#include <cstring>
namespace cbr_rate {
inline int parse(const char* x){
 if(!x)return 60;
 if(!std::strcmp(x,"0"))return 0;
 if(!std::strcmp(x,"90"))return 90;
 if(!std::strcmp(x,"120"))return 120;
 if(!std::strcmp(x,"144"))return 144;
 return 60;
}
struct Config{
 const bool pair=std::getenv("CBR_PAIR_SIDE")!=nullptr;
 const int requested=parse(std::getenv("CBR_OUTPUT_FPS"));
 const int fps=pair?60:requested;
 const bool low=std::getenv("CBR_LOW_LATENCY") && !std::strcmp(std::getenv("CBR_LOW_LATENCY"),"1");
 std::atomic<int> next{requested},measured{0};
 std::atomic<bool> nextLow{low},paused{false};
 bool changed()const{return next.load()!=requested || nextLow.load()!=low;}
};
inline Config& config(){static Config state;return state;}
}
#endif
