#pragma once
#include <cstddef>
#include <cstdint>
namespace cbr_vucode {
inline bool matches(const void* image, std::size_t length) noexcept {
 auto p=static_cast<const unsigned char*>(image);
 if(!p||length<0x278) return false;
 auto fingerprint=[p](unsigned off,unsigned n){
  uint64_t h=14695981039346656037ull;
  for(unsigned i=0;i<n;++i)h=(h^p[off+i])*1099511628211ull;
  return h;
 };
 if(fingerprint(0x000,88)!=0xa6166f0513abd60dull)return false;
 if(fingerprint(0x080,64)!=0xb24c432a2caad852ull)return false;
 if(fingerprint(0x100,64)!=0xed7a4f68f253bd8dull)return false;
 if(fingerprint(0x180,104)!=0x1ffe10c1afbdedceull)return false;
 if(fingerprint(0x200,120)!=0x1fc563fac50c5eedull)return false;
 return true;
}
}
