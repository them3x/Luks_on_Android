// Teste minimo de DRM/KMS: assume o card0, pinta a tela e desenha faixas.
// Sem libdrm. Compila estatico com musl. Uso: drmtest [segundos]
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <drm/drm.h>
#include <drm/drm_mode.h>

static int card(const char *p){ return open(p, O_RDWR|O_CLOEXEC); }

int main(int argc, char**argv){
    int secs = argc>1 ? atoi(argv[1]) : 8;
    const char *path = "/dev/dri/card0";
    int fd = card(path);
    if(fd<0){ perror("open card0"); return 1; }

    // vira DRM master (se ninguem tiver)
    if(ioctl(fd, DRM_IOCTL_SET_MASTER, 0)<0)
        fprintf(stderr,"warn SET_MASTER: %s\n", strerror(errno));

    // 1) recursos
    struct drm_mode_card_res res; memset(&res,0,sizeof res);
    if(ioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &res)<0){ perror("GETRESOURCES(1)"); return 1; }
    uint64_t *fb_ids=calloc(res.count_fbs?res.count_fbs:1,8);
    uint64_t *crtc_ids=calloc(res.count_crtcs?res.count_crtcs:1,8);
    uint64_t *conn_ids=calloc(res.count_connectors?res.count_connectors:1,8);
    uint64_t *enc_ids=calloc(res.count_encoders?res.count_encoders:1,8);
    res.fb_id_ptr=(uint64_t)fb_ids; res.crtc_id_ptr=(uint64_t)crtc_ids;
    res.connector_id_ptr=(uint64_t)conn_ids; res.encoder_id_ptr=(uint64_t)enc_ids;
    if(ioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &res)<0){ perror("GETRESOURCES(2)"); return 1; }
    fprintf(stderr,"conns=%u crtcs=%u encs=%u\n",res.count_connectors,res.count_crtcs,res.count_encoders);

    // 2) acha connector conectado com modo
    struct drm_mode_modeinfo mode; int found=0; uint32_t conn_id=0, enc_id=0;
    for(uint32_t i=0;i<res.count_connectors && !found;i++){
        struct drm_mode_get_connector c; memset(&c,0,sizeof c);
        c.connector_id=conn_ids[i];
        if(ioctl(fd, DRM_IOCTL_MODE_GETCONNECTOR,&c)<0) continue;
        if(c.connection!=1 || c.count_modes==0) continue; // 1=connected
        struct drm_mode_modeinfo *modes=calloc(c.count_modes,sizeof *modes);
        uint64_t *cenc=calloc(c.count_encoders?c.count_encoders:1,8);
        // precisa de props arrays tb senao alguns drivers reclamam; zera
        c.modes_ptr=(uint64_t)modes; c.encoders_ptr=(uint64_t)cenc;
        c.props_ptr=0; c.prop_values_ptr=0; c.count_props=0;
        if(ioctl(fd, DRM_IOCTL_MODE_GETCONNECTOR,&c)<0){ free(modes); free(cenc); continue; }
        mode=modes[0]; conn_id=c.connector_id; enc_id=c.encoder_id;
        fprintf(stderr,"connector %u modo %ux%u@%u enc=%u\n",conn_id,mode.hdisplay,mode.vdisplay,mode.vrefresh,enc_id);
        free(modes); free(cenc); found=1;
    }
    if(!found){ fprintf(stderr,"nenhum connector conectado com modo\n"); return 2; }

    // 3) crtc a partir do encoder
    uint32_t crtc_id=0;
    if(enc_id){ struct drm_mode_get_encoder e; memset(&e,0,sizeof e); e.encoder_id=enc_id;
        if(ioctl(fd, DRM_IOCTL_MODE_GETENCODER,&e)==0) crtc_id=e.crtc_id; }
    if(!crtc_id && res.count_crtcs) crtc_id=crtc_ids[0];
    fprintf(stderr,"crtc=%u\n",crtc_id);

    // 4) dumb buffer
    struct drm_mode_create_dumb cd; memset(&cd,0,sizeof cd);
    cd.width=mode.hdisplay; cd.height=mode.vdisplay; cd.bpp=32;
    if(ioctl(fd, DRM_IOCTL_MODE_CREATE_DUMB,&cd)<0){ perror("CREATE_DUMB"); return 1; }
    struct drm_mode_fb_cmd fb; memset(&fb,0,sizeof fb);
    fb.width=cd.width; fb.height=cd.height; fb.bpp=32; fb.depth=24; fb.pitch=cd.pitch; fb.handle=cd.handle;
    if(ioctl(fd, DRM_IOCTL_MODE_ADDFB,&fb)<0){ perror("ADDFB"); return 1; }
    struct drm_mode_map_dumb md; memset(&md,0,sizeof md); md.handle=cd.handle;
    if(ioctl(fd, DRM_IOCTL_MODE_MAP_DUMB,&md)<0){ perror("MAP_DUMB"); return 1; }
    uint8_t *buf=mmap(0,cd.size,PROT_READ|PROT_WRITE,MAP_SHARED,fd,md.offset);
    if(buf==MAP_FAILED){ perror("mmap"); return 1; }

    // 5) desenha: fundo azul escuro + faixa verde no meio + barra vermelha no topo
    uint32_t W=cd.width,H=cd.height,P=cd.pitch/4;
    for(uint32_t y=0;y<H;y++) for(uint32_t x=0;x<W;x++){
        uint32_t c=0xFF102040; // ARGB azul escuro
        if(y<H/10) c=0xFFE02020;                 // topo vermelho
        else if(y>H*4/10 && y<H*6/10) c=0xFF20D040; // faixa verde central
        ((uint32_t*)buf)[y*P+x]=c;
    }

    // 6) seta o crtc com nossa fb
    struct drm_mode_crtc sc; memset(&sc,0,sizeof sc);
    sc.crtc_id=crtc_id; sc.fb_id=fb.fb_id; sc.x=0; sc.y=0;
    sc.count_connectors=1; sc.set_connectors_ptr=(uint64_t)&conn_id;
    sc.mode=mode; sc.mode_valid=1;
    if(ioctl(fd, DRM_IOCTL_MODE_SETCRTC,&sc)<0){ perror("SETCRTC"); return 1; }
    fprintf(stderr,"SETCRTC ok -> tela deve mostrar: topo VERMELHO, meio VERDE, resto AZUL. %ds\n",secs);

    sleep(secs);
    munmap(buf,cd.size);
    struct drm_mode_destroy_dumb dd; memset(&dd,0,sizeof dd); dd.handle=cd.handle;
    ioctl(fd, DRM_IOCTL_MODE_DESTROY_DUMB,&dd);
    ioctl(fd, DRM_IOCTL_DROP_MASTER, 0);
    close(fd);
    return 0;
}
