// drmprobe — inspeciona a topologia DRM/KMS (somente leitura, sem SET_MASTER).
// Lista CRTCs, conectores, encoders, PLANOS (tipo primary/overlay/cursor,
// possible_crtcs, fb atual), e capacidades (atomic, dumb, DIRTYFB via drivers).
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <drm/drm.h>
#include <drm/drm_mode.h>

static int fd;
static const char* conn_type(uint32_t t){
    switch(t){ case 16:return "DSI"; case 11:return "HDMIA"; case 2:return "DVII";
    case 14:return "eDP"; case 17:return "DPI"; case 10:return "DisplayPort"; default:return "?"; }
}
// acha valor da prop "type" de um objeto plane
static long plane_type(uint32_t plane_id){
    struct drm_mode_obj_get_properties op; memset(&op,0,sizeof op);
    op.obj_id=plane_id; op.obj_type=0xeeeeeeee; /*DRM_MODE_OBJECT_PLANE*/
    if(ioctl(fd,DRM_IOCTL_MODE_OBJ_GETPROPERTIES,&op)) return -1;
    uint32_t props[64]; uint64_t vals[64];
    if(op.count_props>64)op.count_props=64;
    op.props_ptr=(uint64_t)props; op.prop_values_ptr=(uint64_t)vals;
    if(ioctl(fd,DRM_IOCTL_MODE_OBJ_GETPROPERTIES,&op)) return -1;
    for(uint32_t i=0;i<op.count_props;i++){
        struct drm_mode_get_property gp; memset(&gp,0,sizeof gp); gp.prop_id=props[i];
        if(ioctl(fd,DRM_IOCTL_MODE_GETPROPERTY,&gp)) continue;
        if(!strcmp(gp.name,"type")) return (long)vals[i];
    }
    return -2;
}
int main(){
    fd=open("/dev/dri/card0",O_RDWR|O_CLOEXEC);
    if(fd<0){ perror("open card0"); return 1; }

    uint64_t cap;
    struct drm_get_cap gc;
    gc.capability=3; gc.value=0; ioctl(fd,DRM_IOCTL_GET_CAP,&gc); printf("CAP_DUMB=%llu\n",(unsigned long long)gc.value);
    // atomic client cap
    struct drm_set_client_cap sc; sc.capability=3/*ATOMIC*/; sc.value=1;
    printf("set ATOMIC cap rc=%d\n", ioctl(fd,DRM_IOCTL_SET_CLIENT_CAP,&sc));
    sc.capability=1/*STEREO? no: UNIVERSAL_PLANES=2*/;
    sc.capability=2; sc.value=1; printf("set UNIVERSAL_PLANES rc=%d\n", ioctl(fd,DRM_IOCTL_SET_CLIENT_CAP,&sc));
    (void)cap;

    struct drm_mode_card_res res; memset(&res,0,sizeof res);
    ioctl(fd,DRM_IOCTL_MODE_GETRESOURCES,&res);
    uint64_t fbb[32],cr[32],co[32],en[32];
    res.fb_id_ptr=(uint64_t)fbb;res.crtc_id_ptr=(uint64_t)cr;res.connector_id_ptr=(uint64_t)co;res.encoder_id_ptr=(uint64_t)en;
    if(res.count_crtcs>32)res.count_crtcs=32;if(res.count_connectors>32)res.count_connectors=32;
    if(res.count_fbs>32)res.count_fbs=32;if(res.count_encoders>32)res.count_encoders=32;
    ioctl(fd,DRM_IOCTL_MODE_GETRESOURCES,&res);
    printf("\n== RES == crtcs=%d connectors=%d encoders=%d fbs=%d\n",
        res.count_crtcs,res.count_connectors,res.count_encoders,res.count_fbs);

    printf("\n== CRTCs ==\n");
    for(uint32_t i=0;i<res.count_crtcs;i++){
        struct drm_mode_crtc c; memset(&c,0,sizeof c); c.crtc_id=cr[i];
        ioctl(fd,DRM_IOCTL_MODE_GETCRTC,&c);
        printf("  crtc[%u] id=%u  fb=%u  mode_valid=%u  %dx%d\n",
            i,cr[i],c.fb_id,c.mode_valid,c.mode.hdisplay,c.mode.vdisplay);
    }
    printf("\n== CONNECTORS ==\n");
    for(uint32_t i=0;i<res.count_connectors;i++){
        struct drm_mode_get_connector c; memset(&c,0,sizeof c); c.connector_id=co[i];
        ioctl(fd,DRM_IOCTL_MODE_GETCONNECTOR,&c);
        struct drm_mode_modeinfo modes[32]; uint64_t enc[16];
        if(c.count_modes>32)c.count_modes=32; if(c.count_encoders>16)c.count_encoders=16;
        c.modes_ptr=(uint64_t)modes; c.encoders_ptr=(uint64_t)enc; c.props_ptr=0;c.prop_values_ptr=0;c.count_props=0;
        ioctl(fd,DRM_IOCTL_MODE_GETCONNECTOR,&c);
        printf("  conn[%u] id=%u type=%s conn=%u modes=%u enc_id=%u",
            i,co[i],conn_type(c.connector_type),c.connection,c.count_modes,c.encoder_id);
        if(c.count_modes) printf("  mode0=%dx%d@%d", modes[0].hdisplay,modes[0].vdisplay,modes[0].vrefresh);
        printf("\n");
    }
    printf("\n== ENCODERS ==\n");
    for(uint32_t i=0;i<res.count_encoders;i++){
        struct drm_mode_get_encoder e; memset(&e,0,sizeof e); e.encoder_id=en[i];
        ioctl(fd,DRM_IOCTL_MODE_GETENCODER,&e);
        printf("  enc[%u] id=%u crtc=%u possible_crtcs=0x%x\n",i,en[i],e.crtc_id,e.possible_crtcs);
    }
    // PLANES
    struct drm_mode_get_plane_res pr; memset(&pr,0,sizeof pr);
    ioctl(fd,DRM_IOCTL_MODE_GETPLANERESOURCES,&pr);
    uint64_t pl[64]; if(pr.count_planes>64)pr.count_planes=64; pr.plane_id_ptr=(uint64_t)pl;
    ioctl(fd,DRM_IOCTL_MODE_GETPLANERESOURCES,&pr);
    printf("\n== PLANES == count=%d\n",pr.count_planes);
    for(uint32_t i=0;i<pr.count_planes;i++){
        struct drm_mode_get_plane gp; memset(&gp,0,sizeof gp); gp.plane_id=pl[i];
        ioctl(fd,DRM_IOCTL_MODE_GETPLANE,&gp);
        long ty=plane_type(pl[i]);
        const char*tn = ty==1?"PRIMARY":ty==2?"CURSOR":ty==0?"OVERLAY":"?";
        printf("  plane[%u] id=%u crtc=%u fb=%u possible_crtcs=0x%x type=%ld(%s)\n",
            i,pl[i],gp.crtc_id,gp.fb_id,gp.possible_crtcs,ty,tn);
    }
    close(fd);
    return 0;
}
