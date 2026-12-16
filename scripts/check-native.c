#include "../src/radioinject/ri.c"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdio.h>
#include <time.h>
struct RS RIST;
u64 AUDG, OUTG;
__attribute__((noinline)) u8 GENF(void *wp) { (void)wp; return 1; }
static void put16(void *p, u16 v) { memcpy(p, &v, 2); }
int main(void) {
    u8 *wp = calloc(1, 0x100), *ag = calloc(1, 0x1600), *og = calloc(1, 0x40);
    float *output = calloc(512, sizeof(float));
    AUDG = (u64)ag; OUTG = (u64)og; u64 out = (u64)output; memcpy(og+0x28, &out, 8);
    RIST.ver = MAGIC; RIST.mallocfn = (u64)malloc; RIST.target = 52; RIST.gain = 1.0f/32768;
    put16(wp+0x34, 52); put16(wp+0x78, 2); put16(wp+8, 0); put16(wp+10, 1);
    RIST.target=0xffff; put16(wp+0x34,0xffff); ri_gen(wp);
    assert(!RIST.ring && RIST.allocs==0 && RIST.calls==0); /* never capture unassigned SFX */
    RIST.target=52;
    put16(wp+0x34,53); ri_gen(wp); assert(!RIST.ring && RIST.allocs==0 && RIST.calls==0);
    put16(wp+0x34,52); ri_gen(wp); assert(RIST.ring && RIST.allocs == 1);
    s16 *pcm = (s16 *)(RIST.ring + BLK);
    for (unsigned i=0;i<256;i++) { pcm[2*i]=12000; pcm[2*i+1]=-6000; }
    RIST.wpos=256; *(u32 *)(ag+0x1548)=1;
    ri_gen(wp); assert(RIST.rpos==256 && RIST.hits==1);
    assert(fabsf(output[0]-12000.0f/32768)<0.00001f);
    assert(fabsf(output[256]+6000.0f/32768)<0.00001f);
    ri_gen(wp); assert(RIST.rpos==256);
    u8 other[256]={0};
    put16(other+0x34,52); put16(other+0x78,1);
    output[0]=42; ri_gen(other); assert(output[0]==42);
    put16(other+0x78,2); put16(other+10,1);
    ri_gen(other); assert(output[0]==0 && RIST.rpos==256);
    ri_gen(wp); assert(output[0]>0 && RIST.rpos==256);
    *(u32 *)(ag+0x1548)=2; ri_gen(wp); assert(output[0]==0 && output[256]==0 && RIST.under==1);
    output[0]=42; put16(wp+0x34, 53); ri_gen(wp); assert(output[0]==42);
    put16(wp+0x34,52); RIST.wpos=512; RIST.flushreq++; *(u32 *)(ag+0x1548)=3;
    ri_gen(wp); assert(RIST.rpos==512 && output[0]==0);
    *(u32 *)(ag+0x1548)=4; ri_gen(other); assert(RIST.voice==(u64)wp);
    *(u32 *)(ag+0x1548)=5; ri_gen(other); assert(RIST.voice==(u64)other);
#ifdef WAVE_NATIVE_BENCH
    for (unsigned i=0;i<NFR;i++) { pcm[2*i]=12000; pcm[2*i+1]=-6000; }
    struct timespec begin,end;
    unsigned loops=1000000;
    put16(wp+0x34,53);
    clock_gettime(CLOCK_MONOTONIC,&begin);
    for (unsigned i=0;i<loops;i++) ri_gen(wp);
    clock_gettime(CLOCK_MONOTONIC,&end);
    double foreign=(end.tv_sec-begin.tv_sec)*1e9+end.tv_nsec-begin.tv_nsec;
    put16(wp+0x34,52);
    clock_gettime(CLOCK_MONOTONIC,&begin);
    for (unsigned i=0;i<loops;i++) { RIST.wpos=RIST.rpos+256; (*(u32 *)(ag+0x1548))++; ri_gen(wp); }
    clock_gettime(CLOCK_MONOTONIC,&end);
    double target=(end.tv_sec-begin.tv_sec)*1e9+end.tv_nsec-begin.tv_nsec;
    printf("HOST benchmark: foreign %.1f ns/call; target stereo %.1f ns/block (1000000 iterations; mock original)\n",foreign/loops,target/loops);
#endif
    free((void *)RIST.ring); free(output); free(wp); free(ag); free(og);
    puts("PASS: native mixer allocation, stereo, shared tick, underrun, station isolation, voice handoff, flush");
}
