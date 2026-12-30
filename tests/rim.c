/* Feed the production rim sampler with the badge font's 4-bit glyphs. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "luma_rim.h"

int main(void)
{
    uint8_t mask[RIM_W*RIM_H],bits[512],g[5];
    int count;
    while ((count=getchar())!=EOF) {
        float width=getchar()+(count-1)*0.5f;
        assert(width>0 && width<=180);
        float pen=-width*0.5f;
        memset(mask,0,sizeof mask);
        for (int i=0;i<count;i++) {
            assert(fread(g,1,5,stdin)==5);
            size_t len=(g[0]*g[1]+1)/2;
            assert(len<=sizeof bits && fread(bits,1,len,stdin)==len);
            rim_letter(mask,bits,g[0],g[1],(int8_t)g[2],(int8_t)g[3],pen);
            pen+=g[4]+0.5f;
        }
        assert(fwrite(mask,1,sizeof mask,stdout)==sizeof mask);
    }
    return 0;
}
