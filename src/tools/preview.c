// Preview no PC. Uso: preview <layer> <pwlen> <bad> <cursor> <saida.ppm>
#include "ui.h"
#include <stdio.h>
#include <stdlib.h>
extern int g_pressed;
int main(int argc,char**argv){
    int layer=argc>1?atoi(argv[1]):0;
    int pwlen=argc>2?atoi(argv[2]):0;
    int bad  =argc>3?atoi(argv[3]):0;
    int cur  =argc>4?atoi(argv[4]):1;
    const char*out=argc>5?argv[5]:"out.ppm";
    int W=720,H=1600;
    FB fb={W,H,W,malloc((size_t)W*H*4)};
    ui_log_clear();
    ui_log_add("INFO","luks-boot v0.1  rmx3938/ums9230_latte");
    ui_log_add("OK","mounted /metadata");
    ui_log_add("OK","mounted /vendor /system /product");
    ui_log_add("OK","modules: sprd_drm touch mali");
    ui_log_add("OK","started vold");
    ui_log_add("WAIT","userdata is LUKS2-encrypted");
    ui_log_add("WAIT","waiting for passphrase...");
    ui_render(&fb,layer,pwlen,bad,cur);
    FILE*f=fopen(out,"wb");
    fprintf(f,"P6\n%d %d\n255\n",W,H);
    for(int i=0;i<W*H;i++){ uint32_t p=fb.px[i]; unsigned char rgb[3]={(p>>16)&255,(p>>8)&255,p&255}; fwrite(rgb,1,3,f); }
    fclose(f); fprintf(stderr,"escrito %s (teclas=%d)\n",out,g_nkeys);
    return 0;
}
