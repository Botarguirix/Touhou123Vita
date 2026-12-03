/* Sonda de PC: imprime tamaños de tiles de escenario y la acción 0 de Reimu. */
#include "../src/res/pattern.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc,char**argv){
 T123Resources b; if(t123_resources_open(&b,argv[1])){puts("no dat");return 1;}
 const char*st=argc>2?argv[2]:"bg00";
 for(int i=0;i<40;i++){char p[128];snprintf(p,sizeof p,"data/background/%s/0000_%02d.cv2",st,i);
  unsigned char*d;size_t n;if(t123_resource_read(&b,p,&d,&n)==0){printf("%s bpp%d %ux%u\n",p,d[0],d[1]|d[2]<<8,d[5]|d[6]<<8);free(d);}}
 for(unsigned i=0;i<b.dat[2].count;i++) if(strstr(b.dat[2].entries[i].name,st)) printf("A %s %u\n",b.dat[2].entries[i].name,b.dat[2].entries[i].size);
 T123Pattern p; if(t123_resource_pattern(&b,"data/character/reimu/reimu.pat",&p)){puts("nopat");return 1;}
 const T123Move*m=t123_pattern_move(&p,0,0);
 printf("idle poses %u loop %u\n",m->sequence.count,m->sequence.loop);
 for(unsigned i=0;i<m->sequence.count;i++){T123Pose*f=&m->poses[i];printf(" img %u %s dur %u t(%d,%d,%d,%d) o(%d,%d) flags %x\n",f->image,p.images[f->image],f->duration,f->tx,f->ty,f->tw,f->th,f->ox,f->oy,f->flags);}
 int c=0;for(unsigned i=0;i<b.dat[2].count&&c<15;i++) if(strstr(b.dat[2].entries[i].name,"se/")){printf("%s %u\n",b.dat[2].entries[i].name,b.dat[2].entries[i].size);c++;}
 return 0;}
