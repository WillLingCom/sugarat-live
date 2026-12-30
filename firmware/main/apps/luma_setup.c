/* Temporary on-device HTTPS endpoint. No SSIDs, network passwords or cloud
 * redirects. The QR token travels in the fragment and a POST header only. */
#include "luma_setup.h"
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "esp_https_server.h"
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "mbedtls/platform_util.h"
#include "mbedtls/pk.h"
#include "mbedtls/oid.h"
#include "mbedtls/sha256.h"
#include "mbedtls/x509_crt.h"

extern const char key_html[] asm("_binary_key_setup_html_start");

typedef struct {
    char ip[16], token[33], fingerprint[17];
    unsigned char cert[1536], private_key[512];
    size_t cert_len, private_len;
    int64_t expires;
    atomic_bool submitted;
    luma_key_t candidate;
} portal_t;

static int random_bytes(void *arg, unsigned char *dst, size_t n)
{
    esp_fill_random(dst,n);
    return 0;
}

static void hex(char *dst, const unsigned char *src, size_t count)
{
    for (size_t i=0;i<count;++i) {
        dst[2*i]="0123456789abcdef"[src[i]>>4];
        dst[2*i+1]="0123456789abcdef"[src[i]&15];
    }
    dst[2*count]=0;
}

static bool identity(portal_t *p)
{
    bool ok=false;
    mbedtls_pk_context key;
    mbedtls_x509write_cert cert;
    mbedtls_pk_init(&key);
    mbedtls_x509write_crt_init(&cert);
    unsigned char secret[16], fingerprint[32], san[8]={0x30,6,0x87,4};
    esp_fill_random(secret,sizeof(secret));
    hex(p->token,secret,sizeof(secret));
    esp_fill_random(secret,sizeof(secret));
    secret[0]=(secret[0]&0x7f)|1;
    if (inet_pton(AF_INET,p->ip,san+4)!=1 ||
        mbedtls_pk_setup(&key,mbedtls_pk_info_from_type(MBEDTLS_PK_ECKEY)) ||
        mbedtls_ecp_gen_key(MBEDTLS_ECP_DP_SECP256R1,mbedtls_pk_ec(key),random_bytes,NULL)) goto done;
    mbedtls_x509write_crt_set_version(&cert,MBEDTLS_X509_CRT_VERSION_3);
    mbedtls_x509write_crt_set_md_alg(&cert,MBEDTLS_MD_SHA256);
    mbedtls_x509write_crt_set_subject_key(&cert,&key);
    mbedtls_x509write_crt_set_issuer_key(&cert,&key);
    if (mbedtls_x509write_crt_set_serial_raw(&cert,secret,sizeof(secret)) ||
        mbedtls_x509write_crt_set_subject_name(&cert,"CN=" SUGARAT_APP_DISPLAY_NAME " Setup") ||
        mbedtls_x509write_crt_set_issuer_name(&cert,"CN=" SUGARAT_APP_DISPLAY_NAME " Setup") ||
        mbedtls_x509write_crt_set_validity(&cert,"20250101000000","20491231235959") ||
        mbedtls_x509write_crt_set_basic_constraints(&cert,0,-1) ||
        mbedtls_x509write_crt_set_key_usage(&cert,MBEDTLS_X509_KU_DIGITAL_SIGNATURE) ||
        mbedtls_x509write_crt_set_extension(&cert,MBEDTLS_OID_SUBJECT_ALT_NAME,
            MBEDTLS_OID_SIZE(MBEDTLS_OID_SUBJECT_ALT_NAME),0,san,sizeof(san))) goto done;
    int n=mbedtls_x509write_crt_der(&cert,p->cert,sizeof(p->cert),random_bytes,NULL);
    if (n<=0) goto done;
    p->cert_len=(size_t)n;
    memmove(p->cert,p->cert+sizeof(p->cert)-n,n);
    if (mbedtls_sha256(p->cert,p->cert_len,fingerprint,0)) goto done;
    hex(p->fingerprint,fingerprint,8);
    n=mbedtls_pk_write_key_der(&key,p->private_key,sizeof(p->private_key));
    if (n<=0) goto done;
    p->private_len=(size_t)n;
    memmove(p->private_key,p->private_key+sizeof(p->private_key)-n,n);
    ok=true;
done:
    mbedtls_platform_zeroize(secret,sizeof(secret));
    mbedtls_x509write_crt_free(&cert);
    mbedtls_pk_free(&key);
    return ok;
}

static esp_err_t serve(httpd_req_t *req)
{
    portal_t *p=req->user_ctx;
    char host[24], canonical[24], origin[32], token[33], remember[2], mime[48];
    httpd_resp_set_hdr(req,"Cache-Control","no-store");
    httpd_resp_set_hdr(req,"Referrer-Policy","no-referrer");
    httpd_resp_set_hdr(req,"Content-Security-Policy","default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; connect-src 'self'; form-action 'self'; base-uri 'none'; frame-ancestors 'none'");
    snprintf(canonical,sizeof(canonical),"%s:443",p->ip);
    if (luma_cancelled() || atomic_load(&p->submitted) || esp_timer_get_time()>=p->expires ||
        httpd_req_get_hdr_value_str(req,"Host",host,sizeof(host))!=ESP_OK ||
        (strcmp(host,p->ip) && strcmp(host,canonical))) {
        return httpd_resp_send_err(req,HTTPD_403_FORBIDDEN,"Expired");
    }
    if (req->method==HTTP_GET) {
        httpd_resp_set_type(req,"text/html; charset=utf-8");
        return httpd_resp_sendstr(req,key_html);
    }
    if (httpd_req_get_hdr_value_str(req,"Origin",origin,sizeof(origin))!=ESP_OK ||
        httpd_req_get_hdr_value_str(req,"Content-Type",mime,sizeof(mime))!=ESP_OK ||
        strcmp(mime,"text/plain") ||
        httpd_req_get_hdr_value_str(req,"X-Luma-Token",token,sizeof(token))!=ESP_OK ||
        httpd_req_get_hdr_value_str(req,"X-Luma-Save",remember,sizeof(remember))!=ESP_OK ||
        (strcmp(remember,"0") && strcmp(remember,"1")) ||
        !luma_valid_form(p->ip,host,origin,token,p->token) ||
        !req->content_len || req->content_len>=LUMA_KEY_CAP) {
        return httpd_resp_send_err(req,HTTPD_403_FORBIDDEN,"Invalid request");
    }
    size_t used=0;
    int64_t deadline=esp_timer_get_time()+4000000;
    while (used<req->content_len && esp_timer_get_time()<deadline) {
        int n=httpd_req_recv(req,p->candidate.key+used,req->content_len-used);
        if (n<=0) break;
        used+=n;
    }
    if (used!=req->content_len || !luma_valid_key(p->candidate.key,used) ||
        luma_cancelled() || esp_timer_get_time()>=p->expires) {
        mbedtls_platform_zeroize(&p->candidate,sizeof(p->candidate));
        return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Invalid key");
    }
    p->candidate.key[used]=0;
    p->candidate.remember=remember[0]=='1';
    atomic_store(&p->submitted,true);
    return httpd_resp_sendstr(req,"OK");
}

luma_state_t luma_setup(const char *ip,luma_key_t *target)
{
    portal_t *p=heap_caps_calloc(1,sizeof(*p),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if (!p) return LUMA_SETUP_ERROR;
    atomic_init(&p->submitted,false);
    strlcpy(p->ip,ip,sizeof(p->ip));
    httpd_handle_t server=NULL;
    luma_state_t result=LUMA_SETUP_ERROR;
    if (!identity(p) || luma_cancelled()) goto done;
    httpd_ssl_config_t options=HTTPD_SSL_CONFIG_DEFAULT();
    options.httpd.max_open_sockets=2;
    options.httpd.stack_size=10240;
    options.httpd.recv_wait_timeout=3;
    options.httpd.send_wait_timeout=3;
    options.httpd.lru_purge_enable=true;
    options.servercert=p->cert;
    options.servercert_len=p->cert_len;
    options.prvtkey_pem=p->private_key;
    options.prvtkey_len=p->private_len;
    p->expires=esp_timer_get_time()+180000000LL;
    if (httpd_ssl_start(&server,&options)!=ESP_OK) goto done;
    httpd_uri_t form={.uri="/",.method=HTTP_GET,.handler=serve,.user_ctx=p};
    httpd_uri_t submit={.uri="/key",.method=HTTP_POST,.handler=serve,.user_ctx=p};
    if (httpd_register_uri_handler(server,&form)!=ESP_OK ||
        httpd_register_uri_handler(server,&submit)!=ESP_OK) goto done;
    char url[72];
    snprintf(url,sizeof(url),"https://%s/#%s",p->ip,p->token);
    luma_show_portal(url,p->fingerprint);
    mbedtls_platform_zeroize(url,sizeof(url));
    result=LUMA_TIMED_OUT;
    while (!luma_cancelled() && esp_timer_get_time()<p->expires) {
        if (atomic_load(&p->submitted)) {
            *target=p->candidate;
            result=LUMA_PENDING;
            vTaskDelay(pdMS_TO_TICKS(400));
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
done:
    if (server) httpd_ssl_stop(server);
    mbedtls_platform_zeroize(p,sizeof(*p));
    free(p);
    return result;
}
