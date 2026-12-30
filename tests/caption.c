#include "luma_caption.h"
#include "luma_gesture.h"
#include "caption_index.h"
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

static cap_history_t h;
static cap_window_t w;
static void add(unsigned who,const char *s) {
    assert(cap_append(&h,who,s,UINT32_MAX,UINT32_MAX));
}

/* Layout proof consumes the same window (including partly visible bubbles)
 * as LVGL. This fixture is only linked into the host test executable. */
static void dump_window(void) {
    int y=CAP_TOP+w.y;
    printf("{\"top\":%d,\"limit\":%d,\"follow\":%d,\"messages\":[",w.top,w.limit,w.following);
    for (unsigned i=0;i<w.count;i++) {
        const cap_message_t *m=&w.message[i];
        printf("%s{\"user\":%d,\"x\":%d,\"y\":%d,\"w\":%d,\"h\":%d,\"rows\":[",
               i?",":"",m->who==CAP_USER,cap_left(m),y,cap_bubble_width(m),cap_height(m));
        for (unsigned j=0;j<m->rows;j++) {
            printf("%s\"",j?",":"");
            for (unsigned k=0;k<m->line[j].count;k++) printf("\\u%04x",(unsigned)m->line[j].glyph[k]);
            printf("\"");
        }
        printf("]}");
        y+=cap_height(m)+CAP_GAP;
    }
    puts("]}");
}

int main(int argc,char **argv) {
    if (argc==2 && !strcmp(argv[1],"--layout")) {
        add(CAP_LUMA,"Any bedtime requests?");
        add(CAP_USER,"A story, please.");
        add(CAP_LUMA,"About a fox or the moon?");
        add(CAP_USER,"The moon!");
        add(CAP_LUMA,"The moon opened a little\nbookshop.");
        add(CAP_USER,"Who came in first?");
        add(CAP_LUMA,"A lost star looking for\na map of the sky.");
        assert(cap_snapshot(&h,&w,0,false));
        dump_window();
        assert(cap_snapshot(&h,&w,-300,false));
        dump_window();
        return 0;
    }
    assert(cap_append(&h,CAP_USER,"One 你",0,80));
    assert(cap_append(&h,CAP_USER,"好！",81,150));
    assert(cap_append(&h,CAP_USER," two",151,240));
    assert(h.count==1 && cap_at(&h,0)->rows==1);
    const uint16_t sample[]={'O','n','e',' ',0x4f60,0x597d,0xff01,' ','t','w','o'};
    const cap_row_t *mixed=&cap_at(&h,0)->line[0];
    assert(mixed->count==sizeof(sample)/sizeof(sample[0]) && mixed->units==14);
    assert(!memcmp(mixed->glyph,sample,sizeof(sample)));
    assert(cap_append(&h,CAP_LUMA,"はい café",241,330));
    const cap_row_t *answer=&cap_at(&h,1)->line[0];
    assert(answer->count==7 && answer->glyph[0]==0x306f && answer->glyph[6]==0xe9);
    assert(caption_offset(0x306f)!=caption_offset(0xfffd) && caption_offset(0xe9)!=caption_offset(0xfffd));
    memset(&h,0,sizeof h);
    assert(caption_offset(0x4e00)!=caption_offset(0x9fff));
    assert(caption_offset(0x5b57)!=caption_offset(0x5e55));
    assert(caption_offset(0x1f642)==caption_offset(0xfffd));
    assert(!cap_append(&h,CAP_SPEAKERS,"bad",1,2));
    assert(!cap_append(&h,CAP_USER,"",1,2));
    assert(!cap_append(&h,CAP_USER,NULL,1,2));
    assert(cap_append(&h,CAP_USER,"嗯嗯",0,80));
    assert(cap_append(&h,CAP_LUMA,"Hello",60,90));
    assert(cap_append(&h,CAP_USER,"你",81,132));
    assert(cap_append(&h,CAP_LUMA,"!",99,190));
    const cap_message_t *u=cap_at(&h,0),*l=cap_at(&h,1);
    assert(h.count==2 && u->who==CAP_USER && l->who==CAP_LUMA);
    assert(u->line[0].glyph[2]==0x4f60 && u->width==6 && cap_left(u)+cap_bubble_width(u)==306);
    assert(l->line[0].glyph[5]=='!' && l->width==6 && cap_left(l)==54);
    assert(cap_append(&h,CAP_USER,"A",190,210));
    assert(cap_append(&h,CAP_USER,"B",230,280));
    assert(h.count==3 && cap_at(&h,2)->line[0].count==2);
    assert(cap_append(&h,CAP_USER,"C",1880,2000));
    assert(h.count==4);
    memset(&h,0,sizeof h);
    add(CAP_USER,"1234567890123456789012345你");
    u=cap_at(&h,0);
    assert(u->rows==2 && u->line[0].units==25 && u->line[1].glyph[0]==0x4f60);
    add(CAP_USER,"\r\n\t🙂\xef\xb8\x8f\xe2\x80\x8d\xef");
    assert(u->rows==3 && u->line[2].count==3 && u->line[2].glyph[0]==' ');
    assert(u->line[2].glyph[1]==0xfffd && u->line[2].glyph[2]==0xfffd);
    char full[CAP_ROWS*CAP_COLS+1];
    memset(full,'x',sizeof full-1);
    full[sizeof full-1]=0;
    add(CAP_LUMA,full);
    add(CAP_LUMA,"下");
    assert(h.count==3 && cap_at(&h,1)->rows==CAP_ROWS && cap_at(&h,2)->line[0].glyph[0]==0x4e0b);
    add(CAP_LUMA,"\na\nb\nc\nd\ne\n");
    add(CAP_LUMA,"next line");
    assert(h.count==4 && cap_at(&h,3)->line[0].glyph[0]=='n');
    memset(&h,0,sizeof h);
    assert(cap_snapshot(&h,&w,0,false) && w.following && !w.count);
    for (int i=0;i<CAP_HISTORY;i++) add(i%2,"hi");
    assert(cap_snapshot(&h,&w,0,false) && w.following && w.top==w.limit);
    assert(w.message[w.count-1].id==CAP_HISTORY && !cap_snapshot(&h,&w,0,false));
    assert(cap_snapshot(&h,&w,-79,false) && !w.following && w.top==w.limit-79);
    uint32_t anchor=w.message[0].id;
    int y=w.y;
    add(CAP_USER,"new");
    assert(h.count==CAP_HISTORY && cap_at(&h,0)->id==2);
    assert(cap_snapshot(&h,&w,0,false) && w.message[0].id==anchor && w.y==y && !w.following);
    int top=w.top;
    assert(cap_snapshot(&h,&w,15,false) && w.top==top+15);
    assert(cap_snapshot(&h,&w,INT_MIN,false) && w.top==0 && w.y==0 && w.message[0].id==2);
    add(CAP_LUMA,"next");
    assert(cap_snapshot(&h,&w,0,false) && !w.top && w.message[0].id==3 && !w.following);
    assert(cap_snapshot(&h,&w,INT_MAX,false) && w.following && w.top==w.limit);
    top=w.top;
    add(CAP_LUMA,"\nline");
    assert(cap_snapshot(&h,&w,0,false) && w.following && w.top==top+20);
    assert(cap_snapshot(&h,&w,-40,false));
    assert(cap_snapshot(&h,&w,0,true) && w.following && w.top==w.limit);
    assert(cap_snapshot(NULL,&w,0,false) && !w.count && !w.message[0].id);
    for(int i=0;i<5000;i++) {
        add(CAP_USER,"字幕，Luma! ");
        u=cap_at(&h,h.count-1);
        assert(u->rows<=CAP_ROWS && h.count<=CAP_HISTORY);
        for(int j=0;j<CAP_ROWS;j++) assert(u->line[j].units<=CAP_COLS && u->line[j].count<=CAP_COLS);
    }
    assert(luma_gesture(HOME,180,343,1,-140,true,0,false)==TOUCH_MENU);
    assert(luma_gesture(HOME,180,290,0,-55,true,0,false)==TOUCH_SKIP);
    assert(luma_gesture(HOME,180,290,0,0,false,0,false)==TOUCH_SKIP);
    assert(luma_gesture(HOME,180,35,0,120,true,0,false)==TOUCH_SKIP);
    assert(luma_gesture(HOME,180,123,0,0,false,0,true)==TOUCH_PAT);
    assert(luma_gesture(HOME,180,123,4,1,true,87,true)==TOUCH_STROKE);
    assert(luma_gesture(HOME,180,130,63,31,true,71,false)==TOUCH_SKIP);
    for(int page=MENU;page<=SOUND;page++)
        assert(luma_gesture(page,68,180,165,18,true,0,false)==TOUCH_BACK);
    assert(luma_gesture(CAPTIONS,210,165,-10,54,true,0,false)==TOUCH_SCROLL);
    assert(luma_gesture(CAPTIONS,210,165,10,-54,true,0,false)==TOUCH_SCROLL);
    assert(luma_hit(CAPTIONS,180,310)==TOUCH_LATEST);
    assert(SHEET_TOP==180 && SHEET_HIDDEN==360);
    assert(luma_gesture(MENU,180,108,0,0,false,0,false)==TOUCH_BACK);
    assert(luma_gesture(MENU,90,230,0,70,true,0,false)==TOUCH_BACK);
    assert(luma_gesture(MENU,180,250,0,-60,true,0,false)==TOUCH_SKIP);
    assert(luma_gesture(MENU,90,250,180,20,true,0,false)==TOUCH_BACK);
    assert(luma_hit(MENU,180,190)==TOUCH_SKIP);
    assert(luma_hit(MENU,180,330)==TOUCH_BACK);
    assert(luma_hit(MENU,128,323)==TOUCH_SKIP);
    assert(luma_hit(MENU,135,253)==TOUCH_SKIP);
    assert(luma_hit(MENU,225,253)==TOUCH_SKIP);
    for(int i=0;i<3;i++){
        int x=90+90*i;
        luma_touch_t expected=(luma_touch_t)(TOUCH_CHAT+i);
        for(int dx=-40;dx<=40;dx++) {
            assert(luma_hit(MENU,x+dx,259)==expected);
            assert(luma_hit(MENU,x+dx,298)==expected);
        }
        assert(luma_gesture(MENU,x,253,3,4,false,0,false)==expected);
        assert(luma_gesture(MENU,x,253,0,0,true,0,false)==TOUCH_SKIP);
    }
    for (int p=CAPTIONS;p<=SOUND;p++) {
        assert(luma_gesture(p,23,180,0,0,false,0,false)==TOUCH_BACK);
        assert(luma_gesture(p,25,158,160,1,true,0,false)==TOUCH_BACK);
    }
    assert(luma_hit(HOME,23,180)==TOUCH_SKIP);
    assert(luma_hit(SOUND,180,159)==TOUCH_GAIN);
    assert(luma_gesture(SOUND,74,160,206,-7,true,0,false)==TOUCH_GAIN);
    assert(luma_gesture(SOUND,286,165,-207,10,true,0,false)==TOUCH_GAIN);
    assert(luma_gesture(SOUND,54,162,176,12,true,0,false)==TOUCH_BACK);
    assert(luma_volume_at(-1)==0 && luma_volume_at(180)==50 && luma_volume_at(330)==100);
    for (int i=0;i<=100;i++) assert(luma_volume_at(luma_thumb_at(i))==i);
    assert(luma_hit(SOUND,95,125)==TOUCH_DOWN);
    assert(luma_hit(SOUND,265,125)==TOUCH_UP);
    assert(luma_hit(SOUND,180,207)==TOUCH_SILENCE);
    assert(luma_hit(SOUND,180,266)==TOUCH_MIC);
    assert(luma_gesture(SOUND,90,127,10,2,true,0,false)==TOUCH_SKIP);
    assert(luma_gesture(API_SETUP,180,175,0,0,false,0,false)==TOUCH_SKIP);
    printf("PASS turns, UTF-8, wrap, scroll, history, gestures (%zu history bytes)\n",sizeof h);
    return 0;
}
