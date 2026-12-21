#include <string.h>
#include "py/runtime.h"
#include "py/objstr.h"
#include "py/objlist.h"
/* Protocol codec primitives. Transport/client/server API is layered on this core. */
static uint16_t crc(const uint8_t*p,size_t n){uint16_t c=0xffff;while(n--){c^=*p++;for(int i=0;i<8;i++)c=(c&1)?(c>>1)^0xa001:c>>1;}return c;}
static mp_obj_t crcfn(mp_obj_t o){mp_buffer_info_t b;mp_get_buffer_raise(o,&b,MP_BUFFER_READ);return mp_obj_new_int(crc(b.buf,b.len));}
static MP_DEFINE_CONST_FUN_OBJ_1(crc_obj,crcfn);
static mp_obj_t addcrc(mp_obj_t o){mp_buffer_info_t b;mp_get_buffer_raise(o,&b,MP_BUFFER_READ);vstr_t v;vstr_init_len(&v,b.len+2);memcpy(v.buf,b.buf,b.len);uint16_t c=crc(b.buf,b.len);v.buf[b.len]=c;v.buf[b.len+1]=c>>8;mp_obj_t r=mp_obj_new_bytes((byte*)v.buf,b.len+2);vstr_clear(&v);return r;}
static MP_DEFINE_CONST_FUN_OBJ_1(addcrc_obj,addcrc);
static mp_obj_t valid(mp_obj_t o){mp_buffer_info_t b;mp_get_buffer_raise(o,&b,MP_BUFFER_READ);if(b.len<4)return mp_const_false;uint16_t c=crc(b.buf,b.len-2);return mp_obj_new_bool(((uint8_t*)b.buf)[b.len-2]==(uint8_t)c&&((uint8_t*)b.buf)[b.len-1]==(uint8_t)(c>>8));}
static MP_DEFINE_CONST_FUN_OBJ_1(valid_obj,valid);
static mp_obj_t readreq(size_t n,const mp_obj_t*a){int u=mp_obj_get_int(a[0]),f=mp_obj_get_int(a[1]),ad=mp_obj_get_int(a[2]),q=mp_obj_get_int(a[3]);if(u<0||u>247||ad<0||ad>65535||q<1||q>(f<=2?2000:125)||ad+q>65536||(f<1||f>4))mp_raise_ValueError(MP_ERROR_TEXT("invalid read request"));uint8_t p[8]={u,f,ad>>8,ad,q>>8,q};uint16_t c=crc(p,6);p[6]=c;p[7]=c>>8;return mp_obj_new_bytes(p,8);}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(readreq_obj,4,4,readreq);
static mp_obj_t writereg(size_t n,const mp_obj_t*a){int u=mp_obj_get_int(a[0]),f=mp_obj_get_int(a[1]),ad=mp_obj_get_int(a[2]),v=mp_obj_get_int(a[3]);if(u<0||u>247||ad<0||ad>65535||v<0||v>65535||(f!=5&&f!=6)||(f==5&&v!=0&&v!=0xff00))mp_raise_ValueError(MP_ERROR_TEXT("invalid write request"));uint8_t p[8]={u,f,ad>>8,ad,v>>8,v};uint16_t c=crc(p,6);p[6]=c;p[7]=c>>8;return mp_obj_new_bytes(p,8);}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(writereg_obj,4,4,writereg);
static mp_obj_t mbap(size_t n,const mp_obj_t*a){int id=mp_obj_get_int(a[0]),u=mp_obj_get_int(a[1]);mp_buffer_info_t b;mp_get_buffer_raise(a[2],&b,MP_BUFFER_READ);if(id<0||id>65535||u<0||u>255||b.len<1||b.len>253)mp_raise_ValueError(MP_ERROR_TEXT("invalid MBAP"));uint8_t p[260]={id>>8,id,0,0,(b.len+1)>>8,b.len+1,u};memcpy(p+7,b.buf,b.len);return mp_obj_new_bytes(p,b.len+7);}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(mbap_obj,3,3,mbap);
static mp_obj_t parse_regs(mp_obj_t o){mp_buffer_info_t b;mp_get_buffer_raise(o,&b,MP_BUFFER_READ);uint8_t*p=b.buf;if(b.len<3||(p[0]!=3&&p[0]!=4)||p[2]+3!=b.len||(p[2]&1))mp_raise_ValueError(MP_ERROR_TEXT("invalid register PDU"));mp_obj_t l=mp_obj_new_list(0,NULL);for(int i=3;i<b.len;i+=2)mp_obj_list_append(l,mp_obj_new_int((p[i]<<8)|p[i+1]));return l;}
static MP_DEFINE_CONST_FUN_OBJ_1(parse_obj,parse_regs);
static const mp_rom_map_elem_t globals[]={{MP_ROM_QSTR(MP_QSTR___name__),MP_ROM_QSTR(MP_QSTR_modbus)},{MP_ROM_QSTR(MP_QSTR_crc16),MP_ROM_PTR(&crc_obj)},{MP_ROM_QSTR(MP_QSTR_rtu_append_crc),MP_ROM_PTR(&addcrc_obj)},{MP_ROM_QSTR(MP_QSTR_validate_rtu),MP_ROM_PTR(&valid_obj)},{MP_ROM_QSTR(MP_QSTR_read_request),MP_ROM_PTR(&readreq_obj)},{MP_ROM_QSTR(MP_QSTR_write_single),MP_ROM_PTR(&writereg_obj)},{MP_ROM_QSTR(MP_QSTR_tcp_mbap),MP_ROM_PTR(&mbap_obj)},{MP_ROM_QSTR(MP_QSTR_parse_registers),MP_ROM_PTR(&parse_obj)},{MP_ROM_QSTR(MP_QSTR_status),MP_ROM_QSTR(MP_QSTR_protocol_codec_ready)}};
static MP_DEFINE_CONST_DICT(dict,globals);const mp_obj_module_t modbus_user_cmodule={.base={&mp_type_module},.globals=(mp_obj_dict_t*)&dict};MP_REGISTER_MODULE(MP_QSTR_modbus,modbus_user_cmodule);
