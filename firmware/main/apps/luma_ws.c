/* Only a single verified, primary GPT-Live WebSocket. No logging, redirects,
 * client certificates, protocol extensions, or plaintext fallback. */
#include "luma_ws.h"
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_tls.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "lwip/tcp.h"
#include "mbedtls/base64.h"
#include "mbedtls/platform_util.h"
#include "mbedtls/sha1.h"

extern bool luma_cancelled(void);

#define LIVE_HOST "api.openai.com"
#define WS_GUID "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
enum { MAX_TEXT=192*1024, MAX_HEADERS=12*1024, MAX_KEY=4096, TX_CHUNK=2048 };

struct luma_ws {
    esp_tls_t *tls;
    int fd;
    bool open, failed, fragmented, fin;
    luma_ws_fault_t fault;
    unsigned close_code;
    uint8_t rx[4096], tx[TX_CHUNK], hdr[10], control[125];
    size_t pos, end, have, need, remaining, message_size, control_size;
    uint8_t op;
    uint8_t message[MAX_TEXT+1];
};

luma_ws_fault_t luma_ws_fault(const luma_ws_t *ws,unsigned *close_code)
{
    if (close_code) *close_code=ws->close_code;
    return ws->fault;
}

static void note_fault(luma_ws_t *ws,luma_ws_fault_t cause)
{
    if (ws->fault==LUMA_LINK_OK) ws->fault=cause;
}

static int64_t ms(void) { return esp_timer_get_time()/1000; }

/* Deadlines also cover short writes and repeated WANT_READ/WANT_WRITE. */
static int wait_for(luma_ws_t *ws, ssize_t want, int64_t until)
{
    if (want!=ESP_TLS_ERR_SSL_WANT_READ && want!=ESP_TLS_ERR_SSL_WANT_WRITE) return -1;
    bool rd=want==ESP_TLS_ERR_SSL_WANT_READ;
    for (;;) {
        int64_t left=until-ms();
        if (left<=0) return 0;
        struct timeval tv={ .tv_sec=(long)(left/1000), .tv_usec=(long)(left%1000)*1000 };
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(ws->fd,&fds);
        int rc=select(ws->fd+1,rd?&fds:NULL,rd?NULL:&fds,NULL,&tv);
        if (rc>=0 || errno!=EINTR) return rc;
    }
}

static bool write_bytes(luma_ws_t *ws, const uint8_t *data, size_t n, int64_t until)
{
    while (n) {
        if (ms()>=until) {
            note_fault(ws,LUMA_LINK_SEND_TIMEOUT);
            return false;
        }
        size_t count=n>TX_CHUNK?TX_CHUNK:n;
        ssize_t sent=esp_tls_conn_write(ws->tls,data,count);
        if (sent==ESP_TLS_ERR_SSL_WANT_WRITE || sent==ESP_TLS_ERR_SSL_WANT_READ) {
            /* Slice only a blocked send so hangup is responsive. Keep the
             * exact TLS buffer until it is accepted. Never replay the frame. */
            for (;;) {
                if (luma_cancelled()) return false;
                int64_t now=ms();
                if (now>=until) {
                    note_fault(ws,LUMA_LINK_SEND_TIMEOUT);
                    return false;
                }
                int rc=wait_for(ws,sent,now+50<until ? now+50 : until);
                if (rc>0) break;
                if (rc<0) {
                    note_fault(ws,LUMA_LINK_WRITE);
                    return false;
                }
            }
            if (luma_cancelled()) return false;
            continue;
        }
        if (sent<=0 || (size_t)sent>count) {
            note_fault(ws,LUMA_LINK_WRITE);
            return false;
        }
        data+=sent;
        n-=(size_t)sent;
    }
    return true;
}

/* Preserve read-ahead across HTTP upgrade and all later frame boundaries.
 * Always try TLS first since a decrypted record may already be buffered. */
static int fill(luma_ws_t *ws, int64_t until)
{
    while (ws->pos==ws->end) {
        ssize_t n=esp_tls_conn_read(ws->tls,ws->rx,sizeof(ws->rx));
        if (n>0) {
            ws->pos=0;
            ws->end=(size_t)n;
            return 1;
        }
        int rc=wait_for(ws,n,until);
        if (rc<0) note_fault(ws,n==0?LUMA_LINK_EOF:LUMA_LINK_READ);
        if (rc<=0) return rc;
    }
    return 1;
}

static char *trim(char *p)
{
    while (*p==' ' || *p=='\t') ++p;
    size_t len=strlen(p);
    while (len && (p[len-1]==' ' || p[len-1]=='\t')) p[--len]=0;
    return p;
}

static bool valid_upgrade(char *headers, const char *expected, int *http_code)
{
    char *line=strstr(headers,"\r\n");
    if (!line) return false;
    *line=0;
    if (strncmp(headers,"HTTP/1.1 ",9) || strlen(headers)<12 ||
        strspn(headers+9,"0123456789")!=3 || (headers[12] && headers[12]!=' ')) return false;
    int code=(headers[9]-'0')*100+(headers[10]-'0')*10+headers[11]-'0';
    if (http_code) *http_code=code;
    if (code!=101) return false;
    bool accept=false, connection=false, upgrade=false;
    for (line+=2; *line; ) {
        char *end=strstr(line,"\r\n");
        if (!end) return false;
        if (end==line) return accept && connection && upgrade;
        *end=0;
        char *value=strchr(line,':');
        if (!value || value==line || strcspn(line," \t")<(size_t)(value-line)) return false;
        *value++=0;
        value=trim(value);
        if (!strcasecmp(line,"Sec-WebSocket-Accept")) {
            if (accept || strcmp(value,expected)) return false;
            accept=true;
        } else if (!strcasecmp(line,"Upgrade")) {
            if (upgrade || strcasecmp(value,"websocket")) return false;
            upgrade=true;
        } else if (!strcasecmp(line,"Connection")) {
            char *save=NULL;
            for (char *token=strtok_r(value,",",&save);token;token=strtok_r(NULL,",",&save))
                if (!strcasecmp(trim(token),"upgrade")) connection=true;
        } else if (!strcasecmp(line,"Sec-WebSocket-Extensions") ||
                   !strcasecmp(line,"Sec-WebSocket-Protocol")) return false;
        line=end+2;
    }
    return false;
}

static bool upgrade(luma_ws_t *ws, const char *key, int *code)
{
    unsigned char nonce[16], seed[24+sizeof(WS_GUID)], hash[20], expected[29];
    size_t size=0;
    esp_fill_random(nonce,sizeof(nonce));
    if (mbedtls_base64_encode(seed,sizeof(seed),&size,nonce,sizeof(nonce)) || size!=24) return false;
    memcpy(seed+24,WS_GUID,sizeof(WS_GUID));
    /* The standard WebSocket accept proof covers the nonce and GUID only. */
    if (mbedtls_sha1(seed,sizeof(seed)-1,hash) ||
        mbedtls_base64_encode(expected,sizeof(expected),&size,hash,sizeof(hash)) || size!=28)
        return false;
    expected[28]=0;
    seed[24]=0;
    int len=snprintf((char *)ws->message,MAX_HEADERS,
        "GET /v1/live/sessions HTTP/1.1\r\nHost: " LIVE_HOST "\r\n"
        "Upgrade: websocket\r\nConnection: Upgrade\r\n"
        "Sec-WebSocket-Key: %s\r\nSec-WebSocket-Version: 13\r\n"
        "Authorization: Bearer %s\r\n\r\n",(char *)seed,key);
    bool sent=len>0 && len<MAX_HEADERS && !luma_cancelled() &&
              write_bytes(ws,ws->message,(size_t)len,ms()+2500);
    mbedtls_platform_zeroize(ws->message,MAX_HEADERS);
    if (!sent) return false;
    int64_t deadline=ms()+8000;
    size_t used=0;
    while (used<MAX_HEADERS && ms()<deadline && !luma_cancelled()) {
        int rc=fill(ws,ms()+100);
        if (rc<0) break;
        if (!rc) continue;
        while (ws->pos<ws->end && used<MAX_HEADERS) {
            uint8_t c=ws->rx[ws->pos++];
            if (!c) return false;
            ws->message[used++]=c;
            if (used>=4 && !memcmp(ws->message+used-4,"\r\n\r\n",4)) {
                ws->message[used]=0;
                return valid_upgrade((char *)ws->message,(char *)expected,code);
            }
        }
    }
    if (ms()>=deadline) *code=LUMA_WS_TIMEOUT;
    return false;
}

/* Resolve failures before destroying esp_tls, which owns the error handle. */
static int connect_failure(esp_tls_t *tls)
{
    esp_tls_error_handle_t h=NULL;
    if (esp_tls_get_error_handle(tls,&h)!=ESP_OK || !h) return LUMA_WS_CONNECT;
    int flags=0;
    esp_err_t reason=esp_tls_get_and_clear_last_error(h,NULL,&flags);
    if (flags) return LUMA_WS_CERT;
    switch (reason) {
    case ESP_ERR_ESP_TLS_CANNOT_RESOLVE_HOSTNAME: return LUMA_WS_DNS;
    case ESP_ERR_ESP_TLS_CONNECTION_TIMEOUT:
    case ESP_ERR_ESP_TLS_SERVER_HANDSHAKE_TIMEOUT: return LUMA_WS_TIMEOUT;
    case ESP_ERR_MBEDTLS_SSL_HANDSHAKE_FAILED: return LUMA_WS_TLS;
    case ESP_ERR_NO_MEM: return LUMA_WS_MEMORY;
    default: return LUMA_WS_CONNECT;
    }
}

luma_ws_t *luma_ws_open(const char *key, int *status)
{
    int ignored;
    if (!status) status=&ignored;
    *status=LUMA_WS_CONNECT;
    if (!key || !*key || luma_cancelled()) return NULL;
    for (size_t i=0;key[i];++i)
        if (i>=MAX_KEY || key[i]<'!' || key[i]>'~') return NULL;
    luma_ws_t *ws=heap_caps_calloc(1,sizeof(*ws),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if (!ws) { *status=LUMA_WS_MEMORY; return NULL; }
    ws->need=2;
    ws->fd=-1;
    ws->tls=esp_tls_init();
    if (!ws->tls) { *status=LUMA_WS_MEMORY; goto fail; }
    esp_tls_cfg_t cfg={
        .crt_bundle_attach=esp_crt_bundle_attach,
        .common_name=LIVE_HOST,
        .skip_common_name=false,
        .non_block=true,
        .timeout_ms=5000
    };
    const int64_t deadline=ms()+12000;
    for (;;) {
        if (luma_cancelled()) goto fail;
        if (ms()>=deadline) { *status=LUMA_WS_TIMEOUT; goto fail; }
        int rc=esp_tls_conn_new_async(LIVE_HOST,sizeof(LIVE_HOST)-1,443,&cfg,ws->tls);
        if (rc<0) { *status=connect_failure(ws->tls); goto fail; }
        if (rc==1) break;
        vTaskDelay(1);
    }
    if (esp_tls_get_conn_sockfd(ws->tls,&ws->fd)!=ESP_OK || ws->fd<0 ||
        ws->fd>=FD_SETSIZE || luma_cancelled()) goto fail;
    int yes=1;
    setsockopt(ws->fd,IPPROTO_TCP,TCP_NODELAY,&yes,sizeof(yes));
    *status=LUMA_WS_UPGRADE;
    if (!upgrade(ws,key,status)) {
        if (*status==101) *status=LUMA_WS_UPGRADE; /* Bad accept or headers. */
        goto fail;
    }
    ws->open=true;
    return ws;
fail:
    luma_ws_close(ws);
    return NULL;
}

/* Send one FIN frame with a fresh mask, sharing the first TLS record with
 * its payload. Never modify the caller's message, even during retries. */
static bool send_frame(luma_ws_t *ws, uint8_t opcode, const uint8_t *data, size_t len)
{
    uint8_t mask[4];
    esp_fill_random(mask,sizeof(mask));
    uint8_t *tx=ws->tx;
    size_t h=2;
    tx[0]=0x80|opcode;
    if (len<126) tx[1]=(uint8_t)len;
    else {
        unsigned n=len<=65535?2:8;
        tx[1]=n==2?126:127;
        for (unsigned i=n;i;i--) tx[h++]=(uint8_t)((uint64_t)len>>(8*(i-1)));
    }
    tx[1]|=0x80;
    memcpy(tx+h,mask,sizeof(mask));
    h+=sizeof(mask);
    /* One deadline for the entire frame, including short writes. */
    const int64_t deadline=ms()+(opcode==8?250:2000);
    size_t off=0;
    do {
        size_t count=len-off;
        if (count>sizeof(ws->tx)-h) count=sizeof(ws->tx)-h;
        for (size_t i=0;i<count;i++) tx[h+i]=data[off+i]^mask[(off+i)&3];
        if (!write_bytes(ws,tx,h+count,deadline)) {
            ws->failed=true;
            return false;
        }
        off+=count;
        h=0;
    } while (off<len);
    return true;
}

bool luma_ws_send(luma_ws_t *ws, const char *json, size_t len)
{
    if (!ws || !ws->open || ws->failed || !json || !len || len>MAX_TEXT) return false;
    return send_frame(ws,1,(const uint8_t *)json,len);
}

/* Overlong sequences, surrogate halves, non-Unicode values and embedded
 * NULs are invalid in the length-delimited JSON passed to this application. */
static bool valid_utf8(const uint8_t *p, size_t len)
{
    for (size_t i=0;i<len;) {
        uint8_t c=p[i++];
        if (c>0 && c<128) continue;
        if (c<0xc2 || c>0xf4) return false;
        unsigned n=c<0xe0?1:c<0xf0?2:3;
        if (len-i<n || (c==0xe0 && p[i]<0xa0) || (c==0xed && p[i]>=0xa0) ||
           (c==0xf0 && p[i]<0x90) || (c==0xf4 && p[i]>0x8f)) return false;
        while (n--) if ((p[i++]&0xc0)!=0x80) return false;
    }
    return true;
}

static bool parse_header(luma_ws_t *ws)
{
    const uint8_t *h=ws->hdr;
    ws->fin=(h[0]&0x80)!=0;
    ws->op=h[0]&15;
    if ((h[0]&0x70) || (h[1]&0x80)) return false; /* No RSV bits or server masks. */
    if (ws->op>=8) {
        if (!ws->fin || h[1]>125 || ws->op>10 || (ws->op==8 && h[1]==1)) return false;
        ws->control_size=0;
    } else if (ws->op!=(ws->fragmented?0:1)) return false;
    uint64_t n=h[1];
    if (n>=126) {
        n=0;
        for (size_t i=2;i<ws->need;i++) n=(n<<8)|h[i];
        if (n<126 || (ws->need==10 && n<=65535)) return false;
    }
    if (ws->op<8 && n>MAX_TEXT-ws->message_size) {
        note_fault(ws,LUMA_LINK_TOO_LARGE);
        return false;
    }
    ws->remaining=(size_t)n;
    return true;
}

static bool valid_close(const uint8_t *body, size_t n)
{
    if (!n) return true;
    if (n<2) return false;
    unsigned code=((unsigned)body[0]<<8)|body[1];
    return ((code>=1000 && code<=1014 && code!=1004 && code!=1005 && code!=1006) ||
            (code>=3000 && code<=4999)) && valid_utf8(body+2,n-2);
}

int luma_ws_recv(luma_ws_t *ws, const char **json, int timeout_ms)
{
    if (!json) return -1;
    *json=NULL;
    if (!ws || !ws->open || ws->failed) return -1;
    int64_t until=ms()+(timeout_ms>0?timeout_ms:0);
    /* A work bound protects the audio task from a continuous control stream.
     * A zero-timeout call can still parse already available bytes. */
    for (unsigned steps=0;steps<128;steps++) {
        if (steps && timeout_ms>0 && ms()>=until) return 0;
        int rc=fill(ws,until);
        if (rc<0) goto fail;
        if (!rc) return 0;
        if (ws->have<ws->need) {
            size_t take=ws->need-ws->have;
            if (take>ws->end-ws->pos) take=ws->end-ws->pos;
            memcpy(ws->hdr+ws->have,ws->rx+ws->pos,take);
            ws->pos+=take;
            ws->have+=take;
            if (ws->have<ws->need) continue;
            if (ws->need==2 && ws->hdr[1]>=126) {
                if (ws->hdr[1]&0x80) goto fail;
                ws->need=ws->hdr[1]==126?4:10;
                continue;
            }
            if (!parse_header(ws)) goto fail;
        }
        bool ctrl=ws->op>=8;
        size_t *used=ctrl?&ws->control_size:&ws->message_size;
        size_t take=ws->remaining;
        if (take>ws->end-ws->pos) take=ws->end-ws->pos;
        if (take) memcpy((ctrl?ws->control:ws->message)+*used,ws->rx+ws->pos,take);
        *used+=take;
        ws->pos+=take;
        ws->remaining-=take;
        if (ws->remaining) continue;
        ws->have=0;
        ws->need=2;
        if (ctrl) {
            if (ws->op==8) {
                if (!valid_close(ws->control,*used)) goto fail;
                if (*used>=2) ws->close_code=((unsigned)ws->control[0]<<8)|ws->control[1];
                note_fault(ws,LUMA_LINK_PEER_CLOSE);
                /* Acknowledge with the status only. Do not store or log the reason. */
                (void)send_frame(ws,8,ws->control,*used>=2?2:0);
                ws->open=false;
                return -1;
            }
            if (ws->op==9 && !send_frame(ws,10,ws->control,*used)) goto fail;
            continue;
        }
        ws->fragmented=!ws->fin;
        if (!ws->fin) continue;
        size_t len=ws->message_size;
        if (!len || !valid_utf8(ws->message,len)) goto fail;
        ws->message[len]=0;
        *json=(const char *)ws->message;
        ws->message_size=0;
        return (int)len;
    }
    return 0;
fail:
    note_fault(ws,LUMA_LINK_FRAME);
    ws->failed=true;
    return -1;
}

void luma_ws_close(luma_ws_t *ws)
{
    if (!ws) return;
    if (ws->open && !ws->failed) {
        static const uint8_t normal[]={3,232};
        (void)send_frame(ws,8,normal,sizeof(normal));
    }
    if (ws->tls) esp_tls_conn_destroy(ws->tls);
    mbedtls_platform_zeroize(ws,sizeof(*ws));
    free(ws);
}
