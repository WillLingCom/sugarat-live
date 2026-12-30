#include "luma_setup.h"
#include <stdio.h>
#include <string.h>

bool luma_valid_key(const char *key, size_t len)
{
    if (!key || len<20 || len>=LUMA_KEY_CAP || memcmp(key,"sk-",3)) return false;
    for (size_t i=3; i<len; ++i) {
        unsigned char c=key[i];
        if (!(c>='0' && c<='9') && !(c>='a' && c<='z') &&
            !(c>='A' && c<='Z') && c!='-' && c!='_' && c!='.') return false;
    }
    return true;
}

bool luma_valid_form(const char *ip,const char *host,const char *origin,
                     const char *token,const char *expected)
{
    if (!ip || !host || !origin || !token || !expected || !ip[0] ||
        strlen(ip)>15 || strlen(token)!=32 || strlen(expected)!=32) return false;
    char canonical[32], with_port[24];
    snprintf(canonical,sizeof(canonical),"https://%s",ip);
    snprintf(with_port,sizeof(with_port),"%s:443",ip);
    if ((strcmp(host,ip) && strcmp(host,with_port)) || strcmp(origin,canonical)) return false;
    unsigned diff=0;
    for (size_t i=0;i<32;i++) diff|=(unsigned char)token[i]^(unsigned char)expected[i];
    return diff==0;
}
