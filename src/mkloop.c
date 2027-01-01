// mkloop — associa <arquivo> a um loop novo (via loop-control), com block size 4096
// e direct_io ligado (necessario p/ cryptsetup sobre arquivo em f2fs). Imprime o /dev.
// uso: mkloop <arquivo>   |   mkloop -d /dev/block/loopN
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>

#define LOOP_SET_FD         0x4C00
#define LOOP_CLR_FD         0x4C01
#define LOOP_SET_BLOCK_SIZE 0x4C09
#define LOOP_SET_DIRECT_IO  0x4C08
#define LOOP_CTL_GET_FREE   0x4C82
#define LOOP_CTL_ADD        0x4C80

int main(int argc,char**argv){
    if(argc>=3 && !strcmp(argv[1],"-d")){
        int lf=open(argv[2],O_RDWR); if(lf<0){perror("open loop");return 1;}
        if(ioctl(lf,LOOP_CLR_FD,0)){perror("CLR_FD");return 1;} close(lf); return 0;
    }
    if(argc<2){ fprintf(stderr,"uso: mkloop <arquivo> | mkloop -d /dev/block/loopN\n"); return 2; }
    int cf=open("/dev/loop-control",O_RDWR);
    if(cf<0){ perror("open loop-control"); return 1; }
    int n=ioctl(cf,LOOP_CTL_GET_FREE); if(n<0){ perror("GET_FREE"); return 1; }
    // O minor NAO e == n neste device, e nos de /dev/block/loopN podem estar
    // desatualizados. Le major:minor REAIS do sysfs e cria um no PROPRIO.
    int mj=7,mn=n; char sp[96]; snprintf(sp,sizeof sp,"/sys/block/loop%d/dev",n);
    for(int t=0;t<50;t++){ FILE*f=fopen(sp,"r"); if(f){ if(fscanf(f,"%d:%d",&mj,&mn)!=2){mj=7;mn=n;} fclose(f); break; }
        struct timespec ts={0,20*1000*1000}; nanosleep(&ts,0); }
    char dev[64]; snprintf(dev,sizeof dev,"/dev/lfloop%d",n);
    unlink(dev);
    if(mknod(dev,S_IFBLK|0600,makedev(mj,mn))){ perror("mknod"); return 1; }
    int ff=open(argv[1],O_RDWR|O_CLOEXEC); if(ff<0){ perror("open arquivo"); return 1; }
    int lf=open(dev,O_RDWR|O_CLOEXEC); if(lf<0){ perror("open loop"); return 1; }
    if(ioctl(lf,LOOP_SET_FD,ff)){ perror("SET_FD"); return 1; }
    ioctl(lf,LOOP_SET_BLOCK_SIZE,4096);   // best-effort
    ioctl(lf,LOOP_SET_DIRECT_IO,1);       // best-effort
    printf("%s\n",dev);
    return 0;
}
