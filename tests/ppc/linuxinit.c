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
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <net/if.h>
#include <net/route.h>
#include <poll.h>
static unsigned char buf[65536];
static void chk(const char*w,int ok){printf("%s: %s\n",w,ok?"ok":"FAILED");fflush(stdout);}
static void cat(const char*f){FILE*h=fopen(f,"r");if(!h){printf("no %s\n",f);return;}int n;while((n=fread(buf,1,4096,h))>0)fwrite(buf,1,n,stdout);fclose(h);fflush(stdout);}
static double work(int s,int n){double x=s,y=1;float f=0;for(int i=1;i<n;i++){x=x*1.0000001+1.0/i;y=y*0.9999+sin(x);f+=(float)y*0.5f;if(f>1e9f)f=0;}return x+y+f;}
static unsigned mix(unsigned h){for(int i=0;i<65536;i++)h=h*31+buf[i];return h;}
/* 3 MB there and back through eth0, if something on the host's port 7007 echoes it (python3 echo.py). */
static void net(void){
 int s=socket(AF_INET,SOCK_STREAM,0);struct ifreq r;struct sockaddr_in*q=(void*)&r.ifr_addr;memset(&r,0,sizeof r);strcpy(r.ifr_name,"eth0");
 q->sin_family=AF_INET;inet_aton("10.0.2.15",&q->sin_addr);if(ioctl(s,SIOCSIFADDR,&r)){printf("no network card\n");return;}
 inet_aton("255.255.255.0",&q->sin_addr);ioctl(s,SIOCSIFNETMASK,&r);ioctl(s,SIOCGIFFLAGS,&r);r.ifr_flags|=IFF_UP|IFF_RUNNING;ioctl(s,SIOCSIFFLAGS,&r);sleep(3);
 struct sockaddr_in h;memset(&h,0,sizeof h);h.sin_family=AF_INET;h.sin_port=htons(7007);inet_aton("10.0.2.2",&h.sin_addr);
 if(connect(s,(void*)&h,sizeof h)){printf("nothing echoes on port 7007\n");return;}
 enum{N=3000000};int out=0,in=0,bad=0;fcntl(s,F_SETFL,O_NONBLOCK);struct timeval a,b;gettimeofday(&a,0);
 while(in<N){struct pollfd p={s,(short)(POLLIN|(out<N?POLLOUT:0)),0};if(poll(&p,1,20000)<=0)break;
  if(p.revents&POLLOUT){int n=N-out<8192?N-out:8192;for(int i=0;i<n;i++)buf[i]=(unsigned char)((out+i)*2654435761u>>13);n=write(s,buf,n);if(n>0)out+=n;}
  if(p.revents&(POLLIN|POLLHUP)){int n=read(s,buf,65536);if(n==0)break;for(int i=0;i<n;i++)if(buf[i]!=(unsigned char)((in+i)*2654435761u>>13))bad++;if(n>0)in+=n;}}
 gettimeofday(&b,0);printf("network: %d sent, %d back, %d wrong, %ld ms\n",out,in,bad,(long)((b.tv_sec-a.tv_sec)*1000+(b.tv_usec-a.tv_usec)/1000));chk("network there and back",in==N&&!bad);close(s);
}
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
 net();
 struct timeval a,b;gettimeofday(&a,0);sleep(2);gettimeofday(&b,0);printf("sleep(2) took %ld ms\n",(long)((b.tv_sec-a.tv_sec)*1000+(b.tv_usec-a.tv_usec)/1000));
 cat("/proc/interrupts");printf("==== all done\n");fflush(stdout);sync();sleep(1);reboot(RB_AUTOBOOT);for(;;)pause();}
