// Opt-in diagnostics never run in a production build.
namespace cbr_math {
#ifdef CBR_VALIDATE_VECTOR
struct alignas(32) Shadow {
 uint32_t v[32][4];uint16_t vi[16];uint32_t a[4];uint16_t s;uint32_t m,c,d,r[4],i,q;
 Kzvu0Host host(){return {v,vi,a,&s,&m,&c,&d,r,&i,&q};}
 void read(const Kzvu0Host& h){
  std::memcpy(v,h.vf,sizeof(v));std::memcpy(vi,h.vi,sizeof(vi));std::memcpy(a,h.acc,sizeof(a));
  s=*h.status;m=*h.mac;c=*h.clip;d=*h.clip2;std::memcpy(r,h.r,16);i=*h.i;q=*h.q;
 }
 bool same(const Kzvu0Host& h){
  return !std::memcmp(v,h.vf,sizeof(v))&&!std::memcmp(vi,h.vi,sizeof(vi))&&!std::memcmp(a,h.acc,sizeof(a))
    &&s==*h.status&&m==*h.mac&&c==*h.clip&&d==*h.clip2&&!std::memcmp(r,h.r,16)&&i==*h.i&&q==*h.q;
 }
};
#endif
struct Native {
 bool valid=false;
 bool enabled=[]{
  const auto sw=std::getenv("CBR_NATIVE_VU");
  return (!sw||std::strcmp(sw,"0"))&&!std::getenv("TC4_TEST_VU_INTERPRETER")&&!std::getenv("TC4_TEST_VU_CLAMP");
 }();
#ifdef CBR_VALIDATE_VECTOR
 uint64_t hit=0,checked=0,bad=0,skipped=0,miss=0;
 void report(){
  std::fprintf(stderr,"[CBR vector] calls=%llu checked=%llu mismatch=%llu exceptional=%llu unrecognized=%llu\n",
    hit,checked,bad,skipped,miss);
 }
 __declspec(noinline) Kzvu0CallOut check(const Kzvu0Host& h,uint32_t pc){
  Shadow test;
  test.read(h);
  auto predicted=call(test.host(),pc);
  auto truth=kzvu0Call(h,pc,4096u,0);
  ++checked;
  if(!test.same(h)||predicted.tpc!=truth.tpc||predicted.vpuStat!=truth.vpuStat){
   ++bad;enabled=false;report();
   std::fprintf(stderr,"[CBR vector] mismatch pc=%x flags=%x/%x mac=%x/%x\n",pc,test.s,*h.status,test.m,*h.mac);
  }
  return truth;
 }
#endif
 Kzvu0CallOut run(const Kzvu0Host& h,uint32_t pc,uint32_t caller,uint32_t fbrst){
  if(enabled && !fbrst && ((pc==0x100u&&caller==0x196c5cu)||(pc==0x180u&&caller==0x196c88u))){
   if(valid && ordinary(h,pc)){
#ifdef CBR_VALIDATE_VECTOR
    ++hit;
    if(hit<=2048||hit%997==0)return check(h,pc);
#endif
    return call(h,pc);
   }
#ifdef CBR_VALIDATE_VECTOR
   if(valid)++skipped;else ++miss;
#endif
  }
  return kzvu0Call(h,pc,4096u,fbrst);
 }
};
}
