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
#include <fcntl.h>
#include "esp_timer.h"
#include <errno.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/select.h>

#define MB_TCP_MAX_TIMEOUT_MS 60000
enum { MB_OK=0, MB_E_ARGUMENT=-2, MB_E_DNS=-3, MB_E_SOCKET=-4,
       MB_E_CONNECT=-5, MB_E_TIMEOUT=-6, MB_E_PROTOCOL=-7, MB_E_IO=-8 };

static int64_t mb_now_ms(void) { return esp_timer_get_time() / 1000; }

static int mb_wait_socket(int fd, bool wr, int64_t deadline) {
    for (;;) {
        int64_t left = deadline - mb_now_ms();
        if (left <= 0) return MB_E_TIMEOUT;
        fd_set r, w;
        FD_ZERO(&r); FD_ZERO(&w);
        if (wr) FD_SET(fd, &w); else FD_SET(fd, &r);
        struct timeval tv = { .tv_sec=left/1000, .tv_usec=(left%1000)*1000 };
        int n = select(fd+1, &r, &w, NULL, &tv);
        if (n > 0) return 0;
        if (n == 0) return MB_E_TIMEOUT;
        if (errno != EINTR) return MB_E_IO;
    }
}
static int mb_send_all(int fd,const uint8_t *p,size_t n,int64_t deadline) {
    while(n) {
        int rc=mb_wait_socket(fd,true,deadline); if(rc) return rc;
        int k=send(fd,p,n,0);
        if(k>0){p+=k;n-=(size_t)k;continue;}
        if(k<0&&(errno==EINTR||errno==EAGAIN||errno==EWOULDBLOCK))continue;
        return MB_E_IO;
    }
    return 0;
}
static int mb_recv_all(int fd,uint8_t *p,size_t n,int64_t deadline) {
    while(n) {
        int rc=mb_wait_socket(fd,false,deadline); if(rc) return rc;
        int k=recv(fd,p,n,0);
        if(k>0){p+=k;n-=(size_t)k;continue;}
        if(k<0&&(errno==EINTR||errno==EAGAIN||errno==EWOULDBLOCK))continue;
        return MB_E_IO;
    }
    return 0;
}
static int mb_tcp_exchange(const char *host,int port,int unit,const uint8_t *pdu,
    size_t plen,int timeout,uint8_t *out,size_t *outlen) {
    if(!host||!host[0]||port<1||port>65535||unit<0||unit>255||
       plen<1||plen>253||timeout<1||timeout>MB_TCP_MAX_TIMEOUT_MS) return MB_E_ARGUMENT;
    char service[6]; snprintf(service,sizeof(service),"%d",port);
    struct addrinfo hints={0},*res=NULL;
    hints.ai_family=AF_UNSPEC; hints.ai_socktype=SOCK_STREAM; hints.ai_protocol=IPPROTO_TCP;
    /* Called with the MicroPython GIL released. */
    if(getaddrinfo(host,service,&hints,&res)!=0||!res){if(res)freeaddrinfo(res);return MB_E_DNS;}
    int fd=-1,rc=MB_E_SOCKET;
    int64_t deadline=mb_now_ms()+timeout;
    fd=socket(res->ai_family,res->ai_socktype,res->ai_protocol);
    if(fd<0)goto cleanup;
    int flags=fcntl(fd,F_GETFL,0);
    if(flags<0||fcntl(fd,F_SETFL,flags|O_NONBLOCK)<0)goto cleanup;
    if(connect(fd,res->ai_addr,res->ai_addrlen)<0){
        if(errno!=EINPROGRESS&&errno!=EWOULDBLOCK){rc=MB_E_CONNECT;goto cleanup;}
        rc=mb_wait_socket(fd,true,deadline);if(rc)goto cleanup;
        int err=0;socklen_t elen=sizeof(err);
        if(getsockopt(fd,SOL_SOCKET,SO_ERROR,&err,&elen)<0||err){rc=MB_E_CONNECT;goto cleanup;}
    }
    uint16_t id=(uint16_t)((uint64_t)esp_timer_get_time()^(uintptr_t)pdu);
    uint8_t frame[260]={0};
    frame[0]=id>>8;frame[1]=id;frame[4]=(plen+1)>>8;frame[5]=plen+1;frame[6]=unit;
    memcpy(frame+7,pdu,plen);
    rc=mb_send_all(fd,frame,plen+7,deadline);if(rc)goto cleanup;
    uint8_t rh[7];rc=mb_recv_all(fd,rh,7,deadline);if(rc)goto cleanup;
    uint16_t rid=(rh[0]<<8)|rh[1],len=(rh[4]<<8)|rh[5];
    if(rid!=id||rh[2]||rh[3]||rh[6]!=(uint8_t)unit||len<2||len>254){rc=MB_E_PROTOCOL;goto cleanup;}
    rc=mb_recv_all(fd,out,len-1,deadline);if(rc)goto cleanup;
    *outlen=len-1;rc=MB_OK;
cleanup:
    if(fd>=0){shutdown(fd,SHUT_RDWR);close(fd);}
    freeaddrinfo(res);
    return rc;
}
/* Keep MicroPython responsive during DNS, connect, send and receive. */
static int mb_tcp_exchange_vm_safe(const char *host,int port,int unit,const uint8_t *pdu,size_t plen,int timeout,uint8_t *out,size_t *outlen) {
    char host_copy[256];
    size_t host_len = strlen(host);
    if (host_len == 0 || host_len >= sizeof(host_copy)) return MB_E_ARGUMENT;
    memcpy(host_copy, host, host_len + 1);
    int rc;
    MP_THREAD_GIL_EXIT();
    rc = mb_tcp_exchange(host_copy,port,unit,pdu,plen,timeout,out,outlen);
    MP_THREAD_GIL_ENTER();
    return rc;
}
static void mb_tcp_error(int rc){if(rc==MB_E_ARGUMENT)mp_raise_ValueError(MP_ERROR_TEXT("invalid Modbus TCP arguments"));if(rc==MB_E_CONNECT)mp_raise_OSError(ECONNREFUSED);if(rc==MB_E_TIMEOUT)mp_raise_OSError(ETIMEDOUT);if(rc==MB_E_DNS||rc==MB_E_SOCKET)mp_raise_OSError(EHOSTUNREACH);if(rc==MB_E_IO)mp_raise_OSError(EIO);mp_raise_ValueError(MP_ERROR_TEXT("Modbus TCP transport/protocol error"));}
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

extern const mp_obj_fun_builtin_var_t tcp_raw_obj;
extern const mp_obj_fun_builtin_var_t tcp_write_multiple_obj;
extern const mp_obj_fun_builtin_var_t tcp_mask_write_obj;
extern const mp_obj_fun_builtin_var_t tcp_readwrite_obj;
extern const mp_obj_fun_builtin_var_t rtu_read_obj;
extern const mp_obj_fun_builtin_var_t rtu_write_obj;
extern const mp_obj_fun_builtin_var_t rtu_raw_obj;
static const mp_rom_map_elem_t globals[]={{MP_ROM_QSTR(MP_QSTR___name__),MP_ROM_QSTR(MP_QSTR_modbus)},{MP_ROM_QSTR(MP_QSTR_crc16),MP_ROM_PTR(&crc_obj)},{MP_ROM_QSTR(MP_QSTR_rtu_append_crc),MP_ROM_PTR(&addcrc_obj)},{MP_ROM_QSTR(MP_QSTR_validate_rtu),MP_ROM_PTR(&valid_obj)},{MP_ROM_QSTR(MP_QSTR_read_request),MP_ROM_PTR(&readreq_obj)},{MP_ROM_QSTR(MP_QSTR_write_single),MP_ROM_PTR(&writereg_obj)},{MP_ROM_QSTR(MP_QSTR_tcp_mbap),MP_ROM_PTR(&mbap_obj)},{MP_ROM_QSTR(MP_QSTR_parse_registers),MP_ROM_PTR(&parse_obj)},{MP_ROM_QSTR(MP_QSTR_tcp_read),MP_ROM_PTR(&tcp_read_obj)},{MP_ROM_QSTR(MP_QSTR_tcp_write),MP_ROM_PTR(&tcp_write_obj)},{MP_ROM_QSTR(MP_QSTR_tcp_raw),MP_ROM_PTR(&tcp_raw_obj)},{MP_ROM_QSTR(MP_QSTR_tcp_write_multiple),MP_ROM_PTR(&tcp_write_multiple_obj)},{MP_ROM_QSTR(MP_QSTR_tcp_mask_write),MP_ROM_PTR(&tcp_mask_write_obj)},{MP_ROM_QSTR(MP_QSTR_tcp_readwrite),MP_ROM_PTR(&tcp_readwrite_obj)},{MP_ROM_QSTR(MP_QSTR_rtu_read),MP_ROM_PTR(&rtu_read_obj)},{MP_ROM_QSTR(MP_QSTR_rtu_write),MP_ROM_PTR(&rtu_write_obj)},{MP_ROM_QSTR(MP_QSTR_rtu_raw),MP_ROM_PTR(&rtu_raw_obj)},{MP_ROM_QSTR(MP_QSTR_status),MP_ROM_QSTR(MP_QSTR_modbus_native_extended)}};
static MP_DEFINE_CONST_DICT(dict,globals);const mp_obj_module_t modbus_user_cmodule={.base={&mp_type_module},.globals=(mp_obj_dict_t*)&dict};MP_REGISTER_MODULE(MP_QSTR_modbus,modbus_user_cmodule);

/* Extended TCP/raw API and native RTU master over machine.UART. */
static mp_obj_t mb_uart_call_read(mp_obj_t uart, size_t want) {
    mp_obj_t d[3]; mp_load_method(uart, MP_QSTR_read, d);
    d[2]=mp_obj_new_int(want); return mp_call_method_n_kw(1,0,d);
}
static size_t mb_uart_read_exact(mp_obj_t uart,uint8_t *dst,size_t want) {
    size_t got=0;
    while(got<want) {
        mp_obj_t r=mb_uart_call_read(uart,want-got);
        if(r==mp_const_none) break;
        mp_buffer_info_t b;
        if(!mp_get_buffer(r,&b,MP_BUFFER_READ)||b.len==0) break;
        size_t take=b.len; if(take>want-got)take=want-got;
        memcpy(dst+got,b.buf,take); got+=take;
    }
    return got;
}
static void mb_uart_set_timeout(mp_obj_t uart,int timeout_ms) {
    mp_obj_t d[4]; mp_load_method(uart,MP_QSTR_init,d);
    d[2]=MP_OBJ_NEW_QSTR(MP_QSTR_timeout); d[3]=mp_obj_new_int(timeout_ms);
    (void)mp_call_method_n_kw(0,1,d);
}
static void mb_pin_write(mp_obj_t pin,int value) {
    if(pin==mp_const_none)return;
    mp_obj_t d[3];mp_load_method(pin,MP_QSTR_value,d);
    d[2]=mp_obj_new_int(value);(void)mp_call_method_n_kw(1,0,d);
}
static void mb_uart_write_bytes(mp_obj_t uart,const uint8_t *data,size_t len) {
    mp_obj_t d[3];d[0]=uart;d[1]=MP_OBJ_NULL;
    mp_load_method(uart,MP_QSTR_write,d);
    d[2]=mp_obj_new_bytes(data,len);
    mp_obj_t wr=mp_call_method_n_kw(1,0,d);
    if(wr==mp_const_none||mp_obj_get_int(wr)!=(mp_int_t)len)mp_raise_OSError(EIO);
    mp_load_method(uart,MP_QSTR_flush,d);(void)mp_call_method_n_kw(0,0,d);
}
static size_t mb_rtu_read_frame(mp_obj_t uart,uint8_t *rx,size_t cap) {
    size_t n=mb_uart_read_exact(uart,rx,2);if(n!=2)return 0;
    if(rx[1]&0x80){n=mb_uart_read_exact(uart,rx+2,3);return n==3?5:0;}
    if(rx[1]==1||rx[1]==2||rx[1]==3||rx[1]==4||rx[1]==23){
        n=mb_uart_read_exact(uart,rx+2,1);if(n!=1)return 0;
        size_t rest=(size_t)rx[2]+2;if(rest>cap-3)return 0;
        n=mb_uart_read_exact(uart,rx+3,rest);return n==rest?rest+3:0;
    }
    n=mb_uart_read_exact(uart,rx+2,6);return n==6?8:0;
}
static size_t mb_rtu_exchange(mp_obj_t uart,mp_obj_t de,const uint8_t *tx,size_t txlen,
        int timeout,uint8_t *rx,size_t cap) {
    if(timeout<1||timeout>60000||txlen<4||txlen>256)mp_raise_ValueError(MP_ERROR_TEXT("invalid RTU arguments"));
    mb_uart_set_timeout(uart,timeout);mb_pin_write(de,1);
    mb_uart_write_bytes(uart,tx,txlen);mb_pin_write(de,0);
    size_t rn=mb_rtu_read_frame(uart,rx,cap);if(!rn)mp_raise_OSError(ETIMEDOUT);
    if(rn<4)mp_raise_ValueError(MP_ERROR_TEXT("short RTU response"));
    uint16_t c=crc(rx,rn-2);
    if(rx[rn-2]!=(uint8_t)c||rx[rn-1]!=(uint8_t)(c>>8))mp_raise_ValueError(MP_ERROR_TEXT("RTU CRC mismatch"));
    if(rx[0]!=tx[0])mp_raise_ValueError(MP_ERROR_TEXT("RTU unit mismatch"));
    if(rx[1]==(uint8_t)(tx[1]|0x80))mp_raise_msg_varg(&mp_type_OSError,MP_ERROR_TEXT("Modbus exception %d"),rx[2]);
    if(rx[1]!=tx[1])mp_raise_ValueError(MP_ERROR_TEXT("RTU function mismatch"));
    return rn;
}
static mp_obj_t mb_rtu_read(size_t n,const mp_obj_t*a) {
    mp_obj_t uart=a[0],de=n>6?a[6]:mp_const_none;
    int unit=mp_obj_get_int(a[1]),fc=mp_obj_get_int(a[2]),ad=mp_obj_get_int(a[3]),q=mp_obj_get_int(a[4]);
    int to=n>5?mp_obj_get_int(a[5]):2000;
    if(unit<1||unit>247||fc<1||fc>4||ad<0||ad>65535||q<1||q>(fc<=2?2000:125)||ad+q>65536)
        mp_raise_ValueError(MP_ERROR_TEXT("invalid RTU read"));
    uint8_t tx[8]={unit,fc,ad>>8,ad,q>>8,q,0,0};uint16_t c=crc(tx,6);tx[6]=c;tx[7]=c>>8;
    uint8_t rx[260];size_t rn=mb_rtu_exchange(uart,de,tx,8,to,rx,sizeof(rx));
    if(fc>=3){if(rn!=(size_t)(q*2+5)||rx[2]!=q*2)mp_raise_ValueError(MP_ERROR_TEXT("invalid RTU register response"));}
    else if(rn!=(size_t)((q+7)/8+5)||rx[2]!=(q+7)/8)mp_raise_ValueError(MP_ERROR_TEXT("invalid RTU bit response"));
    mp_obj_t l=mp_obj_new_list(0,NULL);
    if(fc>=3){for(int i=0;i<q;i++)mp_obj_list_append(l,MP_OBJ_NEW_SMALL_INT((rx[3+i*2]<<8)|rx[4+i*2]));}
    else{for(int i=0;i<q;i++)mp_obj_list_append(l,mp_obj_new_bool((rx[3+i/8]>>(i%8))&1));}
    return l;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(rtu_read_obj,5,7,mb_rtu_read);
static mp_obj_t mb_rtu_write(size_t n,const mp_obj_t*a) {
    mp_obj_t uart=a[0],de=n>6?a[6]:mp_const_none;
    int unit=mp_obj_get_int(a[1]),fc=mp_obj_get_int(a[2]),ad=mp_obj_get_int(a[3]),v=mp_obj_get_int(a[4]);
    int to=n>5?mp_obj_get_int(a[5]):2000;
    if(unit<1||unit>247||(fc!=5&&fc!=6)||ad<0||ad>65535||v<0||v>65535||(fc==5&&v!=0&&v!=0xff00))
        mp_raise_ValueError(MP_ERROR_TEXT("invalid RTU write"));
    uint8_t tx[8]={unit,fc,ad>>8,ad,v>>8,v,0,0};uint16_t c=crc(tx,6);tx[6]=c;tx[7]=c>>8;
    uint8_t rx[260];size_t rn=mb_rtu_exchange(uart,de,tx,8,to,rx,sizeof(rx));
    if(rn!=8||memcmp(tx,rx,8))mp_raise_ValueError(MP_ERROR_TEXT("RTU write echo mismatch"));
    return mp_const_true;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(rtu_write_obj,5,7,mb_rtu_write);
static mp_obj_t mb_tcp_raw(size_t n,const mp_obj_t*a) {
    const char *host=mp_obj_str_get_str(a[0]);int port=mp_obj_get_int(a[1]),unit=mp_obj_get_int(a[2]),to=n>4?mp_obj_get_int(a[4]):2000;
    mp_buffer_info_t p;mp_get_buffer_raise(a[3],&p,MP_BUFFER_READ);
    if(p.len<1||p.len>253)mp_raise_ValueError(MP_ERROR_TEXT("raw PDU must contain 1..253 bytes"));
    uint8_t out[254];size_t olen=0;int rc=mb_tcp_exchange_vm_safe(host,port,unit,p.buf,p.len,to,out,&olen);
    if(rc) { mb_tcp_error(rc); }
    return mp_obj_new_bytes(out,olen);
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(tcp_raw_obj,4,5,mb_tcp_raw);
static mp_obj_t mb_tcp_write_multiple(size_t n,const mp_obj_t*a) {
    const char *host=mp_obj_str_get_str(a[0]);int port=mp_obj_get_int(a[1]),unit=mp_obj_get_int(a[2]),fc=mp_obj_get_int(a[3]);
    int ad=mp_obj_get_int(a[4]),to=n>6?mp_obj_get_int(a[6]):2000;mp_obj_t vals=a[5];size_t q=(size_t)mp_obj_get_int(mp_obj_len(vals));
    if((fc!=15&&fc!=16)||ad<0||ad>65535||q<1||q>(fc==15?1968:123)||ad+(int)q>65536)
        mp_raise_ValueError(MP_ERROR_TEXT("invalid multiple write"));
    size_t nb=fc==15?(q+7)/8:q*2;uint8_t pdu[253]={fc,ad>>8,ad,q>>8,q,nb};
    for(size_t i=0;i<q;i++){int v=mp_obj_get_int(mp_obj_subscr(vals,MP_OBJ_NEW_SMALL_INT(i),MP_OBJ_SENTINEL));
        if(fc==15){if(v!=0&&v!=1)mp_raise_ValueError(MP_ERROR_TEXT("coil values must be 0 or 1"));if(v)pdu[6+i/8]|=1<<(i%8);}
        else{if(v<0||v>65535)mp_raise_ValueError(MP_ERROR_TEXT("register outside uint16"));pdu[6+i*2]=v>>8;pdu[7+i*2]=v;}}
    uint8_t r[254];size_t rn=0;int rc=mb_tcp_exchange_vm_safe(host,port,unit,pdu,6+nb,to,r,&rn);if(rc)mb_tcp_error(rc);
    if(rn!=5||memcmp(r,pdu,5))mp_raise_ValueError(MP_ERROR_TEXT("multiple write response mismatch"));
    return mp_const_true;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(tcp_write_multiple_obj,6,7,mb_tcp_write_multiple);
static mp_obj_t mb_tcp_mask_write(size_t n,const mp_obj_t*a) {
    const char *host=mp_obj_str_get_str(a[0]);int port=mp_obj_get_int(a[1]),unit=mp_obj_get_int(a[2]);
    int ad=mp_obj_get_int(a[3]),am=mp_obj_get_int(a[4]),om=mp_obj_get_int(a[5]),to=n>6?mp_obj_get_int(a[6]):2000;
    if(ad<0||ad>65535||am<0||am>65535||om<0||om>65535)mp_raise_ValueError(MP_ERROR_TEXT("invalid mask write"));
    uint8_t p[7]={22,ad>>8,ad,am>>8,am,om>>8,om},r[254];size_t rn=0;
    int rc=mb_tcp_exchange_vm_safe(host,port,unit,p,7,to,r,&rn);if(rc)mb_tcp_error(rc);
    if(rn!=7||memcmp(p,r,7)) { mp_raise_ValueError(MP_ERROR_TEXT("mask write response mismatch")); }
    return mp_const_true;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(tcp_mask_write_obj,6,7,mb_tcp_mask_write);
static mp_obj_t mb_tcp_readwrite(size_t n,const mp_obj_t*a) {
    const char *host=mp_obj_str_get_str(a[0]);int port=mp_obj_get_int(a[1]),unit=mp_obj_get_int(a[2]);
    int ra=mp_obj_get_int(a[3]),rq=mp_obj_get_int(a[4]),wa=mp_obj_get_int(a[5]),to=n>7?mp_obj_get_int(a[7]):2000;
    mp_obj_t vals=a[6];size_t wq=(size_t)mp_obj_get_int(mp_obj_len(vals));
    if(ra<0||ra>65535||rq<1||rq>125||ra+rq>65536||wa<0||wa>65535||wq<1||wq>121||wa+(int)wq>65536)
        mp_raise_ValueError(MP_ERROR_TEXT("invalid read/write multiple"));
    size_t nb=wq*2;uint8_t p[253]={23,ra>>8,ra,rq>>8,rq,wa>>8,wa,wq>>8,wq,nb};
    for(size_t i=0;i<wq;i++){int v=mp_obj_get_int(mp_obj_subscr(vals,MP_OBJ_NEW_SMALL_INT(i),MP_OBJ_SENTINEL));if(v<0||v>65535)mp_raise_ValueError(MP_ERROR_TEXT("register outside uint16"));p[10+i*2]=v>>8;p[11+i*2]=v;}
    uint8_t r[254];size_t rn=0;int rc=mb_tcp_exchange_vm_safe(host,port,unit,p,10+nb,to,r,&rn);if(rc)mb_tcp_error(rc);
    if(rn!=(size_t)(2+rq*2)||r[0]!=23||r[1]!=rq*2)mp_raise_ValueError(MP_ERROR_TEXT("read/write response mismatch"));
    mp_obj_t l=mp_obj_new_list(0,NULL);for(int i=0;i<rq;i++)mp_obj_list_append(l,MP_OBJ_NEW_SMALL_INT((r[2+i*2]<<8)|r[3+i*2]));return l;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(tcp_readwrite_obj,7,8,mb_tcp_readwrite);
static mp_obj_t mb_rtu_raw(size_t n,const mp_obj_t*a) {
    mp_obj_t uart=a[0],de=n>3?a[3]:mp_const_none;int to=n>2?mp_obj_get_int(a[2]):2000;
    mp_buffer_info_t b;mp_get_buffer_raise(a[1],&b,MP_BUFFER_READ);if(b.len<4||b.len>256)mp_raise_ValueError(MP_ERROR_TEXT("RTU raw frame must be 4..256 bytes"));
    uint8_t rx[260];uint16_t c=crc(b.buf,b.len-2);uint8_t *tx=(uint8_t*)b.buf;
    if(tx[b.len-2]!=(uint8_t)c||tx[b.len-1]!=(uint8_t)(c>>8))mp_raise_ValueError(MP_ERROR_TEXT("raw RTU request CRC mismatch"));
    size_t rn=mb_rtu_exchange(uart,de,tx,b.len,to,rx,sizeof(rx));return mp_obj_new_bytes(rx,rn);
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(rtu_raw_obj,2,4,mb_rtu_raw);
