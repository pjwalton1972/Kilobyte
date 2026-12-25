// Runs the iMac without a screen: imactest <frames> [hard disk] [CD]. CON=1 puts its console on the terminal; KERNEL, INITRD and ARGS
// start a kernel; SHOT=file.ppm saves the picture. Needs openbios-ppc and qemu_vga.ndrv (paths below). SLOW=1 interprets.
#include "imac.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <chrono>
static std::vector<uint8_t> rd(const char* p){FILE*f=fopen(p,"rb");std::vector<uint8_t>v;if(!f)return v;int c;while((c=fgetc(f))!=EOF)v.push_back(uint8_t(c));fclose(f);return v;}
int main(int c,char**a){auto b=rd("../../app/src/main/assets/roms/openbios-ppc.elf"),n=rd("../../app/src/main/assets/roms/imac-video.ndrv");IMac m(b.data(),b.size(),n.data(),n.size());
 auto E=[](const char*n){return getenv(n);}; if(E("CON"))m.textConsole=true;if(E("TRACE"))m.traceIo=true;if(E("RAM"))m.setOption(OPT_RAM_MB,atoi(E("RAM")));if(E("BOOTCD"))m.setOption(OPT_BOOT_CD,1);
 if(getenv("SLOW"))m.cpu.quick=false; std::string e;if(c>2&&*a[2])printf("hd %d\n",m.attachHardDiskFile(a[2]));if(c>3&&*a[3])printf("cd %d %s\n",m.attachCdFile(a[3],e),e.c_str());if(E("KERNEL"))m.setKernel(rd(E("KERNEL")),rd(E("INITRD")),E("ARGS")?E("ARGS"):"");m.reset();
 std::vector<uint32_t>px(1920*1200);int16_t au[4096];int N=atoi(a[1]),at=E("AT")?atoi(E("AT")):-1;auto t=std::chrono::steady_clock::now();
 for(int f=0;f<N;f++){if(f==at)m.typeForTest(E("TYPE"));m.runFrame(px.data(),au,4096);while(!m.serial.toHost.empty()){putchar(m.serial.toHost.front());m.serial.toHost.pop_front();}fflush(stdout);}
 double s=std::chrono::duration<double>(std::chrono::steady_clock::now()-t).count();
 printf("\n[%.1fs in %.1fs; pc %08x msr %x illegal %08x@%08x srr0 %x dar %x %dx%d]\n",N/60.0,s,m.cpu.pc,m.cpu.msr,m.cpu.illegalOp,m.cpu.illegalAt,m.cpu.srr0,m.cpu.dar,m.width(),m.height());
 if(E("SHOT")){FILE*f=fopen(E("SHOT"),"wb");int w=m.width(),h=m.height();fprintf(f,"P6 %d %d 255\n",w,h);for(int i=0;i<w*h;i++){uint8_t q[3]={uint8_t(px[i]>>16),uint8_t(px[i]>>8),uint8_t(px[i])};fwrite(q,1,3,f);}fclose(f);}}
