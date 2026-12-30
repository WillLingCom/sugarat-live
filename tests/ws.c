/* Harness for tests/ws.mjs. All bytes are synthetic. */
#include <sys/select.h>
#include <sys/types.h>
#include <stdint.h>
#include <stdio.h>
#include <errno.h>
#include <string.h>
#include <assert.h>
#include "luma_ws.h"
typedef void esp_tls_t;
enum { ESP_TLS_ERR_SSL_WANT_READ=-10, ESP_TLS_ERR_SSL_WANT_WRITE=-11 };
static int64_t clock_ms, writable, cancel_at;
static int block_after, read_error, write_error, interrupts;
static uint8_t output[8192];
static size_t written, delivered, available;
static const uint8_t *input;
static int64_t esp_timer_get_time(void){return clock_ms*1000;}
bool luma_cancelled(void){return cancel_at>=0 && clock_ms>=cancel_at;}
static void esp_fill_random(void *p,size_t n){memset(p,0x15,n);}
static ssize_t esp_tls_conn_write(esp_tls_t *tls,const void *p,size_t n) {
    if(write_error) return write_error;
    if((int)written>=block_after && clock_ms<writable) return ESP_TLS_ERR_SSL_WANT_WRITE;
    if((int)written<block_after && n>block_after-written)n=block_after-written;
    assert(written+n<=sizeof(output));
    memcpy(output+written,p,n);
    written+=n;
    return (ssize_t)n;
}
static ssize_t esp_tls_conn_read(esp_tls_t *tls,void *p,size_t n) {
    if(delivered==available)return read_error;
    if(n>available-delivered)n=available-delivered;
    memcpy(p,input+delivered,n);
    delivered+=n;
    return (ssize_t)n;
}
static int fake_wait(int n,fd_set *rd,fd_set *wr,fd_set *ex,struct timeval *tv){
    int64_t wait=tv->tv_sec*1000+tv->tv_usec/1000;
    assert(wait>0 && clock_ms<10000);
    if(interrupts>0){--interrupts; errno=EINTR;clock_ms++;return -1;}
    if(wr && writable<=clock_ms+wait){clock_ms=writable;return 1;}
    clock_ms+=wait;
    return 0;
}
#define select fake_wait
#include "ws.inc"
static luma_ws_t socket1;
static luma_ws_t *fresh(void) {
    memset(&socket1,0,sizeof(socket1));
    socket1.need=2;
    socket1.open=true;
    socket1.fd=3;
    clock_ms=writable=0;cancel_at=-1;
    block_after=write_error=interrupts=0;
    read_error=ESP_TLS_ERR_SSL_WANT_READ;
    available=delivered=written=0;
    input=NULL;
    return &socket1;
}
static void receive_error(const uint8_t *packet,size_t len,luma_ws_fault_t expected) {
    luma_ws_t *ws=fresh();
    const char *msg;
    input=packet;available=len;
    assert(luma_ws_recv(ws,&msg,20)<0 && !msg);
    assert(luma_ws_fault(ws,NULL)==expected);
}

int main(void) {
    luma_ws_t *ws=fresh();
    writable=850;
    bool ok=luma_ws_send(ws,"test",4);
    printf("850 ms uplink stall: send=%d, clock=%lld ms, failed=%d\n",ok,(long long)clock_ms,ws->failed);
    assert(ok && clock_ms==850 && !ws->failed && written==10);

    ws=fresh();
    writable=1400;
    interrupts=3;
    block_after=2111;
    char data[4800];
    for(size_t i=0;i<sizeof(data);i++)data[i]='a'+(i%26);
    assert(luma_ws_send(ws,data,sizeof(data)) && written==sizeof(data)+8);
    for(size_t i=0;i<sizeof(data);i++)assert((output[i+8]^0x15)==data[i]);
    assert(clock_ms==1400 && !ws->failed);

    ws=fresh();
    writable=6000;
    block_after=8;
    assert(!luma_ws_send(ws,"test",4) && clock_ms==2000 && written==8);
    assert(luma_ws_fault(ws,NULL)==LUMA_LINK_SEND_TIMEOUT);
    assert(!luma_ws_send(ws,"test",4) && written==8);

    ws=fresh();
    cancel_at=221;writable=6000;
    assert(!luma_ws_send(ws,"test",4) && clock_ms>=221 && clock_ms<=271 && written==0);
    ws=fresh();
    write_error=-900;
    assert(!luma_ws_send(ws,"test",4) && clock_ms==0);
    assert(luma_ws_fault(ws,NULL)==LUMA_LINK_WRITE);

    const char *msg;
    for(int e=0;e<2;e++){
        ws=fresh();
        read_error=e?-900:0;
        assert(luma_ws_recv(ws,&msg,20)<0);
        assert(luma_ws_fault(ws,NULL)==(e?LUMA_LINK_READ:LUMA_LINK_EOF));
    }
    ws=fresh();
    assert(luma_ws_recv(ws,&msg,20)==0 && !msg && clock_ms==20);
    assert(luma_ws_fault(ws,NULL)==LUMA_LINK_OK);

    const uint8_t empty[]={0x88,0};
    receive_error(empty,sizeof(empty),LUMA_LINK_PEER_CLOSE);
    assert(written==6);
    const unsigned codes[]={1000,1001,1008,1011,4001};
    for(unsigned i=0;i<sizeof(codes)/sizeof(*codes);i++){
        unsigned n=codes[i], got=0;
        const uint8_t packet[]={0x88,5,n>>8,n&255,'X','Y','Z'};
        receive_error(packet,sizeof(packet),LUMA_LINK_PEER_CLOSE);
        assert(luma_ws_fault(&socket1,&got)==LUMA_LINK_PEER_CLOSE && got==n);
        assert(!socket1.open && written==8); /* Only status echoed */
    }
    const uint8_t bad[]={0x88,2,3,238}; /* reserved 1006 */
    const uint8_t large[]={0x81,127,0,0,0,0,0,3,0,1};
    receive_error(bad,sizeof(bad),LUMA_LINK_FRAME);
    receive_error(large,sizeof(large),LUMA_LINK_TOO_LARGE);

    /* Header split between reads. Ping interleaved between text fragments. */
    const uint8_t partial[]={1,1,'{',0x89,1,42,0x80,1,'}'};
    ws=fresh();input=partial;
    for(size_t i=1;i<sizeof(partial);i++){
        available=i;
        assert(luma_ws_recv(ws,&msg,0)==0);
    }
    available=sizeof(partial);
    assert(luma_ws_recv(ws,&msg,0)==2 && !strcmp(msg,"{}"));
    assert(written==7 && output[0]==0x8a && (output[6]^0x15)==42);
    ws=fresh();input=partial;available=sizeof(partial);write_error=-900;
    assert(luma_ws_recv(ws,&msg,20)<0 && luma_ws_fault(ws,NULL)==LUMA_LINK_WRITE);
    puts("PASS delayed and partial sends, deadline, cancel, EOF, read/write failures, peer close, size, malformed frame, fragmentation, ping/pong.");
}
