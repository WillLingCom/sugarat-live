#pragma once
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "qrcodegen.h"

// Match the 180 px LVGL code with its 20 px white border on the badge.
static void qr_raster(const char *s,uint8_t pixels[220*220]) {
    int len=(int)strlen(s),v=qrcodegen_getMinFitVersion(qrcodegen_Ecc_MEDIUM,len);
    int width=qrcodegen_version2size(v);
    v+=(180%width)/((180/width)*4);
    uint8_t tmp[qrcodegen_BUFFER_LEN_MAX], code[qrcodegen_BUFFER_LEN_MAX];
    memcpy(tmp,s,len);
    assert(qrcodegen_encodeBinary(tmp,len,code,qrcodegen_Ecc_MEDIUM,v,v,qrcodegen_Mask_AUTO,true));
    width=qrcodegen_getSize(code);
    int scale=180/width,offset=(220-width*scale)/2;
    assert(offset>=scale*4);
    memset(pixels,255,220*220);
    for(int y=0;y<width*scale;y++) for (int x=0;x<width*scale;x++)
        if(qrcodegen_getModule(code,x/scale,y/scale)) pixels[(y+offset)*220+x+offset]=0;
}
