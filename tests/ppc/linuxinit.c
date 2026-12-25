#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <math.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <sys/mount.h>
#include <sys/mman.h>
#include <sys/reboot.h>
#include <sys/ioctl.h>
#include <sys/time.h>
static unsigned char buf[65536];
static void chk(const char*w,int ok){printf("%s: %s\n",w,ok?"ok":"FAILED");fflush(stdout);}
static void cat(const char*f){FILE*h=fopen(f,"r");if(!h){printf("no %s\n",f);return;}int n;while((n=fread(buf,1,4096,h))>0)fwrite(buf,1,n,stdout);fclose(h);fflush(stdout);}
static double work(int s,int n){double x=s,y=1;float f=0;for(int i=1;i<n;i++){x=x*1.0000001+1.0/i;y=y*0.9999+sin(x);f+=(float)y*0.5f;if(f>1e9f)f=0;}return x+y+f;}
static unsigned mix(unsigned h){for(int i=0;i<65536;i++)h=h*31+buf[i];return h;}
int main(void){
 mkdir("/proc",0755);mkdir("/tmp",0755);mount("none","/proc","proc",0,0);mount("none","/dev","devtmpfs",0,0);mount("none","/tmp","tmpfs",0,0);
 printf("\n==== init running\n");cat("/proc/cpuinfo");cat("/proc/interrupts");
 double w=work(7,100000);printf("%.17g (expect 1st same as qemu)\n",w);int bad=0,st;
 for(int i=0;i<6;i++)if(!fork()){for(int k=0;k<4;k++){double q=work(7,100000);if(memcmp(&q,&w,8))_exit(1);}_exit(0);}
 for(int i=0;i<6;i++){st=0;wait(&st);if(st)bad++;}chk("floating point in 6 processes",!bad);
 bad=0;for(int i=0;i<300;i++){int p=fork();if(!p){buf[i]=i;mix(i);_exit(buf[i]!=(unsigned char)i);}st=0;waitpid(p,&st,0);if(st)bad++;}chk("300 forks with copy on write",!bad);
 {size_t n=48<<20;unsigned*m=mmap(0,n,3,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);bad=m==MAP_FAILED;if(!bad){for(unsigned i=0;i<n/4;i+=257)m[i]=i*2654435761u;for(unsigned i=0;i<n/4;i+=257)if(m[i]!=i*2654435761u)bad++;}chk("48 MB of memory",!bad);}
 int fd=open("/dev/sda",O_RDWR);if(fd<0)printf("no disc\n");else{bad=0;unsigned s=1;for(int b=0;b<64;b++){for(int i=0;i<16384;i++){s=s*1103515245+12345;((unsigned*)buf)[i]=s;}if(write(fd,buf,65536)!=65536)bad++;}
  fsync(fd);close(fd);int d=open("/proc/sys/vm/drop_caches",1);write(d,"3",1);close(d);fd=open("/dev/sda",0);s=1;for(int b=0;b<64;b++){if(read(fd,buf,65536)!=65536)bad++;for(int i=0;i<16384;i++){s=s*1103515245+12345;if(((unsigned*)buf)[i]!=s)bad++;}}chk("4 MB written to the disc and read back",!bad);close(fd);}
 fd=open("/dev/sr0",0);if(fd<0)printf("no CD\n");else{unsigned h=0;long n=0,k;while((k=read(fd,buf,65536))>0){n+=k;for(int i=0;i<k;i++)h=h*31+buf[i];}printf("CD: %ld bytes, sum %08x\n",n,h);}
 cat("/proc/fb");cat("/proc/bus/input/devices");
 struct timeval a,b;gettimeofday(&a,0);sleep(2);gettimeofday(&b,0);printf("sleep(2) took %ld ms\n",(b.tv_sec-a.tv_sec)*1000+(b.tv_usec-a.tv_usec)/1000);
 cat("/proc/interrupts");printf("==== all done\n");fflush(stdout);sync();sleep(1);reboot(RB_AUTOBOOT);for(;;)pause();}
