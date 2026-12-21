#include <string.h>
#include "py/runtime.h"
#include "py/mpthread.h"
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

/* Native synchronous Modbus/TCP transport (lwIP sockets). */
#include "lwip/sockets.h"
#include "lwip/netdb.h"
#include "lwip/inet.h"
#include <errno.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/time.h>

static int mb_send_all(int fd,const uint8_t *p,size_t n){while(n){int k=send(fd,p,n,0);if(k<=0)return -1;p+=k;n-=k;}return 0;}
static int mb_recv_all(int fd,uint8_t *p,size_t n){while(n){int k=recv(fd,p,n,0);if(k<=0)return -1;p+=k;n-=k;}return 0;}
static int mb_tcp_exchange(const char *host,int port,int unit,const uint8_t *pdu,size_t plen,int timeout,uint8_t *out,size_t *outlen){
 if(port<1||port>65535||unit<0||unit>255||plen<1||plen>253||timeout<1)return -2;
 char ps[6];snprintf(ps,sizeof(ps),"%d",port);struct addrinfo hints={0},*res=NULL;hints.ai_family=AF_UNSPEC;hints.ai_socktype=SOCK_STREAM;
 if(getaddrinfo(host,ps,&hints,&res)!=0||!res)return -3;
 int fd=socket(res->ai_family,res->ai_socktype,res->ai_protocol);if(fd<0){freeaddrinfo(res);return -4;}
 struct timeval tv={timeout/1000,(timeout%1000)*1000};setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&tv,sizeof(tv));setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&tv,sizeof(tv));
 if(connect(fd,res->ai_addr,res->ai_addrlen)<0){close(fd);freeaddrinfo(res);return -5;}freeaddrinfo(res);
 static uint16_t tid=0;uint16_t id=++tid;uint8_t h[7]={(uint8_t)(id>>8),(uint8_t)id,0,0,(uint8_t)((plen+1)>>8),(uint8_t)(plen+1),(uint8_t)unit};
 int rc=-6;if(mb_send_all(fd,h,7)||mb_send_all(fd,pdu,plen))goto done;
 uint8_t rh[7];if(mb_recv_all(fd,rh,7))goto done;
 uint16_t rid=(rh[0]<<8)|rh[1],len=(rh[4]<<8)|rh[5];
 if(rid!=id||rh[2]||rh[3]||rh[6]!=unit||len<2||len>254) {rc=-7;goto done;}
 if (mb_recv_all(fd, out, len - 1)) {
        goto done;
    }
    *outlen = len - 1;
    rc = 0;
 done:close(fd);return rc;
}
/* Network calls may block; release the VM GIL so REPL/other threads stay alive. */
static int mb_tcp_exchange_vm_safe(const char *host,int port,int unit,const uint8_t *pdu,size_t plen,int timeout,uint8_t *out,size_t *outlen){
    int rc;
    MP_THREAD_GIL_EXIT();
    rc = mb_tcp_exchange(host,port,unit,pdu,plen,timeout,out,outlen);
    MP_THREAD_GIL_ENTER();
    return rc;
}
static void mb_tcp_error(int rc){if(rc==-5)mp_raise_OSError(ECONNREFUSED);if(rc==-6)mp_raise_OSError(ETIMEDOUT);if(rc==-3||rc==-4)mp_raise_OSError(EHOSTUNREACH);mp_raise_ValueError(MP_ERROR_TEXT("Modbus TCP transport/protocol error"));}
static mp_obj_t tcp_read(size_t n,const mp_obj_t*a){
 const char *host=mp_obj_str_get_str(a[0]);int port=mp_obj_get_int(a[1]),unit=mp_obj_get_int(a[2]),f=mp_obj_get_int(a[3]),ad=mp_obj_get_int(a[4]),q=mp_obj_get_int(a[5]),to=n>6?mp_obj_get_int(a[6]):2000;
 if((f!=1&&f!=2&&f!=3&&f!=4)||unit<0||unit>255||ad<0||ad>65535||q<1||q>(f<=2?2000:125)||ad+q>65536)mp_raise_ValueError(MP_ERROR_TEXT("invalid Modbus read"));
 uint8_t pdu[5]={f,ad>>8,ad,q>>8,q},resp[254];size_t rn=0;int rc=mb_tcp_exchange_vm_safe(host,port,unit,pdu,5,to,resp,&rn);if(rc)mb_tcp_error(rc);
 if(rn==2&&resp[0]==(f|0x80)){mp_raise_msg_varg(&mp_type_OSError,MP_ERROR_TEXT("Modbus exception %d"),resp[1]);}
 if(rn<2||resp[0]!=f||resp[1]+2!=rn)mp_raise_ValueError(MP_ERROR_TEXT("invalid Modbus response"));
 if(f==3||f==4){if(resp[1]!=q*2)mp_raise_ValueError(MP_ERROR_TEXT("wrong register byte count"));mp_obj_t l=mp_obj_new_list(0,NULL);for(int i=2;i<rn;i+=2)mp_obj_list_append(l,MP_OBJ_NEW_SMALL_INT((resp[i]<<8)|resp[i+1]));return l;}
 if (resp[1] != (q + 7) / 8) {
        mp_raise_ValueError(MP_ERROR_TEXT("wrong bit byte count"));
    }
    mp_obj_t l = mp_obj_new_list(0, NULL);
    for (int i = 0; i < q; i++) {
        mp_obj_list_append(l, mp_obj_new_bool((resp[2 + i / 8] >> (i % 8)) & 1));
    }
    return l;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(tcp_read_obj,6,7,tcp_read);
static mp_obj_t tcp_write(size_t n,const mp_obj_t*a){
 const char *host=mp_obj_str_get_str(a[0]);int port=mp_obj_get_int(a[1]),unit=mp_obj_get_int(a[2]),f=mp_obj_get_int(a[3]),ad=mp_obj_get_int(a[4]),v=mp_obj_get_int(a[5]),to=n>6?mp_obj_get_int(a[6]):2000;
 if((f!=5&&f!=6)||unit<0||unit>255||ad<0||ad>65535||v<0||v>65535||(f==5&&v!=0&&v!=0xff00))mp_raise_ValueError(MP_ERROR_TEXT("invalid Modbus write"));
 uint8_t pdu[5]={f,ad>>8,ad,v>>8,v},resp[254];size_t rn=0;int rc=mb_tcp_exchange_vm_safe(host,port,unit,pdu,5,to,resp,&rn);if(rc)mb_tcp_error(rc);
 if (rn == 2 && resp[0] == (f | 0x80)) {
        mp_raise_ValueError(MP_ERROR_TEXT("Modbus exception response"));
    }
    if (rn != 5 || memcmp(resp, pdu, 5)) {
        mp_raise_ValueError(MP_ERROR_TEXT("write response mismatch"));
    }
    return mp_const_true;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(tcp_write_obj,6,7,tcp_write);

static const mp_rom_map_elem_t globals[]={{MP_ROM_QSTR(MP_QSTR___name__),MP_ROM_QSTR(MP_QSTR_modbus)},{MP_ROM_QSTR(MP_QSTR_crc16),MP_ROM_PTR(&crc_obj)},{MP_ROM_QSTR(MP_QSTR_rtu_append_crc),MP_ROM_PTR(&addcrc_obj)},{MP_ROM_QSTR(MP_QSTR_validate_rtu),MP_ROM_PTR(&valid_obj)},{MP_ROM_QSTR(MP_QSTR_read_request),MP_ROM_PTR(&readreq_obj)},{MP_ROM_QSTR(MP_QSTR_write_single),MP_ROM_PTR(&writereg_obj)},{MP_ROM_QSTR(MP_QSTR_tcp_mbap),MP_ROM_PTR(&mbap_obj)},{MP_ROM_QSTR(MP_QSTR_parse_registers),MP_ROM_PTR(&parse_obj)},{MP_ROM_QSTR(MP_QSTR_tcp_read),MP_ROM_PTR(&tcp_read_obj)},{MP_ROM_QSTR(MP_QSTR_tcp_write),MP_ROM_PTR(&tcp_write_obj)},{MP_ROM_QSTR(MP_QSTR_status),MP_ROM_QSTR(MP_QSTR_tcp_client_codec_ready)}};
static MP_DEFINE_CONST_DICT(dict,globals);const mp_obj_module_t modbus_user_cmodule={.base={&mp_type_module},.globals=(mp_obj_dict_t*)&dict};MP_REGISTER_MODULE(MP_QSTR_modbus,modbus_user_cmodule);
