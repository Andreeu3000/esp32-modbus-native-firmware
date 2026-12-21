#include <string.h>
#include <stdlib.h>
#include "py/runtime.h"
#include "py/objstr.h"

/* SSD1306 driver. Pass an existing machine.I2C object; bus ownership stays with MicroPython. */
typedef struct { mp_obj_base_t base; mp_obj_t i2c, addr; uint16_t w,h; bool ready; uint8_t fb[1024]; } ssd_t;
static void tx(ssd_t*s,uint8_t ctl,const uint8_t*p,size_t n){
 vstr_t v;vstr_init_len(&v,n+1);v.buf[0]=ctl;if(n)memcpy(v.buf+1,p,n);
 mp_obj_t d[2];mp_load_method(s->i2c,MP_QSTR_writeto,d);mp_obj_t a[4]={d[0],d[1],s->addr,mp_obj_new_bytes((byte*)v.buf,n+1)};mp_call_method_n_kw(2,0,a);vstr_clear(&v);
}
static void cmd(ssd_t*s,uint8_t c){tx(s,0,&c,1);}
static void px(ssd_t*s,int x,int y,bool c){if(x<0||y<0||x>=s->w||y>=s->h)return;uint8_t*m=&s->fb[(y>>3)*s->w+x],b=1<<(y&7);if(c)*m|=b;else *m&=~b;}
static mp_obj_t make(const mp_obj_type_t*t,size_t n,size_t k,const mp_obj_t*a){
 enum{I2C,ADDR,W,H};static const mp_arg_t al[]={{MP_QSTR_i2c,MP_ARG_REQUIRED|MP_ARG_OBJ,{.u_obj=MP_OBJ_NULL}},{MP_QSTR_address,MP_ARG_INT,{.u_int=0x3c}},{MP_QSTR_width,MP_ARG_INT,{.u_int=128}},{MP_QSTR_height,MP_ARG_INT,{.u_int=64}}};
 mp_arg_val_t v[4];mp_arg_parse_all_kw_array(n,k,a,4,al,v);
 if(v[W].u_int!=128||(v[H].u_int!=32&&v[H].u_int!=64))mp_raise_ValueError(MP_ERROR_TEXT("only 128x32/64 supported"));
 ssd_t*s=mp_obj_malloc(ssd_t,t);s->i2c=v[I2C].u_obj;s->addr=mp_obj_new_int(v[ADDR].u_int);s->w=128;s->h=v[H].u_int;s->ready=false;memset(s->fb,0,1024);return MP_OBJ_FROM_PTR(s);
}
static mp_obj_t init(mp_obj_t o){ssd_t*s=MP_OBJ_TO_PTR(o);uint8_t a[]={0xae,0xd5,0x80,0xa8,(uint8_t)(s->h-1),0xd3,0,0x40,0x8d,0x14,0x20,0,0xa1,0xc8,0xda,(uint8_t)(s->h==64?0x12:0x02),0x81,0x7f,0xd9,0xf1,0xdb,0x40,0xa4,0xa6,0x2e,0xaf};for(size_t i=0;i<sizeof(a);i++)cmd(s,a[i]);s->ready=true;memset(s->fb,0,1024);return mp_const_true;}
static mp_obj_t show(mp_obj_t o){ssd_t*s=MP_OBJ_TO_PTR(o);if(!s->ready)mp_raise_msg(&mp_type_OSError,MP_ERROR_TEXT("call init first"));cmd(s,0x21);cmd(s,0);cmd(s,127);cmd(s,0x22);cmd(s,0);cmd(s,s->h/8-1);tx(s,0x40,s->fb,128*s->h/8);return mp_const_none;}
static mp_obj_t fill(mp_obj_t o,mp_obj_t c){ssd_t*s=MP_OBJ_TO_PTR(o);memset(s->fb,mp_obj_is_true(c)?255:0,128*s->h/8);return mp_const_none;}
static mp_obj_t pixel(size_t n,const mp_obj_t*a){ssd_t*s=MP_OBJ_TO_PTR(a[0]);int x=mp_obj_get_int(a[1]),y=mp_obj_get_int(a[2]);if(n==3)return mp_obj_new_bool(x>=0&&y>=0&&x<s->w&&y<s->h&&(s->fb[(y>>3)*s->w+x]>>(y&7)&1));px(s,x,y,mp_obj_is_true(a[3]));return mp_const_none;}
static mp_obj_t line(size_t n,const mp_obj_t*a){ssd_t*s=MP_OBJ_TO_PTR(a[0]);int x=mp_obj_get_int(a[1]),y=mp_obj_get_int(a[2]),X=mp_obj_get_int(a[3]),Y=mp_obj_get_int(a[4]);bool c=n<6||mp_obj_is_true(a[5]);int dx=abs(X-x),sx=x<X?1:-1,dy=-abs(Y-y),sy=y<Y?1:-1,e=dx+dy;for(;;){px(s,x,y,c);if(x==X&&y==Y)break;int q=2*e;if(q>=dy)e+=dy,x+=sx;if(q<=dx)e+=dx,y+=sy;}return mp_const_none;}
static mp_obj_t rect(size_t n,const mp_obj_t*a){ssd_t*s=MP_OBJ_TO_PTR(a[0]);int x=mp_obj_get_int(a[1]),y=mp_obj_get_int(a[2]),w=mp_obj_get_int(a[3]),h=mp_obj_get_int(a[4]);bool f=n>5&&mp_obj_is_true(a[5]),c=n<7||mp_obj_is_true(a[6]);if(w<=0||h<=0)return mp_const_none;for(int j=0;j<h;j++)for(int i=0;i<w;i++)if(f||i==0||j==0||i==w-1||j==h-1)px(s,x+i,y+j,c);return mp_const_none;}
static const uint8_t font[96][5]={
{0,0,0,0,0},{0,0,95,0,0},{0,7,0,7,0},{20,127,20,127,20},{36,42,127,42,18},{35,19,8,100,98},{54,73,85,34,80},{0,5,3,0,0},{0,28,34,65,0},{0,65,34,28,0},{20,8,62,8,20},{8,8,62,8,8},{0,80,48,0,0},{8,8,8,8,8},{0,96,96,0,0},{32,16,8,4,2},
{62,81,73,69,62},{0,66,127,64,0},{66,97,81,73,70},{33,65,69,75,49},{24,20,18,127,16},{39,69,69,69,57},{60,74,73,73,48},{1,113,9,5,3},{54,73,73,73,54},{6,73,73,41,30},{0,54,54,0,0},{0,86,54,0,0},{8,20,34,65,0},{20,20,20,20,20},{0,65,34,20,8},{2,1,81,9,6},
{50,73,121,65,62},{126,17,17,17,126},{127,73,73,73,54},{62,65,65,65,34},{127,65,65,34,28},{127,73,73,73,65},{127,9,9,9,1},{62,65,73,73,122},{127,8,8,8,127},{0,65,127,65,0},{32,64,65,63,1},{127,8,20,34,65},{127,64,64,64,64},{127,2,12,2,127},{127,4,8,16,127},{62,65,65,65,62},{127,9,9,9,6},{62,65,81,33,94},{127,9,25,41,70},{70,73,73,73,49},{1,1,127,1,1},{63,64,64,64,63},{31,32,64,32,31},{63,64,56,64,63},{99,20,8,20,99},{7,8,112,8,7},{97,81,73,69,67},{0,127,65,65,0},{2,4,8,16,32},{0,65,65,127,0},{4,2,1,2,4},{64,64,64,64,64},{0,1,2,4,0},
{32,84,84,84,120},{127,72,68,68,56},{56,68,68,68,32},{56,68,68,72,127},{56,84,84,84,24},{8,126,9,1,2},{12,82,82,82,62},{127,8,4,4,120},{0,68,125,64,0},{32,64,68,61,0},{127,16,40,68,0},{0,65,127,64,0},{124,4,24,4,120},{124,8,4,4,120},{56,68,68,68,56},{124,20,20,20,8},{8,20,20,24,124},{124,8,4,4,8},{72,84,84,84,32},{4,63,68,64,32},{60,64,64,32,124},{28,32,64,32,28},{60,64,48,64,60},{68,40,16,40,68},{12,80,80,80,60},{68,100,84,76,68},{0,8,54,65,0},{0,0,127,0,0},{0,65,54,8,0},{16,8,8,16,8},{0,6,9,9,6}};
static mp_obj_t textfn(size_t n,const mp_obj_t*a){ssd_t*s=MP_OBJ_TO_PTR(a[0]);size_t l;const char*t=mp_obj_str_get_data(a[1],&l);int x=mp_obj_get_int(a[2]),y=mp_obj_get_int(a[3]);bool c=n<5||mp_obj_is_true(a[4]);for(size_t k=0;k<l;k++){int ch=(uint8_t)t[k];if(ch<32||ch>127)ch='?';for(int i=0;i<5;i++)for(int j=0;j<7;j++)if(font[ch-32][i]>>j&1)px(s,x+i,y+j,c);x+=6;if(x+5>=s->w)x=0,y+=8;if(y+7>=s->h)break;}return mp_const_none;}
static mp_obj_t contrast(mp_obj_t o,mp_obj_t v){int c=mp_obj_get_int(v);if(c<0||c>255)mp_raise_ValueError(MP_ERROR_TEXT("0..255"));ssd_t*s=MP_OBJ_TO_PTR(o);cmd(s,0x81);cmd(s,c);return mp_const_none;}
static mp_obj_t invert(mp_obj_t o,mp_obj_t v){cmd(MP_OBJ_TO_PTR(o),mp_obj_is_true(v)?0xa7:0xa6);return mp_const_none;}
static mp_obj_t power(mp_obj_t o,mp_obj_t v){cmd(MP_OBJ_TO_PTR(o),mp_obj_is_true(v)?0xaf:0xae);return mp_const_none;}
static MP_DEFINE_CONST_FUN_OBJ_1(init_obj,init);static MP_DEFINE_CONST_FUN_OBJ_1(show_obj,show);static MP_DEFINE_CONST_FUN_OBJ_2(fill_obj,fill);
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(pixel_obj,3,4,pixel);static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(line_obj,5,6,line);static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(rect_obj,5,7,rect);static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(text_obj,4,5,textfn);
static MP_DEFINE_CONST_FUN_OBJ_2(contrast_obj,contrast);static MP_DEFINE_CONST_FUN_OBJ_2(invert_obj,invert);static MP_DEFINE_CONST_FUN_OBJ_2(power_obj,power);
static const mp_rom_map_elem_t locals[]={{MP_ROM_QSTR(MP_QSTR_init),MP_ROM_PTR(&init_obj)},{MP_ROM_QSTR(MP_QSTR_show),MP_ROM_PTR(&show_obj)},{MP_ROM_QSTR(MP_QSTR_fill),MP_ROM_PTR(&fill_obj)},{MP_ROM_QSTR(MP_QSTR_pixel),MP_ROM_PTR(&pixel_obj)},{MP_ROM_QSTR(MP_QSTR_line),MP_ROM_PTR(&line_obj)},{MP_ROM_QSTR(MP_QSTR_rect),MP_ROM_PTR(&rect_obj)},{MP_ROM_QSTR(MP_QSTR_text),MP_ROM_PTR(&text_obj)},{MP_ROM_QSTR(MP_QSTR_contrast),MP_ROM_PTR(&contrast_obj)},{MP_ROM_QSTR(MP_QSTR_invert),MP_ROM_PTR(&invert_obj)},{MP_ROM_QSTR(MP_QSTR_power),MP_ROM_PTR(&power_obj)}};
static MP_DEFINE_CONST_DICT(methods,locals);MP_DEFINE_CONST_OBJ_TYPE(ssd_type,MP_QSTR_SSD1306,MP_TYPE_FLAG_NONE,make_new,make,locals_dict,&methods);
static const mp_rom_map_elem_t globals[]={{MP_ROM_QSTR(MP_QSTR___name__),MP_ROM_QSTR(MP_QSTR_oled)},{MP_ROM_QSTR(MP_QSTR_SSD1306),MP_ROM_PTR(&ssd_type)},{MP_ROM_QSTR(MP_QSTR_status),MP_ROM_QSTR(MP_QSTR_driver_port_in_progress)}};
static MP_DEFINE_CONST_DICT(module_globals,globals);const mp_obj_module_t oled_user_cmodule={.base={&mp_type_module},.globals=(mp_obj_dict_t*)&module_globals};MP_REGISTER_MODULE(MP_QSTR_oled,oled_user_cmodule);
