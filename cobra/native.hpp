#pragma once
#include <immintrin.h>
#include <cstring>
#include <cstdint>
// CBR2 World VU0, exact MPG ranges checked by the caller. The native
// implementation uses the same round-to-zero and FTZ/DAZ as microVU.
#pragma float_control(precise,on,push)
#pragma fp_contract(off)
namespace cbr_math {
using F=__m128;
inline F rd(const uint32_t* v) {return _mm_castsi128_ps(_mm_loadu_si128((const __m128i*)v));}
inline void wr(uint32_t* v,F x) {_mm_storeu_si128((__m128i*)v,_mm_castps_si128(x));}
template<int k> inline F lane(F x){return _mm_shuffle_ps(x,x,k*85);}
inline F rot(F x){return _mm_shuffle_ps(x,x,_MM_SHUFFLE(3,0,2,1));}
inline F rev(F x){return _mm_shuffle_ps(x,x,_MM_SHUFFLE(3,1,0,2));}
inline F xyz(F x, F orig){return _mm_blend_ps(x,orig,8);}
inline unsigned mac(F x,int bits){
 auto y=_mm_shuffle_ps(x,x,0x1b);
 return (_mm_movemask_ps(_mm_cmpeq_ps(y,_mm_setzero_ps()))&bits) | ((_mm_movemask_ps(y)&bits)<<4);
}
inline unsigned status(unsigned m){return (m&15?1u:0u)|(m&240?2u:0u);}
inline void finish(const Kzvu0Host& h,unsigned st,unsigned m,unsigned sticky,unsigned extra=0){
 *h.mac=m;
 *h.status=uint16_t((st&0xc0)|status(m)|(status(sticky|m)<<6)|extra);
 h.vi[0]=0;wr(h.vf[0],_mm_set_ps(1,0,0,0));
 *h.clip2=*h.clip;
 for(int k=1;k<4;k++)h.r[k]=h.r[0];
}
inline Kzvu0CallOut first(const Kzvu0Host& h){
 auto v=h.vf;
 auto r6=rd(v[6]),r7=rd(v[7]),r8=rd(v[8]),r26=rd(v[26]),r13=rd(v[13]),r12=rd(v[12]),r21=rd(v[21]);
 r6=xyz(_mm_sub_ps(r6,rd(v[4])),r6);
 wr(v[6],r6);wr(v[18],rd(v[17]));
 // ADDw.xy with vf0 and VU DAZ. Explicitly turn -0 and subnormal
 // components into +0 even when host optimizations eliminate the add.
 v[26][0]=v[26][1]=(v[9][3]&0x7f800000u)?v[9][3]:0;
 wr(v[16],xyz(_mm_mul_ps(r13,lane<2>(r26)),rd(v[16])));
 unsigned extra=0;
 uint32_t n=v[21][3],d=v[20][3];
 if((d&0x7f800000u)==0){
  *h.q=((n^d)&0x80000000u)|0x7f7fffff;
  extra=(n&0x7f800000u)?0x820:0x410;
 }else *h.q=uint32_t(_mm_cvtsi128_si32(_mm_castps_si128(_mm_div_ss(lane<3>(r21),lane<3>(rd(v[20]))))));
 wr(v[21],xyz(_mm_mul_ps(r12,r8),r21));
 h.vi[2]=16; h.vi[4]&=16;
 wr(v[14],r13);wr(v[13],r12);wr(v[12],rd(v[11]));wr(v[11],rd(v[10]));
 F a=_mm_mul_ps(rot(r8),rev(r6));
 F b=_mm_sub_ps(a,_mm_mul_ps(rot(r6),rev(r8)));
 F c=_mm_mul_ps(rot(r6),rev(r7));
 F e=_mm_sub_ps(c,_mm_mul_ps(rot(r7),rev(r6)));
 wr(v[19],xyz(b,rd(v[19])));wr(h.acc,xyz(c,rd(h.acc)));wr(v[17],xyz(e,rd(v[17])));
 finish(h,*h.status,mac(e,14),mac(b,14)|mac(a,14)|mac(c,14),extra);
 return {0x140,0};
}
inline Kzvu0CallOut second(const Kzvu0Host& h){
 auto v=h.vf;
 const bool take=h.vi[4]==h.vi[2];
 F r5=rd(v[5]),r21=rd(v[21]),r26=rd(v[26]);
 F a=_mm_mul_ps(rd(v[22]),lane<0>(r5));
 F b=_mm_add_ps(a,_mm_mul_ps(rd(v[23]),lane<1>(r5)));
 F c=_mm_add_ps(b,_mm_mul_ps(rd(v[24]),lane<2>(r5)));
 wr(v[9],rd(v[8]));wr(v[8],rd(v[7]));wr(v[7],rd(v[6]));
 wr(v[20],c);wr(v[16],take?xyz(rd(v[16]),rd(v[14])):rd(v[14]));
 F t=_mm_add_ps(lane<0>(r21),lane<1>(r21));
 F sum=_mm_add_ps(t,lane<2>(r21));
 wr(h.acc,xyz(b,t));wr(v[21],xyz(r21,sum));
 F q=_mm_castsi128_ps(_mm_set1_epi32(int(*h.q)));
 F r15=_mm_mul_ps(r5,q);
 F u=_mm_mul_ps(r26,q);
 wr(v[15],r15);wr(v[26],_mm_blend_ps(u,r26,12));
 h.vi[2]=0xf0;h.vi[4]=uint16_t(mac(c,15)&0xf0);h.vi[3]=h.vi[4]&h.vi[1];
 finish(h,*h.status,mac(u,12),mac(r15,15)|mac(sum,1)|mac(t,1));
 return {take?0x1e8u:0x1c0u,0};
}
inline __m128i mag(const uint32_t* p) {return _mm_slli_epi32(_mm_loadu_si128((const __m128i*)p),1);}
inline bool ordinary(const Kzvu0Host& h,uint32_t pc){
 auto v=h.vf;
 auto mx=[](__m128i a,__m128i b){return _mm_max_epu32(a,b);};
 auto peak=mx(mag(v[21]),mag(v[26]));
 if(pc==0x100){
  peak=mx(peak,mx(mx(mag(v[4]),mag(v[6])),mx(mag(v[7]),mag(v[8]))));
  peak=mx(peak,mx(mx(mag(v[9]),mag(v[12])),mx(mag(v[13]),mag(v[20]))));
 }else{
  if((*h.q&0x7f800000u)==0x7f800000u)return false;
  peak=mx(peak,mx(mx(mag(v[5]),mag(v[22])),mx(mag(v[23]),mag(v[24]))));
 }
 return !_mm_movemask_epi8(_mm_cmpeq_epi32(_mm_srli_epi32(peak,24),_mm_set1_epi32(255)));
}
inline Kzvu0CallOut call(const Kzvu0Host& h,uint32_t pc){
 const auto csr=_mm_getcsr();_mm_setcsr(0xffc0);
 auto result=pc==0x100?first(h):second(h);
 _mm_setcsr(csr);return result;
}
}

#pragma float_control(pop)

