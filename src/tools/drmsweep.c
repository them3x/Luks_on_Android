// drmsweep — descobre QUAL metodo de apresentacao realmente mostra no painel.
// 4 metodos, ~4s cada, cor solida. Loga em /metadata/sweep.txt.
//   VERMELHO : legacy SETCRTC (como o luksui faz hoje)
//   VERDE    : SETCRTC + PAGE_FLIP em 2 buffers (espera evento de flip)
//   AZUL     : atomic commit ALLOW_MODESET (primary c/ rects + overlays desligados)
//   BRANCO   : desliga CRTC, 500ms, reativa via atomic + backlight (testa handoff)
// Salva dmesg no fim. Somente diagnostico; nao cifra nada.
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <errno.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <drm/drm.h>
#include <drm/drm_mode.h>

#define OT_CRTC 0xcccccccc
#define OT_CONN 0xc0c0c0c0
#define OT_PLANE 0xeeeeeeee
#define FLIP_EVENT 0x1
#define ATOMIC_ALLOW_MODESET 0x0400

static int fd;
static FILE*L;
static void lg(const char*fmt,...){ va_list a; va_start(a,fmt); vfprintf(L,fmt,a); va_end(a); fputc('\n',L); fflush(L); fsync(fileno(L)); }
static void msleep(int ms){ struct timespec t={ms/1000,(ms%1000)*1000000L}; nanosleep(&t,0); }

/* ---- props ---- */
static uint32_t prop_id(uint32_t obj,uint32_t type,const char*name){
    struct drm_mode_obj_get_properties op; memset(&op,0,sizeof op); op.obj_id=obj; op.obj_type=type;
    if(ioctl(fd,DRM_IOCTL_MODE_OBJ_GETPROPERTIES,&op)) return 0;
    uint32_t pr[128]; uint64_t vl[128]; if(op.count_props>128)op.count_props=128;
    op.props_ptr=(uint64_t)pr; op.prop_values_ptr=(uint64_t)vl;
    if(ioctl(fd,DRM_IOCTL_MODE_OBJ_GETPROPERTIES,&op)) return 0;
    for(uint32_t i=0;i<op.count_props;i++){ struct drm_mode_get_property gp; memset(&gp,0,sizeof gp); gp.prop_id=pr[i];
        if(ioctl(fd,DRM_IOCTL_MODE_GETPROPERTY,&gp)) continue; if(!strcmp(gp.name,name)) return pr[i]; }
    return 0;
}
/* ---- atomic builder ---- */
static uint32_t ao[8],anp[8]; static int anobj; static uint32_t pid_[128]; static uint64_t pv_[128]; static int pn;
static void a_reset(){ anobj=0; pn=0; }
static void a_obj(uint32_t id){ ao[anobj]=id; anp[anobj]=0; anobj++; }
static void a_prop(uint32_t p,uint64_t v){ pid_[pn]=p; pv_[pn]=v; pn++; anp[anobj-1]++; }
static int a_commit(uint32_t flags){
    struct drm_mode_atomic a; memset(&a,0,sizeof a); a.flags=flags; a.count_objs=anobj;
    a.objs_ptr=(uint64_t)ao; a.count_props_ptr=(uint64_t)anp; a.props_ptr=(uint64_t)pid_; a.prop_values_ptr=(uint64_t)pv_;
    return ioctl(fd,DRM_IOCTL_MODE_ATOMIC,&a);
}

/* ---- dumb buffer ---- */
typedef struct { uint32_t handle,fb_id,pitch,w,h; size_t size; uint32_t*px; } Buf;
static int mkbuf(Buf*b,uint32_t w,uint32_t h){
    struct drm_mode_create_dumb cd; memset(&cd,0,sizeof cd); cd.width=w; cd.height=h; cd.bpp=32;
    if(ioctl(fd,DRM_IOCTL_MODE_CREATE_DUMB,&cd)) return -1;
    b->handle=cd.handle; b->w=w; b->h=h; b->pitch=cd.pitch; b->size=cd.size;
    struct drm_mode_fb_cmd f; memset(&f,0,sizeof f); f.width=w; f.height=h; f.bpp=32; f.depth=24; f.pitch=cd.pitch; f.handle=cd.handle;
    if(ioctl(fd,DRM_IOCTL_MODE_ADDFB,&f)) return -1; b->fb_id=f.fb_id;
    struct drm_mode_map_dumb m; memset(&m,0,sizeof m); m.handle=cd.handle;
    if(ioctl(fd,DRM_IOCTL_MODE_MAP_DUMB,&m)) return -1;
    b->px=mmap(0,cd.size,PROT_READ|PROT_WRITE,MAP_SHARED,fd,m.offset);
    if(b->px==MAP_FAILED) return -1; return 0;
}
static void fillc(Buf*b,uint32_t c){ uint32_t sp=b->pitch/4; for(uint32_t y=0;y<b->h;y++) for(uint32_t x=0;x<b->w;x++) b->px[(size_t)y*sp+x]=c; }

/* ---- estado ---- */
static uint32_t conn,crtc,primary,overlays[8]; static int noverlay;
static struct drm_mode_modeinfo mode;
static uint32_t P_conn_crtc,P_crtc_active,P_crtc_mode,P_fb,P_pcrtc,P_sx,P_sy,P_sw,P_sh,P_cx,P_cy,P_cw,P_ch;

static unsigned vbl(void){ union drm_wait_vblank v; memset(&v,0,sizeof v); v.request.type=_DRM_VBLANK_RELATIVE; v.request.sequence=0;
    if(ioctl(fd,DRM_IOCTL_WAIT_VBLANK,&v)) return 0xffffffff; return v.reply.sequence; }
static uint32_t crtc_fb(void){ struct drm_mode_crtc c; memset(&c,0,sizeof c); c.crtc_id=crtc; ioctl(fd,DRM_IOCTL_MODE_GETCRTC,&c); return c.fb_id; }
static void dsi_dpms(char*o,int n){ FILE*f=fopen("/sys/class/drm/card0-DSI-1/dpms","r"); o[0]=0; if(f){ if(fgets(o,n,f)){char*nl=strchr(o,'\n');if(nl)*nl=0;} fclose(f);} }
static void backlight(void){ FILE*f=fopen("/sys/class/backlight/sprd_backlight/brightness","w"); if(f){ fprintf(f,"3071\n"); fclose(f);} }

static int setcrtc(uint32_t fbid){
    struct drm_mode_crtc sc; memset(&sc,0,sizeof sc); sc.crtc_id=crtc; sc.fb_id=fbid;
    sc.count_connectors=1; sc.set_connectors_ptr=(uint64_t)&conn; sc.mode=mode; sc.mode_valid=1;
    return ioctl(fd,DRM_IOCTL_MODE_SETCRTC,&sc);
}
static int flip(uint32_t fbid){
    struct drm_mode_crtc_page_flip pf; memset(&pf,0,sizeof pf); pf.crtc_id=crtc; pf.fb_id=fbid; pf.flags=FLIP_EVENT;
    int r=ioctl(fd,DRM_IOCTL_MODE_PAGE_FLIP,&pf); if(r) return r;
    struct pollfd p={fd,POLLIN,0}; if(poll(&p,1,1000)>0){ char buf[256]; read(fd,buf,sizeof buf); return 0; } return -2;
}
// monta plane primario completo p/ atomic
static void a_plane_full(uint32_t fbid){
    a_obj(primary);
    a_prop(P_fb,fbid); a_prop(P_pcrtc,crtc);
    a_prop(P_sx,0); a_prop(P_sy,0); a_prop(P_sw,(uint64_t)mode.hdisplay<<16); a_prop(P_sh,(uint64_t)mode.vdisplay<<16);
    a_prop(P_cx,0); a_prop(P_cy,0); a_prop(P_cw,mode.hdisplay); a_prop(P_ch,mode.vdisplay);
}
static void a_disable_overlays(void){
    for(int i=0;i<noverlay;i++){ a_obj(overlays[i]); a_prop(P_fb,0); a_prop(P_pcrtc,0); }
}

static void hold(const char*tag,int ms){
    unsigned v0=vbl(); char dp[32]; dsi_dpms(dp,sizeof dp);
    lg("  %s: crtc_fb=%u vbl0=%u dpms=%s",tag,crtc_fb(),v0,dp);
    msleep(ms);
    unsigned v1=vbl(); lg("  %s: vbl1=%u (advanced=%d)",tag,v1, (v1!=0xffffffff&&v0!=0xffffffff)?(int)(v1-v0):-1);
}

int main(){
    L=fopen("/metadata/sweep.txt","w"); if(!L) L=stderr;
    fd=open("/dev/dri/card0",O_RDWR|O_CLOEXEC);
    if(fd<0){ lg("open card0 FAIL errno=%d",errno); return 1; }
    lg("SET_MASTER rc=%d", ioctl(fd,DRM_IOCTL_SET_MASTER,0));
    struct drm_set_client_cap sc; sc.capability=2; sc.value=1; ioctl(fd,DRM_IOCTL_SET_CLIENT_CAP,&sc); // UNIVERSAL_PLANES
    sc.capability=3; sc.value=1; int atom=ioctl(fd,DRM_IOCTL_SET_CLIENT_CAP,&sc); lg("ATOMIC cap rc=%d",atom); // ATOMIC

    struct drm_mode_card_res res; memset(&res,0,sizeof res); ioctl(fd,DRM_IOCTL_MODE_GETRESOURCES,&res);
    uint32_t cr[16],co[16],en[16]; uint32_t fbs[16];
    if(res.count_crtcs>16)res.count_crtcs=16; if(res.count_connectors>16)res.count_connectors=16;
    if(res.count_encoders>16)res.count_encoders=16; if(res.count_fbs>16)res.count_fbs=16;
    res.crtc_id_ptr=(uint64_t)cr; res.connector_id_ptr=(uint64_t)co; res.encoder_id_ptr=(uint64_t)en; res.fb_id_ptr=(uint64_t)fbs;
    ioctl(fd,DRM_IOCTL_MODE_GETRESOURCES,&res);
    // 1o connector conectado
    for(uint32_t i=0;i<res.count_connectors;i++){
        struct drm_mode_get_connector c; memset(&c,0,sizeof c); c.connector_id=co[i];
        if(ioctl(fd,DRM_IOCTL_MODE_GETCONNECTOR,&c)) continue; if(c.connection!=1||!c.count_modes) continue;
        struct drm_mode_modeinfo mm[32]; uint32_t ee[16]; if(c.count_modes>32)c.count_modes=32; if(c.count_encoders>16)c.count_encoders=16;
        c.modes_ptr=(uint64_t)mm; c.encoders_ptr=(uint64_t)ee; c.props_ptr=0;c.prop_values_ptr=0;c.count_props=0;
        ioctl(fd,DRM_IOCTL_MODE_GETCONNECTOR,&c);
        conn=c.connector_id; mode=mm[0];
        struct drm_mode_get_encoder e; memset(&e,0,sizeof e); e.encoder_id=c.encoder_id;
        if(ioctl(fd,DRM_IOCTL_MODE_GETENCODER,&e)==0) crtc=e.crtc_id; if(!crtc&&res.count_crtcs)crtc=cr[0];
        break;
    }
    lg("conn=%u crtc=%u mode=%dx%d",conn,crtc,mode.hdisplay,mode.vdisplay);
    // planos
    struct drm_mode_get_plane_res pr; memset(&pr,0,sizeof pr); ioctl(fd,DRM_IOCTL_MODE_GETPLANERESOURCES,&pr);
    uint32_t pl[32]; if(pr.count_planes>32)pr.count_planes=32; pr.plane_id_ptr=(uint64_t)pl; ioctl(fd,DRM_IOCTL_MODE_GETPLANERESOURCES,&pr);
    for(uint32_t i=0;i<pr.count_planes;i++){
        struct drm_mode_get_plane gp; memset(&gp,0,sizeof gp); gp.plane_id=pl[i]; if(ioctl(fd,DRM_IOCTL_MODE_GETPLANE,&gp))continue;
        if(!(gp.possible_crtcs&1)) continue; // so os do crtc0
        uint32_t tp=prop_id(pl[i],OT_PLANE,"type"); uint64_t tv=2;
        // le valor atual do type
        struct drm_mode_obj_get_properties op; memset(&op,0,sizeof op); op.obj_id=pl[i]; op.obj_type=OT_PLANE;
        ioctl(fd,DRM_IOCTL_MODE_OBJ_GETPROPERTIES,&op); uint32_t PP[128];uint64_t VV[128]; if(op.count_props>128)op.count_props=128;
        op.props_ptr=(uint64_t)PP; op.prop_values_ptr=(uint64_t)VV; ioctl(fd,DRM_IOCTL_MODE_OBJ_GETPROPERTIES,&op);
        for(uint32_t k=0;k<op.count_props;k++) if(PP[k]==tp) tv=VV[k];
        if(tv==1){ primary=pl[i]; } else if(tv==0 && noverlay<8){ overlays[noverlay++]=pl[i]; }
    }
    lg("primary=%u overlays=%d (%u %u)",primary,noverlay, noverlay>0?overlays[0]:0, noverlay>1?overlays[1]:0);

    // resolve props p/ atomic
    P_conn_crtc=prop_id(conn,OT_CONN,"CRTC_ID");
    P_crtc_active=prop_id(crtc,OT_CRTC,"ACTIVE"); P_crtc_mode=prop_id(crtc,OT_CRTC,"MODE_ID");
    P_fb=prop_id(primary,OT_PLANE,"FB_ID"); P_pcrtc=prop_id(primary,OT_PLANE,"CRTC_ID");
    P_sx=prop_id(primary,OT_PLANE,"SRC_X");P_sy=prop_id(primary,OT_PLANE,"SRC_Y");P_sw=prop_id(primary,OT_PLANE,"SRC_W");P_sh=prop_id(primary,OT_PLANE,"SRC_H");
    P_cx=prop_id(primary,OT_PLANE,"CRTC_X");P_cy=prop_id(primary,OT_PLANE,"CRTC_Y");P_cw=prop_id(primary,OT_PLANE,"CRTC_W");P_ch=prop_id(primary,OT_PLANE,"CRTC_H");
    lg("props conn.CRTC_ID=%u crtc.ACTIVE=%u crtc.MODE_ID=%u pl.FB_ID=%u",P_conn_crtc,P_crtc_active,P_crtc_mode,P_fb);

    Buf A,B; if(mkbuf(&A,mode.hdisplay,mode.vdisplay)||mkbuf(&B,mode.hdisplay,mode.vdisplay)){ lg("mkbuf FAIL errno=%d",errno); return 2; }
    backlight();

    // ---- VERMELHO: legacy SETCRTC ----
    lg("[RED] legacy SETCRTC"); fillc(&A,0xFFFF0000);
    int r=setcrtc(A.fb_id); lg("  setcrtc rc=%d errno=%d",r,r?errno:0);
    struct drm_mode_fb_dirty_cmd dc; memset(&dc,0,sizeof dc); dc.fb_id=A.fb_id;
    int rd=ioctl(fd,DRM_IOCTL_MODE_DIRTYFB,&dc); lg("  dirtyfb rc=%d errno=%d",rd,rd?errno:0);
    hold("RED",4000);

    // ---- VERDE: SETCRTC + PAGE_FLIP 2 buffers ----
    lg("[GREEN] SETCRTC + PAGE_FLIP"); fillc(&A,0xFF00C000); fillc(&B,0xFF00C000);
    r=setcrtc(A.fb_id); lg("  setcrtc rc=%d",r);
    unsigned v0=vbl(); int nf=0,fe=0; long t0=time(0);
    while(time(0)-t0<4){ int fr=flip((nf&1)?A.fb_id:B.fb_id); if(fr)fe++; else nf++; nf++; msleep(60); }
    lg("  flips_ok=%d flip_err=%d vbl_adv=%d",nf,fe,(int)(vbl()-v0));

    // ---- AZUL: atomic ALLOW_MODESET ----
    lg("[BLUE] atomic modeset"); fillc(&A,0xFF0040FF);
    struct drm_mode_create_blob cb; memset(&cb,0,sizeof cb); cb.data=(uint64_t)&mode; cb.length=sizeof(mode);
    int br=ioctl(fd,DRM_IOCTL_MODE_CREATEPROPBLOB,&cb); lg("  blob rc=%d id=%u",br,cb.blob_id);
    a_reset(); a_obj(conn); a_prop(P_conn_crtc,crtc);
    a_obj(crtc); a_prop(P_crtc_active,1); a_prop(P_crtc_mode,cb.blob_id);
    a_plane_full(A.fb_id); a_disable_overlays();
    r=a_commit(ATOMIC_ALLOW_MODESET); lg("  atomic rc=%d errno=%d",r,r?errno:0);
    hold("BLUE",4000);

    // ---- BRANCO: disable + reenable ----
    lg("[WHITE] disable/enable"); fillc(&A,0xFFFFFFFF);
    a_reset(); a_obj(conn); a_prop(P_conn_crtc,0);
    a_obj(crtc); a_prop(P_crtc_active,0); a_prop(P_crtc_mode,0);
    a_obj(primary); a_prop(P_fb,0); a_prop(P_pcrtc,0);
    r=a_commit(ATOMIC_ALLOW_MODESET); lg("  disable rc=%d errno=%d",r,r?errno:0);
    msleep(500);
    a_reset(); a_obj(conn); a_prop(P_conn_crtc,crtc);
    a_obj(crtc); a_prop(P_crtc_active,1); a_prop(P_crtc_mode,cb.blob_id);
    a_plane_full(A.fb_id); a_disable_overlays();
    r=a_commit(ATOMIC_ALLOW_MODESET); lg("  reenable rc=%d errno=%d",r,r?errno:0);
    backlight();
    hold("WHITE",4000);

    lg("DONE (dmesg salvo pelo hook)");
    fclose(L);
    return 0;
}
