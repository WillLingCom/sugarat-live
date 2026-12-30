#pragma once
#include <math.h>
#include <stdint.h>

/* Transparent patch on the 360 px round screen. Angles increase clockwise
 * from twelve o'clock. Glyph metrics are those of the bundled 4 bpp font. */
enum { RIM_X=212, RIM_Y=4, RIM_W=144, RIM_H=144 };

static inline uint8_t rim_pixel(const uint8_t *bits,int w,int h,int x,int y)
{
    if ((unsigned)x>=(unsigned)w || (unsigned)y>=(unsigned)h) return 0;
    int i=y*w+x;
    return ((bits[i/2] >> ((i&1)?0:4)) & 15)*17;
}

/* Draw each glyph tangent to the arc. Inverse sampling keeps diagonals
 * continuous. The output is reused during the fade and portrait redraws. */
static inline void rim_letter(uint8_t *mask,const uint8_t *bits,int w,int h,
                              int ox,int oy,float pen)
{
    if (!bits || !w || !h) return;
    float angle=0.78539816f+(pen+ox+w*0.5f)/165.0f;
    float sn=sinf(angle),cs=cosf(angle);
    float radius=158.0f+oy+h*0.5f;
    float cx=179.5f-RIM_X+sn*radius,cy=179.5f-RIM_Y-cs*radius;
    int dx=(int)((cs*w+sn*h)*0.5f)+2;
    int dy=(int)((sn*w+cs*h)*0.5f)+2;
    for (int y=(int)cy-dy;y<=(int)cy+dy;y++) {
        if ((unsigned)y>=RIM_H) continue;
        for (int x=(int)cx-dx;x<=(int)cx+dx;x++) {
            if ((unsigned)x>=RIM_W) continue;
            float u=cs*(x-cx)+sn*(y-cy)+(w-1)*0.5f;
            float v=cs*(y-cy)-sn*(x-cx)+(h-1)*0.5f;
            if (u<=-1 || v<=-1 || u>=w || v>=h) continue;
            int i=u<0?-1:(int)u,j=v<0?-1:(int)v;
            float a=u-i,b=v-j;
            float top=(1-a)*rim_pixel(bits,w,h,i,j)+a*rim_pixel(bits,w,h,i+1,j);
            float bottom=(1-a)*rim_pixel(bits,w,h,i,j+1)+a*rim_pixel(bits,w,h,i+1,j+1);
            uint8_t opacity=(uint8_t)(0.5f+(1-b)*top+b*bottom);
            uint8_t *out=mask+y*RIM_W+x;
            if (opacity>*out) *out=opacity;
        }
    }
}
