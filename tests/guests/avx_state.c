#include <stdio.h>
#include <string.h>
#include <signal.h>
#include <immintrin.h>
#include <cpuid.h>
static void h(int s){ __m256i z=_mm256_set1_epi32(7); volatile __m256i k=z; (void)k; }
int main(){
  unsigned a,b,c,d; __cpuid(1,a,b,c,d); printf("avx=%d xsave=%d osx=%d fma=%d f16c=%d\n",(c>>28)&1,(c>>26)&1,(c>>27)&1,(c>>12)&1,(c>>29)&1);
  __cpuid_count(7,0,a,b,c,d); printf("avx2=%d\n",(b>>5)&1);
  unsigned xl,xh; __asm__ volatile("xgetbv":"=a"(xl),"=d"(xh):"c"(0)); printf("xcr0=%u\n",xl);
  static unsigned char area[1024] __attribute__((aligned(64)));
  __m256i v=_mm256_set_epi64x(1,2,3,4); __asm__ volatile("vmovdqa %0,%%ymm5"::"x"(v):"ymm5");
  __asm__ volatile("xsave (%0)"::"r"(area),"a"(7),"d"(0):"memory");
  __asm__ volatile("vzeroall");
  __asm__ volatile("xrstor (%0)"::"r"(area),"a"(7),"d"(0):"memory");
  long long o[4]; __m256i r; __asm__ volatile("vmovdqa %%ymm5,%0":"=x"(r)); _mm256_storeu_si256((__m256i*)o,r); printf("%lld %lld %lld %lld\n",o[0],o[1],o[2],o[3]);
  memset(area,0,1024); __asm__ volatile("xsavec (%0)"::"r"(area),"a"(7),"d"(0):"memory"); printf("xcomp=%d\n",(int)(area[527]>>7));
  signal(SIGUSR1,h); __asm__ volatile("vmovdqa %0,%%ymm6"::"x"(v):"ymm6"); raise(SIGUSR1);
  __asm__ volatile("vmovdqa %%ymm6,%0":"=x"(r)); _mm256_storeu_si256((__m256i*)o,r); printf("after sig %lld %lld %lld %lld\n",o[0],o[1],o[2],o[3]);
  unsigned long long fsb; __asm__ volatile("rdfsbase %0":"=r"(fsb)); printf("fsbase nonzero=%d\n",fsb!=0);
  return 0; }
