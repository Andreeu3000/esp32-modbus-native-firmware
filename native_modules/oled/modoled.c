#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include "py/runtime.h"
#include "py/objstr.h"
#include "py/objarray.h"

/*
 * Native SSD1306 graphics engine.
 * Framebuffer format: page-major, vertical LSB (SSD1306 native layout).
 * The I2C object remains owned by MicroPython.
 */
typedef struct {
    mp_obj_base_t base;
    mp_obj_t i2c, addr;
    uint16_t w, h;
    bool ready;
    uint8_t fb[1024];
    uint8_t dirty;
    int16_t cx0, cy0, cx1, cy1;
} ssd_t;

static void tx(ssd_t *s, uint8_t ctl, const uint8_t *p, size_t n) {
    vstr_t v;
    vstr_init_len(&v, n + 1);
    v.buf[0] = ctl;
    if (n) memcpy(v.buf + 1, p, n);
    mp_obj_t d[2];
    mp_load_method(s->i2c, MP_QSTR_writeto, d);
    mp_obj_t a[4] = { d[0], d[1], s->addr, mp_obj_new_bytes((byte *)v.buf, n + 1) };
    mp_call_method_n_kw(2, 0, a);
    vstr_clear(&v);
}
static void cmd(ssd_t *s, uint8_t c) { tx(s, 0x00, &c, 1); }
static void mark_all(ssd_t *s) { s->dirty = (uint8_t)((1u << (s->h / 8)) - 1u); }
static inline void px(ssd_t *s, int x, int y, bool color) {
    if (x < 0 || y < 0 || x >= s->w || y >= s->h ||
        x < s->cx0 || y < s->cy0 || x >= s->cx1 || y >= s->cy1) return;
    uint8_t *p = &s->fb[(y >> 3) * s->w + x];
    uint8_t mask = (uint8_t)(1u << (y & 7));
    if (color) *p |= mask; else *p &= (uint8_t)~mask;
    s->dirty |= (uint8_t)(1u << (y >> 3));
}
static mp_obj_t make(const mp_obj_type_t *t, size_t n, size_t k, const mp_obj_t *a) {
    enum { I2C, ADDR, W, H };
    static const mp_arg_t al[] = {
        { MP_QSTR_i2c, MP_ARG_REQUIRED | MP_ARG_OBJ, {.u_obj = MP_OBJ_NULL} },
        { MP_QSTR_address, MP_ARG_INT, {.u_int = 0x3c} },
        { MP_QSTR_width, MP_ARG_INT, {.u_int = 128} },
        { MP_QSTR_height, MP_ARG_INT, {.u_int = 64} },
    };
    mp_arg_val_t v[4];
    mp_arg_parse_all_kw_array(n, k, a, 4, al, v);
    if (v[W].u_int != 128 || (v[H].u_int != 32 && v[H].u_int != 64))
        mp_raise_ValueError(MP_ERROR_TEXT("only 128x32/64 supported"));
    if (v[ADDR].u_int < 0x03 || v[ADDR].u_int > 0x77)
        mp_raise_ValueError(MP_ERROR_TEXT("invalid I2C address"));
    ssd_t *s = mp_obj_malloc(ssd_t, t);
    s->i2c = v[I2C].u_obj;
    s->addr = mp_obj_new_int(v[ADDR].u_int);
    s->w = 128; s->h = v[H].u_int; s->ready = false;
    memset(s->fb, 0, sizeof(s->fb));
    s->dirty = 0;
    s->cx0 = 0; s->cy0 = 0; s->cx1 = s->w; s->cy1 = s->h;
    return MP_OBJ_FROM_PTR(s);
}
static mp_obj_t init(mp_obj_t o) {
    ssd_t *s = MP_OBJ_TO_PTR(o);
    uint8_t a[] = {0xae,0xd5,0x80,0xa8,(uint8_t)(s->h-1),0xd3,0,0x40,0x8d,0x14,
                   0x20,0,0xa1,0xc8,0xda,(uint8_t)(s->h==64?0x12:0x02),
                   0x81,0x7f,0xd9,0xf1,0xdb,0x40,0xa4,0xa6,0x2e,0xaf};
    for (size_t i=0; i<sizeof(a); i++) cmd(s, a[i]);
    s->ready = true;
    memset(s->fb, 0, sizeof(s->fb));
    s->cx0=0; s->cy0=0; s->cx1=s->w; s->cy1=s->h;
    mark_all(s);
    return mp_const_true;
}
static mp_obj_t show(mp_obj_t o) {
    ssd_t *s = MP_OBJ_TO_PTR(o);
    if (!s->ready) mp_raise_msg(&mp_type_OSError, MP_ERROR_TEXT("call init first"));
    for (int page=0; page<s->h/8; page++) {
        if (!(s->dirty & (1u << page))) continue;
        cmd(s, 0x21); cmd(s, 0); cmd(s, 127);
        cmd(s, 0x22); cmd(s, page); cmd(s, page);
        tx(s, 0x40, &s->fb[page*s->w], s->w);
        s->dirty &= (uint8_t)~(1u << page);
    }
    return mp_const_none;
}
static mp_obj_t clear(mp_obj_t o) {
    ssd_t *s=MP_OBJ_TO_PTR(o); memset(s->fb,0,s->w*s->h/8); mark_all(s); return mp_const_none;
}
static mp_obj_t fill(mp_obj_t o, mp_obj_t c) {
    ssd_t *s=MP_OBJ_TO_PTR(o); memset(s->fb,mp_obj_is_true(c)?255:0,s->w*s->h/8); mark_all(s); return mp_const_none;
}
static mp_obj_t pixel(size_t n,const mp_obj_t*a) {
    ssd_t*s=MP_OBJ_TO_PTR(a[0]); int x=mp_obj_get_int(a[1]),y=mp_obj_get_int(a[2]);
    if(n==3) return mp_obj_new_bool(x>=0&&y>=0&&x<s->w&&y<s->h&&((s->fb[(y>>3)*s->w+x]>>(y&7))&1));
    px(s,x,y,mp_obj_is_true(a[3])); return mp_const_none;
}
static mp_obj_t line(size_t n,const mp_obj_t*a) {
    ssd_t*s=MP_OBJ_TO_PTR(a[0]); int x=mp_obj_get_int(a[1]),y=mp_obj_get_int(a[2]);
    int X=mp_obj_get_int(a[3]),Y=mp_obj_get_int(a[4]); bool c=n<6||mp_obj_is_true(a[5]);
    int dx=abs(X-x),sx=x<X?1:-1,dy=-abs(Y-y),sy=y<Y?1:-1,e=dx+dy;
    for(;;){px(s,x,y,c);if(x==X&&y==Y)break;int q=2*e;if(q>=dy)e+=dy,x+=sx;if(q<=dx)e+=dx,y+=sy;}
    return mp_const_none;
}
static mp_obj_t rect(size_t n,const mp_obj_t*a) {
    ssd_t*s=MP_OBJ_TO_PTR(a[0]); int x=mp_obj_get_int(a[1]),y=mp_obj_get_int(a[2]);
    int w=mp_obj_get_int(a[3]),h=mp_obj_get_int(a[4]);
    bool f=n>5&&mp_obj_is_true(a[5]),c=n<7||mp_obj_is_true(a[6]);
    if(w<=0||h<=0)return mp_const_none;
    int x0=x<0?0:x, y0=y<0?0:y, x1=x+w>s->w?s->w:x+w, y1=y+h>s->h?s->h:y+h;
    if(x1<=x0||y1<=y0)return mp_const_none;
    if(f){for(int j=y0;j<y1;j++)for(int i=x0;i<x1;i++)px(s,i,j,c);}
    else {for(int i=x0;i<x1;i++){px(s,i,y,c);px(s,i,y+h-1,c);}for(int j=y0;j<y1;j++){px(s,x,j,c);px(s,x+w-1,j,c);}}
    return mp_const_none;
}
static mp_obj_t circle(size_t n,const mp_obj_t*a) {
    ssd_t*s=MP_OBJ_TO_PTR(a[0]); int x0=mp_obj_get_int(a[1]),y0=mp_obj_get_int(a[2]),r=mp_obj_get_int(a[3]);
    bool c=n<5||mp_obj_is_true(a[4]); if(r<0||r>2048)return mp_const_none;
    int x=r,y=0,err=1-r;
    while(x>=y){px(s,x0+x,y0+y,c);px(s,x0+y,y0+x,c);px(s,x0-y,y0+x,c);px(s,x0-x,y0+y,c);
        px(s,x0-x,y0-y,c);px(s,x0-y,y0-x,c);px(s,x0+y,y0-x,c);px(s,x0+x,y0-y,c);
        y++; if(err<0)err+=2*y+1;else{x--;err+=2*(y-x)+1;}}
    return mp_const_none;
}
static mp_obj_t fill_circle(size_t n,const mp_obj_t*a) {
    ssd_t*s=MP_OBJ_TO_PTR(a[0]); int x0=mp_obj_get_int(a[1]),y0=mp_obj_get_int(a[2]),r=mp_obj_get_int(a[3]);
    bool c=n<5||mp_obj_is_true(a[4]); if(r<0||r>2048)return mp_const_none;
    for(int dy=-r;dy<=r;dy++){int rem=r*r-dy*dy,xx=0;while((xx+1)*(xx+1)<=rem)xx++;for(int x=-xx;x<=xx;x++)px(s,x0+x,y0+dy,c);}
    return mp_const_none;
}
static int32_t edge(int ax,int ay,int bx,int by,int x,int y){return (int32_t)(x-ax)*(by-ay)-(int32_t)(y-ay)*(bx-ax);}
static mp_obj_t triangle(size_t n,const mp_obj_t*a) {
    ssd_t*s=MP_OBJ_TO_PTR(a[0]); int x1=mp_obj_get_int(a[1]),y1=mp_obj_get_int(a[2]),x2=mp_obj_get_int(a[3]),y2=mp_obj_get_int(a[4]),x3=mp_obj_get_int(a[5]),y3=mp_obj_get_int(a[6]);
    bool f=n>7&&mp_obj_is_true(a[7]),c=n<9||mp_obj_is_true(a[8]);
    if(!f){int dx,dy,sx,sy,err,e2; int ax[3]={x1,x2,x3}, ay[3]={y1,y2,y3}; for(int k=0;k<3;k++){int x=ax[k],y=ay[k],X=ax[(k+1)%3],Y=ay[(k+1)%3];dx=abs(X-x);sx=x<X?1:-1;dy=-abs(Y-y);sy=y<Y?1:-1;err=dx+dy;for(;;){px(s,x,y,c);if(x==X&&y==Y)break;e2=2*err;if(e2>=dy)err+=dy,x+=sx;if(e2<=dx)err+=dx,y+=sy;}}return mp_const_none;}
    int minx=x1<x2?(x1<x3?x1:x3):(x2<x3?x2:x3),maxx=x1>x2?(x1>x3?x1:x3):(x2>x3?x2:x3);
    int miny=y1<y2?(y1<y3?y1:y3):(y2<y3?y2:y3),maxy=y1>y2?(y1>y3?y1:y3):(y2>y3?y2:y3);
    if (minx < 0) minx = 0;
    if (miny < 0) miny = 0;
    if (maxx >= s->w) maxx = s->w - 1;
    if (maxy >= s->h) maxy = s->h - 1;
    int32_t area=edge(x1,y1,x2,y2,x3,y3);if(!area)return mp_const_none;
    for(int y=miny;y<=maxy;y++)for(int x=minx;x<=maxx;x++){int32_t e1=edge(x1,y1,x2,y2,x,y),e2=edge(x2,y2,x3,y3,x,y),e3=edge(x3,y3,x1,y1,x,y);if((area>0&&e1>=0&&e2>=0&&e3>=0)||(area<0&&e1<=0&&e2<=0&&e3<=0))px(s,x,y,c);}
    return mp_const_none;
}
static mp_obj_t clip(size_t n,const mp_obj_t*a) {
    ssd_t*s=MP_OBJ_TO_PTR(a[0]);int x=mp_obj_get_int(a[1]),y=mp_obj_get_int(a[2]),w=mp_obj_get_int(a[3]),h=mp_obj_get_int(a[4]);
    if(w<0||h<0)mp_raise_ValueError(MP_ERROR_TEXT("clip size must be >= 0"));
    s->cx0=x<0?0:x;s->cy0=y<0?0:y;s->cx1=x+w>s->w?s->w:x+w;s->cy1=y+h>s->h?s->h:y+h;
    if (s->cx1 < s->cx0) s->cx1 = s->cx0;
    if (s->cy1 < s->cy0) s->cy1 = s->cy0;
    return mp_const_none;
}
static mp_obj_t reset_clip(mp_obj_t o){ssd_t*s=MP_OBJ_TO_PTR(o);s->cx0=0;s->cy0=0;s->cx1=s->w;s->cy1=s->h;return mp_const_none;}
static mp_obj_t scroll(size_t n,const mp_obj_t*a) {
    ssd_t*s=MP_OBJ_TO_PTR(a[0]);int dx=mp_obj_get_int(a[1]),dy=mp_obj_get_int(a[2]);uint8_t tmp[1024];memset(tmp,0,sizeof(tmp));
    for(int y=0;y<s->h;y++)for(int x=0;x<s->w;x++){int sx=x-dx,sy=y-dy;if(sx>=0&&sy>=0&&sx<s->w&&sy<s->h&&((s->fb[(sy>>3)*s->w+sx]>>(sy&7))&1))tmp[(y>>3)*s->w+x]|=(uint8_t)(1u<<(y&7));}
    memcpy(s->fb,tmp,s->w*s->h/8);mark_all(s);return mp_const_none;
}
/* bitmap format: 0=vertical LSB (native SSD1306), 1=horizontal MSB, 2=horizontal LSB */
static mp_obj_t bitmap(size_t n,const mp_obj_t*a) {
    ssd_t*s=MP_OBJ_TO_PTR(a[0]);int x=mp_obj_get_int(a[1]),y=mp_obj_get_int(a[2]),w=mp_obj_get_int(a[3]),h=mp_obj_get_int(a[4]);
    mp_buffer_info_t b;mp_get_buffer_raise(a[5],&b,MP_BUFFER_READ);int fmt=n>6?mp_obj_get_int(a[6]):0;bool c=n<8||mp_obj_is_true(a[7]);
    if(w<=0||h<=0||w>1024||h>1024||fmt<0||fmt>2)mp_raise_ValueError(MP_ERROR_TEXT("invalid bitmap dimensions/format"));
    size_t need=fmt==0?(size_t)w*((h+7)/8):(size_t)((w+7)/8)*h;
    if(b.len<need)mp_raise_ValueError(MP_ERROR_TEXT("bitmap buffer too small"));
    const uint8_t*p=b.buf;
    for(int yy=0;yy<h;yy++)for(int xx=0;xx<w;xx++){size_t i;uint8_t mask;
        if(fmt==0){i=(size_t)(yy>>3)*w+xx;mask=(uint8_t)(1u<<(yy&7));}
        else{i=(size_t)yy*((w+7)/8)+(xx>>3);mask=(uint8_t)(fmt==1?(0x80u>>(xx&7)):(1u<<(xx&7)));}
        if(p[i]&mask)px(s,x+xx,y+yy,c);
    }
    return mp_const_none;
}
static mp_obj_t xbm(size_t n,const mp_obj_t*a){mp_obj_t q[8]={a[0],a[1],a[2],a[3],a[4],a[5],mp_obj_new_int(2),n>6?a[6]:mp_const_true};return bitmap(8,q);}
static const uint8_t font[96][5]={
{0,0,0,0,0},{0,0,95,0,0},{0,7,0,7,0},{20,127,20,127,20},{36,42,127,42,18},{35,19,8,100,98},{54,73,85,34,80},{0,5,3,0,0},{0,28,34,65,0},{0,65,34,28,0},{20,8,62,8,20},{8,8,62,8,8},{0,80,48,0,0},{8,8,8,8,8},{0,96,96,0,0},{32,16,8,4,2},
{62,81,73,69,62},{0,66,127,64,0},{66,97,81,73,70},{33,65,69,75,49},{24,20,18,127,16},{39,69,69,69,57},{60,74,73,73,48},{1,113,9,5,3},{54,73,73,73,54},{6,73,73,41,30},{0,54,54,0,0},{0,86,54,0,0},{8,20,34,65,0},{20,20,20,20,20},{0,65,34,20,8},{2,1,81,9,6},
{50,73,121,65,62},{126,17,17,17,126},{127,73,73,73,54},{62,65,65,65,34},{127,65,65,34,28},{127,73,73,73,65},{127,9,9,9,1},{62,65,73,73,122},{127,8,8,8,127},{0,65,127,65,0},{32,64,65,63,1},{127,8,20,34,65},{127,64,64,64,64},{127,2,12,2,127},{127,4,8,16,127},{62,65,65,65,62},{127,9,9,9,6},{62,65,81,33,94},{127,9,25,41,70},{70,73,73,73,49},{1,1,127,1,1},{63,64,64,64,63},{31,32,64,32,31},{63,64,56,64,63},{99,20,8,20,99},{7,8,112,8,7},{97,81,73,69,67},{0,127,65,65,0},{2,4,8,16,32},{0,65,65,127,0},{4,2,1,2,4},{64,64,64,64,64},{0,1,2,4,0},
{32,84,84,84,120},{127,72,68,68,56},{56,68,68,68,32},{56,68,68,72,127},{56,84,84,84,24},{8,126,9,1,2},{12,82,82,82,62},{127,8,4,4,120},{0,68,125,64,0},{32,64,68,61,0},{127,16,40,68,0},{0,65,127,64,0},{124,4,24,4,120},{124,8,4,4,120},{56,68,68,68,56},{124,20,20,20,8},{8,20,20,24,124},{124,8,4,4,8},{72,84,84,84,32},{4,63,68,64,32},{60,64,64,32,124},{28,32,64,32,28},{60,64,48,64,60},{68,40,16,40,68},{12,80,80,80,60},{68,100,84,76,68},{0,8,54,65,0},{0,0,127,0,0},{0,65,54,8,0},{16,8,8,16,8},{0,6,9,9,6}};
static mp_obj_t textfn(size_t n,const mp_obj_t*a) {
    ssd_t*s=MP_OBJ_TO_PTR(a[0]);size_t l;const char*t=mp_obj_str_get_data(a[1],&l);
    int x=mp_obj_get_int(a[2]),y=mp_obj_get_int(a[3]);bool c=n<5||mp_obj_is_true(a[4]);int z=n>5?mp_obj_get_int(a[5]):1;
    if(z<1||z>8)mp_raise_ValueError(MP_ERROR_TEXT("text scale must be 1..8"));
    for(size_t k=0;k<l;k++){int ch=(uint8_t)t[k];if(ch<32||ch>127)ch='?';
        for(int i=0;i<5;i++){uint8_t col=font[ch-32][i];for(int j=0;j<7;j++)if(col&(1u<<j))for(int yy=0;yy<z;yy++)for(int xx=0;xx<z;xx++)px(s,x+i*z+xx,y+j*z+yy,c);}
        x+=6*z;if(x+5*z>=s->w){x=0;y+=8*z;}if(y+7*z>=s->h)break;
    }return mp_const_none;
}
static mp_obj_t text_width(size_t n,const mp_obj_t*a){size_t l;mp_obj_str_get_data(a[1],&l);int z=n>2?mp_obj_get_int(a[2]):1;if(z<1||z>8)mp_raise_ValueError(MP_ERROR_TEXT("text scale must be 1..8"));return mp_obj_new_int(l?((int)l*6-1)*z:0);}
static mp_obj_t contrast(mp_obj_t o,mp_obj_t v){int c=mp_obj_get_int(v);if(c<0||c>255)mp_raise_ValueError(MP_ERROR_TEXT("0..255"));ssd_t*s=MP_OBJ_TO_PTR(o);cmd(s,0x81);cmd(s,c);return mp_const_none;}
static mp_obj_t invert(mp_obj_t o,mp_obj_t v){cmd(MP_OBJ_TO_PTR(o),mp_obj_is_true(v)?0xa7:0xa6);return mp_const_none;}
static mp_obj_t power(mp_obj_t o,mp_obj_t v){cmd(MP_OBJ_TO_PTR(o),mp_obj_is_true(v)?0xaf:0xae);return mp_const_none;}
static mp_obj_t status(mp_obj_t o){ssd_t*s=MP_OBJ_TO_PTR(o);mp_obj_t d=mp_obj_new_dict(0);mp_obj_dict_store(d,MP_OBJ_NEW_QSTR(MP_QSTR_width),mp_obj_new_int(s->w));mp_obj_dict_store(d,MP_OBJ_NEW_QSTR(MP_QSTR_height),mp_obj_new_int(s->h));mp_obj_dict_store(d,MP_OBJ_NEW_QSTR(MP_QSTR_dirty_pages),mp_obj_new_int(s->dirty));mp_obj_dict_store(d,MP_OBJ_NEW_QSTR(MP_QSTR_ready),mp_obj_new_bool(s->ready));return d;}

static MP_DEFINE_CONST_FUN_OBJ_1(init_obj,init);
static MP_DEFINE_CONST_FUN_OBJ_1(show_obj,show);
static MP_DEFINE_CONST_FUN_OBJ_1(clear_obj,clear);
static MP_DEFINE_CONST_FUN_OBJ_2(fill_obj,fill);
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(pixel_obj,3,4,pixel);
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(line_obj,5,6,line);
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(rect_obj,5,7,rect);
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(circle_obj,4,5,circle);
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(fill_circle_obj,4,5,fill_circle);
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(triangle_obj,7,9,triangle);
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(clip_obj,5,5,clip);
static MP_DEFINE_CONST_FUN_OBJ_1(reset_clip_obj,reset_clip);
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(scroll_obj,3,3,scroll);
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(bitmap_obj,6,8,bitmap);
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(xbm_obj,6,7,xbm);
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(text_obj,4,6,textfn);
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(text_width_obj,2,3,text_width);
static MP_DEFINE_CONST_FUN_OBJ_2(contrast_obj,contrast);
static MP_DEFINE_CONST_FUN_OBJ_2(invert_obj,invert);
static MP_DEFINE_CONST_FUN_OBJ_2(power_obj,power);
static MP_DEFINE_CONST_FUN_OBJ_1(status_obj,status);

static const mp_rom_map_elem_t locals[] = {
{MP_ROM_QSTR(MP_QSTR_init),MP_ROM_PTR(&init_obj)},
{MP_ROM_QSTR(MP_QSTR_show),MP_ROM_PTR(&show_obj)},
{MP_ROM_QSTR(MP_QSTR_clear),MP_ROM_PTR(&clear_obj)},
{MP_ROM_QSTR(MP_QSTR_fill),MP_ROM_PTR(&fill_obj)},
{MP_ROM_QSTR(MP_QSTR_pixel),MP_ROM_PTR(&pixel_obj)},
{MP_ROM_QSTR(MP_QSTR_draw_pixel),MP_ROM_PTR(&pixel_obj)},
{MP_ROM_QSTR(MP_QSTR_line),MP_ROM_PTR(&line_obj)},
{MP_ROM_QSTR(MP_QSTR_draw_line),MP_ROM_PTR(&line_obj)},
{MP_ROM_QSTR(MP_QSTR_rect),MP_ROM_PTR(&rect_obj)},
{MP_ROM_QSTR(MP_QSTR_draw_rect),MP_ROM_PTR(&rect_obj)},
{MP_ROM_QSTR(MP_QSTR_circle),MP_ROM_PTR(&circle_obj)},
{MP_ROM_QSTR(MP_QSTR_draw_circle),MP_ROM_PTR(&circle_obj)},
{MP_ROM_QSTR(MP_QSTR_fill_circle),MP_ROM_PTR(&fill_circle_obj)},
{MP_ROM_QSTR(MP_QSTR_triangle),MP_ROM_PTR(&triangle_obj)},
{MP_ROM_QSTR(MP_QSTR_draw_triangle),MP_ROM_PTR(&triangle_obj)},
{MP_ROM_QSTR(MP_QSTR_set_clip),MP_ROM_PTR(&clip_obj)},
{MP_ROM_QSTR(MP_QSTR_reset_clip),MP_ROM_PTR(&reset_clip_obj)},
{MP_ROM_QSTR(MP_QSTR_scroll),MP_ROM_PTR(&scroll_obj)},
{MP_ROM_QSTR(MP_QSTR_draw_bitmap),MP_ROM_PTR(&bitmap_obj)},
{MP_ROM_QSTR(MP_QSTR_draw_xbm),MP_ROM_PTR(&xbm_obj)},
{MP_ROM_QSTR(MP_QSTR_text),MP_ROM_PTR(&text_obj)},
{MP_ROM_QSTR(MP_QSTR_draw_string),MP_ROM_PTR(&text_obj)},
{MP_ROM_QSTR(MP_QSTR_text_width),MP_ROM_PTR(&text_width_obj)},
{MP_ROM_QSTR(MP_QSTR_contrast),MP_ROM_PTR(&contrast_obj)},
{MP_ROM_QSTR(MP_QSTR_invert),MP_ROM_PTR(&invert_obj)},
{MP_ROM_QSTR(MP_QSTR_power),MP_ROM_PTR(&power_obj)},
{MP_ROM_QSTR(MP_QSTR_status),MP_ROM_PTR(&status_obj)},
};
static MP_DEFINE_CONST_DICT(methods,locals);
MP_DEFINE_CONST_OBJ_TYPE(ssd_type,MP_QSTR_SSD1306,MP_TYPE_FLAG_NONE,make_new,make,locals_dict,&methods);
static const mp_rom_map_elem_t globals[] = {
{MP_ROM_QSTR(MP_QSTR___name__),MP_ROM_QSTR(MP_QSTR_oled)},
{MP_ROM_QSTR(MP_QSTR_SSD1306),MP_ROM_PTR(&ssd_type)},
{MP_ROM_QSTR(MP_QSTR_WHITE),MP_ROM_INT(1)},
{MP_ROM_QSTR(MP_QSTR_BLACK),MP_ROM_INT(0)},
{MP_ROM_QSTR(MP_QSTR_BITMAP_VLSB),MP_ROM_INT(0)},
{MP_ROM_QSTR(MP_QSTR_BITMAP_HMSB),MP_ROM_INT(1)},
{MP_ROM_QSTR(MP_QSTR_BITMAP_HLSB),MP_ROM_INT(2)},
{MP_ROM_QSTR(MP_QSTR_status),MP_ROM_QSTR(MP_QSTR_native_graphics_ready)},
};
static MP_DEFINE_CONST_DICT(module_globals,globals);
const mp_obj_module_t oled_user_cmodule={.base={&mp_type_module},.globals=(mp_obj_dict_t*)&module_globals};
MP_REGISTER_MODULE(MP_QSTR_oled,oled_user_cmodule);
