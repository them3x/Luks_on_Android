#include "ui.h"
#include <string.h>
#include "font8x8_basic.h"   // char font8x8_basic[128][8]

Key g_keys[MAXKEYS];
int g_nkeys;

/* ---------- cores (0xAARRGGBB) ---------- */
#define BG      0xFF0B0F1A
#define FIELD   0xFF1A2235
#define FIELDBAD 0xFF3A1A1A
#define KEYC    0xFF2A3350
#define SPECBG  0xFF222A42
#define TXT     0xFFE8ECF5
#define DIM     0xFF9AA4B8
#define ACCENT  0xFF2FA8E0
#define ERRC    0xFFE0402A
#define OKC     0xFF24C07A
#define OKTX    0xFF07140C
#define LOGBG   0xFF070A12
#define LOGBORD 0xFF161D2E
#define YEL     0xFFE0B020
#define LOGTX   0xFF8F9BB3

/* ---------- primitivas ---------- */
static void fillr(FB*fb,int x,int y,int w,int h,uint32_t c){
    if(x<0){w+=x;x=0;} if(y<0){h+=y;y=0;}
    if(x+w>fb->w) w=fb->w-x; if(y+h>fb->h) h=fb->h-y;
    if(w<=0||h<=0) return;
    for(int j=0;j<h;j++){ uint32_t*row=fb->px+(size_t)(y+j)*fb->pitch+x; for(int i=0;i<w;i++) row[i]=c; }
}
static void rrect(FB*fb,int x,int y,int w,int h,uint32_t c){ fillr(fb,x+2,y,w-4,h,c); fillr(fb,x,y+2,w,h-4,c); }
static void glyph(FB*fb,int x,int y,char ch,int s,uint32_t c){
    unsigned uc=(unsigned char)ch; if(uc>=128) uc='?';
    const char*g=font8x8_basic[uc];
    for(int ry=0;ry<8;ry++) for(int rx=0;rx<8;rx++) if(g[ry]&(1<<rx)) fillr(fb,x+rx*s,y+ry*s,s,s,c);
}
static int textw(const char*t,int s){ return (int)strlen(t)*8*s; }
static void text(FB*fb,int x,int y,const char*t,int s,uint32_t c){ for(;*t;t++){ glyph(fb,x,y,*t,s,c); x+=8*s; } }
static void tcenter(FB*fb,int cx,int y,const char*t,int s,uint32_t c){ text(fb,cx-textw(t,s)/2,y,t,s,c); }

/* ---------- log ---------- */
#define MAXLOG 80
static char g_ltag[MAXLOG][6];
static char g_lmsg[MAXLOG][120];
static int  g_ln;
void ui_log_clear(void){ g_ln=0; }
void ui_log_add(const char*tag,const char*msg){
    if(g_ln>=MAXLOG){ memmove(g_ltag[0],g_ltag[1],sizeof(g_ltag)-sizeof(g_ltag[0]));
                      memmove(g_lmsg[0],g_lmsg[1],sizeof(g_lmsg)-sizeof(g_lmsg[0])); g_ln--; }
    strncpy(g_ltag[g_ln],tag,5); g_ltag[g_ln][5]=0;
    strncpy(g_lmsg[g_ln],msg,119); g_lmsg[g_ln][119]=0; g_ln++;
}
static uint32_t tagcolor(const char*t){
    if(!strcmp(t,"OK"))return OKC; if(!strcmp(t,"FAIL"))return ERRC;
    if(!strcmp(t,"WAIT")||!strcmp(t,"DOTS"))return YEL; return DIM;
}
static const char* tagtext(const char*t){
    if(!strcmp(t,"OK"))return "[  OK  ]"; if(!strcmp(t,"FAIL"))return "[ FAIL ]";
    if(!strcmp(t,"WAIT"))return "[ WAIT ]"; if(!strcmp(t,"DOTS"))return "[ .... ]"; return "        ";
}
// quebra msg em linhas de ate maxch chars (por palavra)
static int wrap(const char*msg,int maxch,char out[][120],int maxlines){
    if(maxch<4)maxch=4; int n=0; char cur[120]; cur[0]=0;
    const char*p=msg;
    while(*p && n<maxlines){
        // pega proxima palavra
        char word[120]; int wl=0;
        while(*p==' ') p++;
        while(*p && *p!=' ' && wl<119) word[wl++]=*p++;
        word[wl]=0;
        if(wl==0) break;
        int cl=strlen(cur);
        if(cl==0){
            if(wl<=maxch){ strcpy(cur,word); }
            else { int o=0; while(wl-o>maxch && n<maxlines){ memcpy(out[n],word+o,maxch); out[n][maxch]=0; n++; o+=maxch; }
                   strcpy(cur,word+o); }
        } else if(cl+1+wl<=maxch){ strcat(cur," "); strcat(cur,word); }
        else { strcpy(out[n++],cur); cur[0]=0;
               if(wl<=maxch) strcpy(cur,word);
               else { int o=0; while(wl-o>maxch && n<maxlines){ memcpy(out[n],word+o,maxch); out[n][maxch]=0; n++; o+=maxch; } strcpy(cur,word+o); } }
    }
    if(cur[0] && n<maxlines) strcpy(out[n++],cur);
    if(n==0){ out[0][0]=0; n=1; }
    return n;
}
static void draw_log(FB*fb,int x,int y,int w,int h){
    fillr(fb,x,y,w,h,LOGBG);
    fillr(fb,x,y,w,2,LOGBORD); fillr(fb,x,y+h-2,w,2,LOGBORD);
    fillr(fb,x,y,2,h,LOGBORD); fillr(fb,x+w-2,y,2,h,LOGBORD);
    int s=2,lh=22,lx=x+14,cw=8*s;
    int maxlines=(h-24)/lh;
    // monta rows virtuais com wrap (renderiza de tras pra frente p/ caber os ultimos)
    // primeiro conta total, depois pula o inicio
    // simples: gera tudo num buffer de linhas
    static char lines[200][120]; static int ltype[200]; static int ltgw[200]; static char ltagn[200][6];
    int total=0;
    for(int i=0;i<g_ln && total<190;i++){
        int isinfo = !strcmp(g_ltag[i],"INFO");
        const char*tg = isinfo?"":tagtext(g_ltag[i]);
        int tgw = isinfo?0:(textw(tg,s)+8);
        int mc = (w-28-tgw)/cw;
        char wl[12][120]; int nl=wrap(g_lmsg[i],mc,wl,12);
        for(int k=0;k<nl && total<190;k++){
            strcpy(lines[total],wl[k]);
            ltype[total]= isinfo?0:(k==0?1:2);
            ltgw[total]=tgw; strncpy(ltagn[total],g_ltag[i],5); ltagn[total][5]=0;
            total++;
        }
    }
    int start = total>maxlines ? total-maxlines : 0;
    int ly=y+14;
    for(int i=start;i<total;i++){
        if(ltype[i]==0) text(fb,lx,ly,lines[i],s,ACCENT);
        else if(ltype[i]==1){ text(fb,lx,ly,tagtext(ltagn[i]),s,tagcolor(ltagn[i])); text(fb,lx+ltgw[i],ly,lines[i],s,LOGTX); }
        else text(fb,lx+ltgw[i],ly,lines[i],s,LOGTX);
        ly+=lh;
    }
}

/* ---------- teclado ----------
   4 camadas. Linha 2 (del) tem <=7 teclas p/ caber. Todos os 32 especiais ASCII
   estao alcancaveis entre as paginas de simbolos (pag1 + pag2).            */
static const char* LAYROWS[4][3]={
    {"qwertyuiop","asdfghjkl","zxcvbnm"},                 // 0 minusculas
    {"QWERTYUIOP","ASDFGHJKL","ZXCVBNM"},                 // 1 MAIUSCULAS
    {"1234567890","@#$_&-+()/","*\"':;!?"},               // 2 simbolos pag.1
    {"~`^|\\=%","[]{}<>",",."},                           // 3 simbolos pag.2
};
static char labbuf[64][4];
static void addkey(int x,int y,int w,int h,const char*lb,int code){ if(g_nkeys<MAXKEYS) g_keys[g_nkeys++]=(Key){x,y,w,h,lb,code}; }
static void addchar(int x,int y,int w,int h,char ch,int*li){ char*L=labbuf[*li]; L[0]=ch; L[1]=0; addkey(x,y,w,h,L,(unsigned char)ch); (*li)++; }

void ui_build(int layer,int scrw,int scrh){
    g_nkeys=0;
    const char**rows = LAYROWS[layer&3];
    int gap=8, kb_top=scrh-560, rowh=118, cols=10;
    int kw=(scrw-gap*(cols+1))/cols, li=0;
    int wide=kw+kw/2;
    for(int r=0;r<3;r++){
        int n=(int)strlen(rows[r]), rowy=kb_top+r*rowh;
        if(r==2){
            // tecla especial esquerda (shift / troca de pagina)
            const char*ll; int lc;
            if(layer==2){ ll="=\\<"; lc=K_SYM2; } else if(layer==3){ ll="123"; lc=K_SYM; } else { ll="shift"; lc=K_SHIFT; }
            addkey(gap,rowy,wide,rowh-gap, ll, lc);
            addkey(scrw-gap-wide,rowy,wide,rowh-gap,"del",K_DEL);
            // chars centralizados no vao entre a especial e o del
            int span0=gap+wide+gap, span1=scrw-gap-wide-gap;
            int startx=span0+((span1-span0)-(n*kw+(n-1)*gap))/2;
            for(int i=0;i<n;i++) addchar(startx+i*(kw+gap),rowy,kw,rowh-gap,rows[r][i],&li);
        } else {
            int startx=(scrw-(n*kw+(n-1)*gap))/2;
            for(int i=0;i<n;i++) addchar(startx+i*(kw+gap),rowy,kw,rowh-gap,rows[r][i],&li);
        }
    }
    int rowy=kb_top+3*rowh, okw=kw+kw/2;
    int spx=gap+wide+gap, spw=scrw-gap-okw-gap-spx;
    int sym = layer>=2;
    addkey(gap,rowy,wide,rowh-gap, sym?"abc":"?123", sym?K_ABC:K_SYM);
    addkey(spx,rowy,spw,rowh-gap,"space",' ');
    addkey(scrw-gap-okw,rowy,okw,rowh-gap,"OK",K_OK);
}

/* pressed key: variavel externa que o main seta (-1 = nenhuma) */
int g_pressed=-1;

void ui_render(FB*fb,int layer,int pwlen,int bad,int cursor_on){
    ui_build(layer,fb->w,fb->h);
    fillr(fb,0,0,fb->w,fb->h,BG);
    tcenter(fb,fb->w/2,70,"ENTER PASSPHRASE",4,TXT);
    tcenter(fb,fb->w/2,135, bad?"wrong passphrase":"to unlock the system",2, bad?ERRC:DIM);
    int fx=60,fy=185,fw=fb->w-120,fh=84;
    fillr(fb,fx,fy,fw,fh, bad?FIELDBAD:FIELD);
    fillr(fb,fx,fy+fh-4,fw,4, bad?ERRC:ACCENT);
    int dots=pwlen>24?24:pwlen;
    for(int i=0;i<dots;i++) fillr(fb,fx+24+i*26,fy+fh/2-6,14,14,TXT);
    if(cursor_on){ int cxp=fx+24+dots*26+2; fillr(fb,cxp,fy+fh/2-17,4,36, bad?ERRC:ACCENT); }
    draw_log(fb,12,296, fb->w-24, (fb->h-560)-296-12);
    for(int k=0;k<g_nkeys;k++){
        Key*K=&g_keys[k]; uint32_t kc=KEYC,tc=TXT;
        if(K->code==K_OK){kc=OKC;tc=OKTX;}
        else if(K->code==K_DEL||K->code==K_SHIFT||K->code==K_SYM||K->code==K_ABC||K->code==K_SYM2){kc=SPECBG;tc=DIM;}
        if(k==g_pressed){ kc=ACCENT; tc=OKTX; }
        rrect(fb,K->x,K->y,K->w,K->h,kc);
        if(k==g_pressed) fillr(fb,K->x,K->y,K->w,4,TXT);
        int s=(strlen(K->label)==1)?4:2, tw=textw(K->label,s), th=8*s;
        text(fb,K->x+(K->w-tw)/2,K->y+(K->h-th)/2,K->label,s,tc);
    }
}

int ui_hit(int x,int y){
    for(int k=0;k<g_nkeys;k++){ Key*K=&g_keys[k]; if(x>=K->x&&x<K->x+K->w&&y>=K->y&&y<K->y+K->h) return k; }
    return -1;
}
