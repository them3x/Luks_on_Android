#ifndef UI_H
#define UI_H
#include <stdint.h>

typedef struct { int w,h,pitch; uint32_t *px; } FB; // pitch em pixels

enum { K_SHIFT=-1, K_DEL=-2, K_OK=-3, K_SYM=-4, K_ABC=-5, K_SYM2=-6 };

typedef struct { int x,y,w,h; const char *label; int code; } Key;

#define MAXKEYS 64
extern Key g_keys[MAXKEYS];
extern int g_nkeys;

// layer: 0=minusculas, 1=MAIUSCULAS, 2=simbolos pag.1, 3=simbolos pag.2
void ui_build(int layer, int scrw, int scrh);
void ui_render(FB *fb, int layer, int pwlen, int bad, int cursor_on);
int  ui_hit(int x, int y);

// log de boot (estilo GRUB/systemd)
void ui_log_clear(void);
void ui_log_add(const char *tag, const char *msg); // tag: "OK","FAIL","WAIT","DOTS","INFO"

#endif
