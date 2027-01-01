// Le toques do touchscreen (evdev protocolo B). Imprime DOWN/UP com x,y.
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <linux/input.h>
int main(int argc,char**argv){
  const char*dev=argc>1?argv[1]:"/dev/input/event2";
  int fd=open(dev,O_RDONLY);
  if(fd<0){perror("open");return 1;}
  int x=-1,y=-1,down=0,tid=-2;
  struct input_event e;
  fprintf(stderr,"lendo %s (Ctrl-C p/ sair). toque na tela...\n",dev);
  while(read(fd,&e,sizeof e)==sizeof e){
    if(e.type==EV_ABS){
      if(e.code==ABS_MT_POSITION_X) x=e.value;
      else if(e.code==ABS_MT_POSITION_Y) y=e.value;
      else if(e.code==ABS_MT_TRACKING_ID) tid=e.value;
    } else if(e.type==EV_KEY && e.code==BTN_TOUCH){
      if(e.value==1){down=1;}
      else if(e.value==0){ printf("UP   x=%d y=%d\n",x,y); fflush(stdout); down=0; }
    } else if(e.type==EV_SYN && e.code==SYN_REPORT){
      if(down && x>=0 && y>=0){ printf("DOWN x=%d y=%d\n",x,y); fflush(stdout); }
      if(tid==-1){ printf("UP(id) x=%d y=%d\n",x,y); fflush(stdout); tid=-2; }
    }
  }
  return 0;
}
