// luksui — UI de desbloqueio LUKS no boot (DRM/KMS + touch evdev).
// Apresentacao por DOUBLE-BUFFER + PAGE_FLIP (no sprd_drm/JD9365 o SETCRTC
// sozinho NAO manda o frame pro painel; o page-flip dispara a transferencia).
// Uso no boot:  PASS=$(luksui --log /run/luks.log) ; printf %s "$PASS" | cryptsetup open ...
//   --log F / --touch D / --timeout N / --bad
//   --selftest : render 1 frame -> /data/local/tmp/luksui_self.ppm
//   --nodrm    : sem tomar a tela (Android ligado); toque real -> stderr + PPM
#include "ui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <poll.h>
#include <errno.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <linux/input.h>
#include <drm/drm.h>
#include <drm/drm_mode.h>

extern int g_pressed;
#define FLIP_EVENT 0x1

/* ---------------- DRM ---------------- */
typedef struct { uint32_t fb_id,handle; uint32_t *px; uint32_t pitch; size_t size; } Buf;
typedef struct { int fd; uint32_t conn,crtc,w,h; struct drm_mode_modeinfo mode; Buf b[2]; int cur; } Drm;

static int mkbuf(int fd,Buf*b,uint32_t w,uint32_t h){
    struct drm_mode_create_dumb cd; memset(&cd,0,sizeof cd); cd.width=w; cd.height=h; cd.bpp=32;
    if(ioctl(fd,DRM_IOCTL_MODE_CREATE_DUMB,&cd)){perror("dumb");return -1;}
    b->handle=cd.handle; b->pitch=cd.pitch; b->size=cd.size;
    struct drm_mode_fb_cmd f; memset(&f,0,sizeof f); f.width=w;f.height=h;f.bpp=32;f.depth=24;f.pitch=cd.pitch;f.handle=cd.handle;
    if(ioctl(fd,DRM_IOCTL_MODE_ADDFB,&f)){perror("addfb");return -1;} b->fb_id=f.fb_id;
    struct drm_mode_map_dumb m; memset(&m,0,sizeof m); m.handle=cd.handle;
    if(ioctl(fd,DRM_IOCTL_MODE_MAP_DUMB,&m)){perror("mapdumb");return -1;}
    b->px=mmap(0,cd.size,PROT_READ|PROT_WRITE,MAP_SHARED,fd,m.offset);
    if(b->px==MAP_FAILED){perror("mmap");b->px=0;return -1;}
    return 0;
}
static int drm_try(Drm*d){
    memset(d,0,sizeof *d);
    d->fd=open("/dev/dri/card0",O_RDWR|O_CLOEXEC);
    if(d->fd<0) return -1;
    ioctl(d->fd,DRM_IOCTL_SET_MASTER,0);
    struct drm_mode_card_res res; memset(&res,0,sizeof res);
    if(ioctl(d->fd,DRM_IOCTL_MODE_GETRESOURCES,&res)) goto fail;
    uint32_t fb[32],cr[32],co[32],en[32];   // IDs do DRM sao u32
    res.fb_id_ptr=(uint64_t)fb;res.crtc_id_ptr=(uint64_t)cr;res.connector_id_ptr=(uint64_t)co;res.encoder_id_ptr=(uint64_t)en;
    if(res.count_crtcs>32)res.count_crtcs=32; if(res.count_connectors>32)res.count_connectors=32;
    if(res.count_fbs>32)res.count_fbs=32; if(res.count_encoders>32)res.count_encoders=32;
    if(ioctl(d->fd,DRM_IOCTL_MODE_GETRESOURCES,&res)) goto fail;
    int found=0;
    for(uint32_t i=0;i<res.count_connectors && !found;i++){
        struct drm_mode_get_connector c; memset(&c,0,sizeof c); c.connector_id=co[i];
        if(ioctl(d->fd,DRM_IOCTL_MODE_GETCONNECTOR,&c)) continue;
        if(c.connection!=1||c.count_modes==0) continue;
        struct drm_mode_modeinfo modes[32]; uint32_t enc[16];
        if(c.count_modes>32)c.count_modes=32; if(c.count_encoders>16)c.count_encoders=16;
        c.modes_ptr=(uint64_t)modes; c.encoders_ptr=(uint64_t)enc; c.props_ptr=0;c.prop_values_ptr=0;c.count_props=0;
        if(ioctl(d->fd,DRM_IOCTL_MODE_GETCONNECTOR,&c)) continue;
        d->mode=modes[0]; d->conn=c.connector_id;
        if(c.encoder_id){ struct drm_mode_get_encoder e; memset(&e,0,sizeof e); e.encoder_id=c.encoder_id;
            if(ioctl(d->fd,DRM_IOCTL_MODE_GETENCODER,&e)==0) d->crtc=e.crtc_id; }
        if(!d->crtc && res.count_crtcs) d->crtc=cr[0];
        found=1;
    }
    if(!found){ fprintf(stderr,"drm: sem connector\n"); goto fail; }
    d->w=d->mode.hdisplay; d->h=d->mode.vdisplay;
    if(mkbuf(d->fd,&d->b[0],d->w,d->h)||mkbuf(d->fd,&d->b[1],d->w,d->h)) goto fail;
    return 0;
fail:
    if(d->fd>=0){ ioctl(d->fd,DRM_IOCTL_DROP_MASTER,0); close(d->fd); d->fd=-1; }
    return -1;
}
static int drm_open_retry(Drm*d,int wait_ms){
    for(int t=0;;t+=200){ if(drm_try(d)==0) return 0; if(t>=wait_ms) return -1;
        struct timespec ts={0,200*1000*1000}; nanosleep(&ts,0); }
}
static int drm_setcrtc(Drm*d,uint32_t fbid){
    struct drm_mode_crtc sc; memset(&sc,0,sizeof sc); sc.crtc_id=d->crtc; sc.fb_id=fbid;
    sc.count_connectors=1; sc.set_connectors_ptr=(uint64_t)&d->conn; sc.mode=d->mode; sc.mode_valid=1;
    return ioctl(d->fd,DRM_IOCTL_MODE_SETCRTC,&sc);
}
// faz flip pro buffer dado e espera o evento de conclusao (ate ~300ms)
static int drm_flip_wait(Drm*d,uint32_t fbid){
    struct drm_mode_crtc_page_flip pf; memset(&pf,0,sizeof pf); pf.crtc_id=d->crtc; pf.fb_id=fbid; pf.flags=FLIP_EVENT;
    if(ioctl(d->fd,DRM_IOCTL_MODE_PAGE_FLIP,&pf)) return -1;
    struct pollfd p={d->fd,POLLIN,0};
    if(poll(&p,1,300)>0 && (p.revents&POLLIN)){ char buf[256]; read(d->fd,buf,sizeof buf); }
    return 0;
}
static void drm_close(Drm*d){
    for(int i=0;i<2;i++) if(d->b[i].px && d->b[i].px!=MAP_FAILED) munmap(d->b[i].px,d->b[i].size);
    if(d->fd>=0){ ioctl(d->fd,DRM_IOCTL_DROP_MASTER,0); close(d->fd); }
}

/* ---------------- backlight ---------------- */
static void backlight_on(void){
    FILE*f=fopen("/sys/class/backlight/sprd_backlight/max_brightness","r"); int mx=2048;
    if(f){ if(fscanf(f,"%d",&mx)!=1)mx=2048; fclose(f);} if(mx<=0)mx=2048;
    f=fopen("/sys/class/backlight/sprd_backlight/brightness","w"); if(f){ fprintf(f,"%d\n",mx*3/4); fclose(f);}
}

/* ---------------- touch ---------------- */
static int bit(const unsigned long*a,int b){ return (a[b/(8*sizeof(long))]>>(b%(8*sizeof(long))))&1; }
static int touch_try(const char*force){
    if(force){ int fd=open(force,O_RDONLY|O_NONBLOCK|O_CLOEXEC); if(fd>=0) return fd; }
    for(int i=0;i<24;i++){ char p[32]; snprintf(p,sizeof p,"/dev/input/event%d",i);
        int fd=open(p,O_RDONLY|O_NONBLOCK|O_CLOEXEC); if(fd<0) continue;
        unsigned long ab[(ABS_MAX/(8*sizeof(long)))+1]; memset(ab,0,sizeof ab);
        if(ioctl(fd,EVIOCGBIT(EV_ABS,sizeof ab),ab)>=0 && bit(ab,ABS_MT_POSITION_X)) return fd;
        close(fd);
    }
    return -1;
}
static int touch_open_retry(const char*force,int wait_ms){
    for(int t=0;;t+=200){ int fd=touch_try(force); if(fd>=0) return fd; if(t>=wait_ms) return -1;
        struct timespec ts={0,200*1000*1000}; nanosleep(&ts,0); }
}

/* ---------------- log a partir de arquivo ---------------- */
static void load_log(const char*path){
    ui_log_clear();
    if(!path){ ui_log_add("WAIT","waiting for passphrase..."); return; }
    FILE*f=fopen(path,"r"); if(!f){ ui_log_add("WAIT","waiting for passphrase..."); return; }
    char line[256];
    while(fgets(line,sizeof line,f)){
        char*nl=strchr(line,'\n'); if(nl)*nl=0; if(!line[0]) continue;
        char*bar=strchr(line,'|');
        if(bar){ *bar=0; ui_log_add(line,bar+1); } else ui_log_add("INFO",line);
    }
    fclose(f);
}
static void dump_ppm(const char*path,const uint32_t*px,int W,int H){
    FILE*f=fopen(path,"wb"); if(!f) return; fprintf(f,"P6\n%d %d\n255\n",W,H);
    for(int i=0;i<W*H;i++){uint32_t p=px[i];unsigned char c[3]={(p>>16)&255,(p>>8)&255,p&255};fwrite(c,1,3,f);} fclose(f);
}
static long now_ms(void){ struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return t.tv_sec*1000+t.tv_nsec/1000000; }

int main(int argc,char**argv){
    const char*logpath=0,*touchdev=0; int selftest=0,bad=0,timeout_s=0,nodrm=0;
    for(int i=1;i<argc;i++){
        if(!strcmp(argv[i],"--log")&&i+1<argc) logpath=argv[++i];
        else if(!strcmp(argv[i],"--touch")&&i+1<argc) touchdev=argv[++i];
        else if(!strcmp(argv[i],"--timeout")&&i+1<argc) timeout_s=atoi(argv[++i]);
        else if(!strcmp(argv[i],"--selftest")) selftest=1;
        else if(!strcmp(argv[i],"--nodrm")) nodrm=1;
        else if(!strcmp(argv[i],"--bad")) bad=1;
    }
    char pw[256]; int pwlen=0, layer=0, cursor=1;

    if(selftest){
        int W=720,H=1600; uint32_t*buf=malloc((size_t)W*H*4); FB fb={W,H,W,buf};
        load_log(logpath); ui_render(&fb,0,8,bad,1);
        dump_ppm("/data/local/tmp/luksui_self.ppm",buf,W,H);
        fprintf(stderr,"selftest ok\n"); return 0;
    }

    int W,H; Drm d; uint32_t*nodrmbuf=0;
    if(nodrm){ W=720;H=1600; nodrmbuf=malloc((size_t)W*H*4); }
    else {
        if(drm_open_retry(&d,4000)){ fprintf(stderr,"DRM indisponivel\n"); return 2; }
        W=d.w; H=d.h;
    }
    int tfd=touch_open_retry(touchdev, nodrm?500:3000);
    fprintf(stderr,"touch fd=%d (%dx%d)\n",tfd,W,H);
    load_log(logpath);

    // render inicial + modeset + primeiro flip (sem flip nada aparece neste painel)
    if(!nodrm){
        FB fb0={W,H,(int)(d.b[0].pitch/4),d.b[0].px};
        ui_render(&fb0,layer,pwlen,bad,cursor);
        drm_setcrtc(&d,d.b[0].fb_id);   // fixa o modo
        backlight_on();
        d.cur=0;                        // b[0] e o "front" atual
    }
    // ---- multitouch protocolo B: 1 contato por slot; registra no LIFT de cada contato
    // (BTN_TOUCH so zera quando TODOS levantam, entao dois dedos sobrepostos juntavam tudo
    //  numa tecla so; com slot+tracking_id cada dedo que levanta vira uma tecla). ----
    enum { NSLOT=10 };
    struct { int x,y,id; } sl[NSLOT];
    for(int i=0;i<NSLOT;i++){ sl[i].x=-1; sl[i].y=-1; sl[i].id=-1; }
    int cur=0, rel[NSLOT], nrel=0;
    if(tfd>=0){                                   // seed: contatos ja ativos ao abrir
        int32_t v[NSLOT+1];
        v[0]=ABS_MT_TRACKING_ID; if(ioctl(tfd,EVIOCGMTSLOTS(sizeof v),v)>=0) for(int i=0;i<NSLOT;i++) sl[i].id=v[i+1];
        v[0]=ABS_MT_POSITION_X;  if(ioctl(tfd,EVIOCGMTSLOTS(sizeof v),v)>=0) for(int i=0;i<NSLOT;i++) sl[i].x=v[i+1];
        v[0]=ABS_MT_POSITION_Y;  if(ioctl(tfd,EVIOCGMTSLOTS(sizeof v),v)>=0) for(int i=0;i<NSLOT;i++) sl[i].y=v[i+1];
    }
    long t0=now_ms(), last_blink=t0, last_log=t0;
    int finish=0,dirty=1;

    for(;;){
        if(timeout_s>0 && now_ms()-t0 >= (long)timeout_s*1000){ if(!nodrm) drm_close(&d); return 10; }

        if(dirty){
            if(nodrm){ FB fb={W,H,W,nodrmbuf}; ui_render(&fb,layer,pwlen,bad,cursor);
                       if(g_pressed>=0) dump_ppm("/data/local/tmp/luksui_nodrm.ppm",nodrmbuf,W,H); }
            else { int back=d.cur^1; FB fb={W,H,(int)(d.b[back].pitch/4),d.b[back].px};
                   ui_render(&fb,layer,pwlen,bad,cursor);
                   drm_flip_wait(&d,d.b[back].fb_id);     // <-- dispara o frame no painel
                   d.cur=back; }
            dirty=0;
        }

        if(tfd<0){ tfd=touch_try(touchdev); if(tfd>=0){ for(int i=0;i<NSLOT;i++) sl[i].id=-1; cur=0; } }

        struct pollfd pfd={ tfd, POLLIN, 0 };
        poll(&pfd, tfd>=0?1:0, 200);
        long t=now_ms();
        if(t-last_blink>=500){ cursor=!cursor; last_blink=t; dirty=1; }
        if(logpath && t-last_log>=400){ load_log(logpath); last_log=t; dirty=1; }

        if(tfd>=0 && (pfd.revents&(POLLERR|POLLHUP|POLLNVAL))){ close(tfd); tfd=-1; }
        else if(tfd>=0 && (pfd.revents&POLLIN)){
            struct input_event e; ssize_t r;
            while((r=read(tfd,&e,sizeof e))==(ssize_t)sizeof e){
                if(e.type==EV_ABS){
                    if(e.code==ABS_MT_SLOT) cur=(e.value>=0&&e.value<NSLOT)?e.value:0;
                    else if(e.code==ABS_MT_TRACKING_ID){ if(e.value<0){ if(nrel<NSLOT)rel[nrel++]=cur; sl[cur].id=-1; } else sl[cur].id=e.value; }
                    else if(e.code==ABS_MT_POSITION_X) sl[cur].x=e.value;
                    else if(e.code==ABS_MT_POSITION_Y) sl[cur].y=e.value;
                }
                else if(e.type==EV_SYN && e.code==SYN_REPORT){
                    for(int i=0;i<nrel;i++){                 // cada contato que levantou = 1 tecla
                        int s=rel[i], k=ui_hit(sl[s].x,sl[s].y);
                        if(k>=0){
                            int code=g_keys[k].code; bad=0; dirty=1;
                            if(nodrm) fprintf(stderr,"TAP(%d,%d)->'%s' code=%d\n",sl[s].x,sl[s].y,g_keys[k].label,code);
                            if(code==K_SHIFT) layer=(layer==0)?1:0;
                            else if(code==K_SYM) layer=2;
                            else if(code==K_SYM2) layer=3;
                            else if(code==K_ABC) layer=0;
                            else if(code==K_DEL){ if(pwlen>0) pwlen--; }
                            else if(code==K_OK){ if(pwlen>0) finish=1; }
                            else if(pwlen<(int)sizeof(pw)-1){ pw[pwlen++]=(char)code; if(layer==1) layer=0; }
                        }
                    }
                    nrel=0;
                    int pk=-1;                               // feedback: tecla sob algum contato ativo
                    for(int i=0;i<NSLOT;i++) if(sl[i].id>=0){ int k=ui_hit(sl[i].x,sl[i].y); if(k>=0) pk=k; }
                    if(pk!=g_pressed){ g_pressed=pk; dirty=1; }
                }
            }
            if(r==0 || (r<0 && errno!=EAGAIN && errno!=EWOULDBLOCK)){ close(tfd); tfd=-1; }
        }

        if(finish){ write(1,pw,pwlen); memset(pw,0,sizeof pw); if(!nodrm) drm_close(&d); return 0; }
    }
}
