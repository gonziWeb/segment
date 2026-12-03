#include <stdio.h>
#include <time.h>
#include "../src/engine.c"
#include "../src/sb_api.h"
int main(void){ const sb_api_t *e=&sb_api_0; e->init(); int16_t b[CTL*2];
 struct timespec a,z; clock_gettime(CLOCK_MONOTONIC,&a);
 int N=44100*20/CTL; for(int i=0;i<N;i++) e->render(b);
 clock_gettime(CLOCK_MONOTONIC,&z); double w=(z.tv_sec-a.tv_sec)+(z.tv_nsec-a.tv_nsec)*1e-9;
 printf("0.3 idle: 20 s in %.3f s = %.1f%% of realtime\n",w,w/20*100); }
