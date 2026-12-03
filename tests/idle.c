#include <stdio.h>
#include "../src/engine.c"
#include "../src/sb_api.h"
int main(int argc,char**argv){
  const sb_api_t *e=&sb_api_0; e->init();
  if(argc>1) e->threads_start();
  int16_t b[64*2*4];
  for(int s=0;s<8;s++){ double sum=0; int mx=0;
    for(int i=0;i<44100/32;i++){ if(argc>1)e->chunk_begin(); e->render(b); if(argc>1)e->chunk_end(); for(int j=0;j<64;j++){int v=b[j]; sum+=(double)v*v; if(v<0)v=-v; if(v>mx)mx=v;} }
    printf("sec %d rms %.0f max %d\n",s,__builtin_sqrt(sum/(44100.0/32*64)),mx); fflush(stdout);}
}
