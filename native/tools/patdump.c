/* vuelca las secuencias 0..n de una acción de un PAT: patdump dat personaje accion */
#include "../src/res/pattern.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc,char**argv){
 T123Resources b; if(t123_resources_open(&b,argv[1])){puts("no dat");return 1;}
 char path[160]; snprintf(path,sizeof path,"data/character/%s/%s.pat",argv[2],argv[2]);
 T123Pattern p; if(t123_resource_pattern(&b,path,&p)){puts("nopat");return 1;}
 int act=atoi(argv[3]);
 for(unsigned s=0;s<6;s++){const T123Move*m=t123_pattern_move(&p,act,s); if(!m)break;
  printf("seq %u poses %u loop %u\n",s,m->sequence.count,m->sequence.loop);
  for(unsigned i=0;i<m->sequence.count;i++){T123Pose*f=&m->poses[i];printf(" %u dur %u flags %x atk %u dmg %u hs %u\n",i,f->duration,f->flags,f->attack_count,f->damage,f->hit_stop);}}
 return 0;}
