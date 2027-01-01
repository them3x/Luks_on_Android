#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <string.h>
#include <linux/input.h>
#include <sys/time.h>
int main(int argc,char**argv){
    int fd=open(argv[1],O_WRONLY); if(fd<0) return 1;
    for(int i=2;i+2<argc;i+=3){
        struct input_event e; memset(&e,0,sizeof e); gettimeofday(&e.time,0);
        e.type=(unsigned short)strtol(argv[i],0,10);
        e.code=(unsigned short)strtol(argv[i+1],0,10);
        e.value=(int)strtol(argv[i+2],0,10);
        if(write(fd,&e,sizeof e)!=sizeof e) return 2;
    }
    return 0;
}
