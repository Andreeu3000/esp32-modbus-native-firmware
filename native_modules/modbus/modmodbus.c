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

static const mp_rom_map_elem_t globals[]={{MP_ROM_QSTR(MP_QSTR___name__),MP_ROM_QSTR(MP_QSTR_modbus)},{MP_ROM_QSTR(MP_QSTR_crc16),MP_ROM_PTR(&crc_obj)},{MP_ROM_QSTR(MP_QSTR_rtu_append_crc),MP_ROM_PTR(&addcrc_obj)},{MP_ROM_QSTR(MP_QSTR_validate_rtu),MP_ROM_PTR(&valid_obj)},{MP_ROM_QSTR(MP_QSTR_read_request),MP_ROM_PTR(&readreq_obj)},{MP_ROM_QSTR(MP_QSTR_write_single),MP_ROM_PTR(&writereg_obj)},{MP_ROM_QSTR(MP_QSTR_tcp_mbap),MP_ROM_PTR(&mbap_obj)},{MP_ROM_QSTR(MP_QSTR_parse_registers),MP_ROM_PTR(&parse_obj)},{MP_ROM_QSTR(MP_QSTR_tcp_read),MP_ROM_PTR(&tcp_read_obj)},{MP_ROM_QSTR(MP_QSTR_tcp_write),MP_ROM_PTR(&tcp_write_obj)},{MP_ROM_QSTR(MP_QSTR_status),MP_ROM_QSTR(MP_QSTR_tcp_client_codec_ready)}};
static MP_DEFINE_CONST_DICT(dict,globals);const mp_obj_module_t modbus_user_cmodule={.base={&mp_type_module},.globals=(mp_obj_dict_t*)&dict};MP_REGISTER_MODULE(MP_QSTR_modbus,modbus_user_cmodule);
