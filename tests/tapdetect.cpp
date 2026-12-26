// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// tapdetect: which computer .TAP files open on, for made-up and damaged Spectrum tapes and any FILES given.
//   g++ -O2 -std=c++20 -I$C -I$C/core -I../desktop/src -I<SDL3>/include tapdetect.cpp ../desktop/src/detect.cpp and the core sources
#include "../desktop/src/detect.h"
#include <cstdio>
#include <map>
#include <random>
#include <string>
using B=std::vector<uint8_t>;
static void blk(B&o,uint8_t flag,const B&d){size_t n=d.size()+2;o.push_back(n&255);o.push_back(n>>8);uint8_t x=flag;o.push_back(flag);for(auto b:d){o.push_back(b);x^=b;}o.push_back(x);}
int main(int c,char**v){
  std::mt19937 r(1);
  for(int kb:{6,16,48})for(const char*hint:{"spectrum","c64","altair"}){std::map<std::string,int>m;for(int t=0;t<500;t++){B o;auto game=[&](size_t n){B h(17);h[0]=3;h[11]=n&255;h[12]=n>>8;for(int i=1;i<11;i++)h[i]='A'+i;blk(o,0,h);B d(n);for(auto&b:d){uint32_t q=r();b=q%3?uint8_t(q>>8):uint8_t((q>>8)&(q>>16));}blk(o,255,d);};game(300);game(6912);if(kb>6)game(kb*1000-7000);m[detectFamily("tap",o,hint)]++;}
   printf("%2dK Spectrum tape, %s selected:",kb,hint);for(auto&x:m)printf(" %s %.0f%%",x.first.c_str(),x.second/5.0);puts("");}
  {std::map<std::string,int>m;for(int t=0;t<3000;t++){B o(48000);for(auto&b:o){uint32_t q=r();b=q%3?uint8_t(q>>8):uint8_t((q>>8)&(q>>16));}if(t&1)o[0]=19,o[1]=o[2]=0;m[detectFamily("tap",o,"spectrum")]++;}printf("3000 damaged tapes, spectrum selected:");for(auto&x:m)printf(" %s %d",x.first.c_str(),x.second);puts("");}
  for(int i=1;i<c;i++){FILE*f=fopen(v[i],"rb");B d;int ch;while((ch=fgetc(f))!=EOF)d.push_back(ch);fclose(f);std::string n=v[i];printf("%-60s none %s | spectrum %s | altair %s\n",n.substr(n.rfind('/')+1).substr(0,58).c_str(),detectFamily("tap",d,""),detectFamily("tap",d,"spectrum"),detectFamily("tap",d,"altair"));}
}
