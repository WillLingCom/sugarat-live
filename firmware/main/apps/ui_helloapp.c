/* Sugarat Live. All view and draw state belongs to the LVGL thread. */
#include "ui_helloapp.h"
#include "sugarat_platform.h"
#include "sdgoods_hooks.h"
#include "sdgoods_app_shell.h"
#include "sdgoods_cc.h"
#include "luma_portrait.h"
#include "luma_motion.h"
#include "luma_rim.h"
#include "luma_caption_ui.h"
#include "luma_gesture.h"
#include "luma_audio.h"
#include "luma_interact.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "src/extra/libs/qrcode/lv_qrcode.h"

LV_FONT_DECLARE(si_yuan_black_icon_16);
static lv_obj_t *screen,*art,*pad,*qr;
static luma_view_t shown;
static luma_page_t page;
static int sheet_y=SHEET_HIDDEN,sheet_from=SHEET_HIDDEN;
static uint32_t sheet_started;
static bool has_portrait(luma_page_t p) { return p==HOME || p==MENU; }
static int sheet_target(void) { return page==MENU ? SHEET_TOP : SHEET_HIDDEN; }
static bool paused, pairing, qr_visible, tracked, moved, inside, scrolling, holding;
static int previous_x,previous_y,travel,press_offset;
static lv_point_t down;
static uint32_t last_draw,pressed_at,notice_until;
static int restore_volume=30;
static bool adjusting, preview_pending;
static uint32_t adjusted_at;
static luma_expression_t face;
static luma_motion_t motion;
static luma_hint_t launch_hint;
static luma_reaction_t reactions;

#define BG 0x100f29
#define PANEL 0x242044
#define ICE 0xf6f4ff
#define MINT 0x66f3d2
#define GOLD 0xffcd74
#define CORAL 0xff948f
#define VIOLET 0xc4baff
#define INK 0x211b48
#define SHEET 0x15122f
static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time()/1000); }

/* Precompose the large portrait against the solid background in native
 * panel colors. Keep the smaller transparent eye and mouth tiles indexed. */
enum { PORTRAIT, BLINK, SMILE, ROUND_LIPS, SPRITES };
static const lv_img_dsc_t *const original[]={&luma_portrait,&luma_blink,&luma_smile,&luma_round};
static lv_img_dsc_t large[SPRITES];
static uint8_t *atlas;
static int scale(int x) { return atlas?(x*8+2)/5:x; }
static int face_x(void) { return (360-scale(198))/2; }
static int face_y(void) { return (360-scale(209))/2+motion.dy; }
static void enlarge(void)
{
    if (atlas) return;
    const int left[]={0,luma_blink_x,luma_smile_x,luma_round_x};
    const int top[]={0,luma_blink_y,luma_smile_y,luma_round_y};
    size_t bytes=0;
    for (int i=0;i<SPRITES;i++) {
        int w=original[i]->header.w,h=original[i]->header.h;
        size_t pixels=((w*8+4)/5+1)*((h*8+4)/5+1);
        bytes+=(i==PORTRAIT ? pixels*sizeof(lv_color_t) : 1024+pixels)+4;
    }
    atlas=heap_caps_malloc(bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if (!atlas) return;
    uint8_t *p=atlas;
    for (int i=0;i<SPRITES;i++) {
        const lv_img_dsc_t *src=original[i];
        int sw=src->header.w,sh=src->header.h;
        int x0=scale(left[i]),y0=scale(top[i]);
        int w=scale(left[i]+sw)-x0,h=scale(top[i]+sh)-y0;
        large[i]=*src;
        large[i].header.w=w;
        large[i].header.h=h;
        large[i].data=p;
        lv_color_t colors[256];
        if (i==PORTRAIT) {
            large[i].header.cf=LV_IMG_CF_TRUE_COLOR;
            large[i].data_size=w*h*sizeof(lv_color_t);
            lv_color_t bg=lv_color_hex(BG);
            for (int k=0;k<256;k++) {
                const uint8_t *b=src->data+4*k;
                lv_color_t fg=lv_color_make(b[2],b[1],b[0]);
                colors[k]=b[3]==255 ? fg : b[3] ? lv_color_mix(fg,bg,b[3]) : bg;
            }
        } else {
            large[i].data_size=1024+w*h;
            memcpy(p,src->data,1024);
            p+=1024;
        }
        for (int y=0;y<h;y++) {
            int sy=((y0+y)*5+2)/8-top[i];
            if (sy<0) sy=0;
            if (sy>=sh) sy=sh-1;
            for (int x=0;x<w;x++) {
                int sx=((x0+x)*5+2)/8-left[i];
                if (sx<0) sx=0;
                if (sx>=sw) sx=sw-1;
                uint8_t index=src->data[1024+sy*sw+sx];
                if (i==PORTRAIT) {
                    memcpy(p,&colors[index],sizeof(lv_color_t));
                    p+=sizeof(lv_color_t);
                } else *p++=index;
            }
        }
        p=atlas+(((size_t)(p-atlas)+3)&~(size_t)3);
    }
}

static lv_area_t box(int x,int y,int w,int h)
{
    lv_area_t a;
    lv_obj_get_coords(art,&a);
    a.x1+=x;
    a.y1+=y;
    a.x2=a.x1+w-1;
    a.y2=a.y1+h-1;
    return a;
}


static void tile(lv_draw_ctx_t *ctx,int which,int x,int y)
{
    const lv_img_dsc_t *img=atlas?&large[which]:original[which];
    lv_area_t a=box(face_x()+scale(x),face_y()+scale(y),img->header.w,img->header.h);
    if (!_lv_area_is_on(&a,ctx->clip_area)) return;
    lv_draw_img_dsc_t d;
    lv_draw_img_dsc_init(&d);
    lv_draw_img(ctx,&d,&a,img);
}

static void rect(lv_draw_ctx_t *ctx,int x,int y,int w,int h,int r,uint32_t ink,int opacity)
{
    lv_area_t a=box(x,y,w,h);
    if (!_lv_area_is_on(&a,ctx->clip_area)) return;
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color=lv_color_hex(ink);
    d.bg_opa=opacity;
    d.radius=r;
    lv_draw_rect(ctx,&d,&a);
}

static void text_at(lv_draw_ctx_t *ctx,int cx,int cy,int w,uint32_t ink,const char *s)
{
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.font=&si_yuan_black_icon_16;
    d.color=lv_color_hex(ink);
    d.align=LV_TEXT_ALIGN_CENTER;
    int h=lv_font_get_line_height(d.font);
    lv_area_t a=box(cx-w/2,cy-h/2,w,h);
    if (_lv_area_is_on(&a,ctx->clip_area)) lv_draw_label(ctx,&d,&a,s,NULL);
}


/* Only the string changes the cached mask. Tint and fade are applied by LVGL. */
static uint8_t *rim_mask;
static void rim_text(lv_draw_ctx_t *ctx,const char *text,uint32_t color,lv_opa_t opacity)
{
    static char cached[32];
    static lv_img_dsc_t image={
        .header={.cf=LV_IMG_CF_ALPHA_8BIT,.w=RIM_W,.h=RIM_H},
        .data_size=RIM_W*RIM_H
    };
    if (!text || !*text || !opacity) return;
    if (!rim_mask) {
        /* Preserve important fault information even under memory pressure. */
        if (shown.state>=LUMA_WIFI_ERROR) text_at(ctx,180,53,222,color,text);
        return;
    }
    lv_area_t area=box(RIM_X,RIM_Y,RIM_W,RIM_H);
    if (!_lv_area_is_on(&area,ctx->clip_area)) return;
    if (strcmp(text,cached)!=0) {
        const lv_font_t *font=&si_yuan_black_icon_16;
        const float tracking=0.5f;
        float width=0;
        for (const char *p=text;*p;p++)
            width+=lv_font_get_glyph_width(font,*p,p[1])+tracking;
        float pen=-(width-tracking)*0.5f;
        memset(rim_mask,0,RIM_W*RIM_H);
        for (const char *p=text;*p;p++) {
            lv_font_glyph_dsc_t glyph;
            if (!lv_font_get_glyph_dsc(font,&glyph,*p,p[1])) continue;
            if (glyph.box_w && glyph.box_h && glyph.bpp==4)
                rim_letter(rim_mask,lv_font_get_glyph_bitmap(font,*p),glyph.box_w,
                           glyph.box_h,glyph.ofs_x,glyph.ofs_y,pen);
            pen+=glyph.adv_w+tracking;
        }
        image.data=rim_mask;
        snprintf(cached,sizeof cached,"%s",text);
    }
    lv_draw_img_dsc_t d;
    lv_draw_img_dsc_init(&d);
    d.recolor=lv_color_hex(color);
    d.opa=opacity;
    lv_draw_img(ctx,&d,&area,&image);
}

/* Effect coordinates are local to the portrait. Use the same small set of
 * primitives for both intensities without a texture atlas or heap allocation. */
static void oval(lv_draw_ctx_t *ctx,int x,int y,int w,int h,uint32_t color,int a)
{
    if (a<=0) return;
    lv_area_t area=box(face_x()+scale(x)-scale(w)/2,face_y()+scale(y)-scale(h)/2,scale(w),scale(h));
    if (!_lv_area_is_on(&area,ctx->clip_area)) return;
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color=lv_color_hex(color);
    d.bg_opa=a;
    d.radius=LV_RADIUS_CIRCLE;
    lv_draw_rect(ctx,&d,&area);
}

static void stroke(lv_draw_ctx_t *ctx,int x,int y,int u,int v,int width,uint32_t color,int a)
{
    lv_area_t p=box(face_x(),face_y(),1,1);
    lv_point_t from={p.x1+scale(x),p.y1+scale(y)},to={p.x1+scale(u),p.y1+scale(v)};
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.opa=a;
    d.color=lv_color_hex(color);
    d.width=scale(width);
    d.round_start=d.round_end=1;
    lv_draw_line(ctx,&d,&from,&to);
}

static void glint(lv_draw_ctx_t *ctx,int x,int y,int r,int a)
{
    oval(ctx,x,y,3,2*r+1,0xffd76d,a);
    oval(ctx,x,y,2*r-1,3,0xffe28c,a);
    oval(ctx,x,y,4,4,0xfffbee,a);
}

static void decorate(lv_draw_ctx_t *ctx)
{
    int a=motion.alpha;
    if (!a) return;
    luma_mood_t mood=motion.mood;
    if (mood==LUMA_DIZZY) {
        static const int8_t dx[]={10,9,5,0,-5,-9,-10,-9,-5,0,5,9};
        static const int8_t dy[]={0,5,9,10,9,5,0,-5,-9,-10,-9,-5};
        for (int s=-1;s<=1;s+=2) {
            int x=99+s*26,y=118,u=x,v=y;
            oval(ctx,x,y,36,26,0xffdfd3,a);
            for (int j=1;j<=24;j++) {
                int k=(motion.tear+j)%12;
                int xx=x+dx[k]*(j+2)/22,yy=y+dy[k]*(j+2)/22;
                stroke(ctx,u,v,xx,yy,2,0x602c70,a);
                u=xx; v=yy;
            }
        }
        for (int i=0;i<3;i++) {
            int k=(motion.tear+i*4)%12;
            glint(ctx,99+dx[k]*6,46+dy[k],k<6?7:5,a);
        }
        return;
    }
    if (mood==LUMA_ANGRY) {
        for (int s=-1;s<=1;s+=2) {
            stroke(ctx,99+s*16,104,99+s*36,95,3,0x682344,a);
            oval(ctx,99+s*36,140,24,10,0xff597d,a/2);
        }
        if (face.lips==LIPS_REST) {
            oval(ctx,99,149,29,14,0xffe2d6,a);
            stroke(ctx,91,151,99,148,2,0x803554,a);
            stroke(ctx,99,148,107,151,2,0x803554,a);
        }
        for (int s=-1;s<=1;s+=2) for (int t=-1;t<=1;t+=2) {
            stroke(ctx,164+s*3,64+t*10,164+s*5,64+t*5,3,0xff5766,a);
            stroke(ctx,164+s*5,64+t*5,164+s*10,64+t*3,3,0xff5766,a);
        }
        return;
    }
    for (int s=-1;s<=1;s+=2) {
        int x=99+s*34;
        if (mood==LUMA_HAPPY || mood==LUMA_PLAYFUL || mood==LUMA_SHY || mood==LUMA_PET) {
            int blush=mood==LUMA_SHY?a:a*2/3;
            oval(ctx,x,140,33,13,0xff6988,blush/6);
            oval(ctx,x,140,22,9,0xff5786,blush/4);
            oval(ctx,x,140,13,6,0xff577b,blush/5);
            if (mood==LUMA_SHY)
                for (int j=-5;j<=5;j+=5) stroke(ctx,x+j-1,142,x+j+1,138,1,0xd43a60,a*2/3);
        } else if (mood==LUMA_CARE) {
            stroke(ctx,99+s*17,95,99+s*22,99,2,0x592451,a);
            stroke(ctx,99+s*22,99,x,101,2,0x592451,a);
            if (!face.eyes_closed) {
                oval(ctx,99+s*27,129,17,5,0x9beaff,a*4/5);
                oval(ctx,99+s*25,128,8,2,0xf3ffff,a);
            }
        } else if (mood==LUMA_SURPRISE) {
            int y=98-5*a/255;
            stroke(ctx,99+s*17,y,99+s*26,y-3,2,0x552547,a);
            stroke(ctx,99+s*26,y-3,x,y,2,0x552547,a);
            if (!face.eyes_closed) glint(ctx,99+s*26,115,5,a);
        }
    }
    if (mood==LUMA_CARE) {
        oval(ctx,136,132+motion.tear,5,7,0x83cbea,a);
        oval(ctx,135,131+motion.tear,2,2,0xffffff,a);
        if (face.lips==LIPS_REST) {
            oval(ctx,99,149,28,14,0xffe2d6,a);
            stroke(ctx,92,151,99,149,2,0x79354e,a);
            stroke(ctx,99,149,106,151,2,0x79354e,a);
        }
    } else if (mood==LUMA_HAPPY) {
        glint(ctx,13,73-13*a/255,11,a);
        glint(ctx,184,140-8*a/255,9,a);
        glint(ctx,158,17-4*a/255,6,a);
    } else if (mood==LUMA_SHY || mood==LUMA_PET) {
        int y=62-13*a/255;
        stroke(ctx,175,y-3,180,y+3,9,0xff81ac,a);
        stroke(ctx,185,y-3,180,y+3,9,0xff81ac,a);
        oval(ctx,174,y-5,3,3,0xffefef,a);
    } else if (mood==LUMA_SURPRISE) {
        int d=4*a/255;
        stroke(ctx,163,49-d,169,41-d,4,0xffdf8e,a);
        stroke(ctx,170+d,55,179+d,50,4,0xffdf8e,a);
        stroke(ctx,172+d,65,182+d,65,4,0xffdf8e,a);
    } else if (mood==LUMA_PLAYFUL) {
        glint(ctx,43-5*a/255,115,9,a);
        glint(ctx,29,103-5*a/255,5,a);
    }
}

static const char *const status[] = {
    [LUMA_IDLE]="GPT Live",
    [LUMA_STARTING]="Creating QR code",
    [LUMA_PORTAL]="",
    [LUMA_WIFI]="Joining saved Wi-Fi",
    [LUMA_CLOCK]="Syncing clock",
    [LUMA_CLOUD]="Connecting GPT Live",
    [LUMA_LISTEN]="Listening",
    [LUMA_SPEAK]="Speaking",
    [LUMA_MUTED]="Mic muted",
    [LUMA_STOPPING]="Closing",
    [LUMA_PENDING]="Key received",
    [LUMA_ENDED]="Call ended",
    [LUMA_WIFI_ERROR]="Check Sugarat Wi-Fi",
    [LUMA_CLOCK_ERROR]="Clock sync failed",
    [LUMA_CLOUD_ERROR]="Live session error",
    [LUMA_AUDIO_ERROR]="Audio format error",
    [LUMA_MIC_START]="Mic start failed",
    [LUMA_MIC_READ]="Mic read failed",
    [LUMA_SPK_START]="Speaker start failed",
    [LUMA_SPK_WRITE]="Speaker write failed",
    [LUMA_PLAYBACK_STALL]="Playback stalled",
    [LUMA_AUDIO_MEMORY]="Audio memory low",
    [LUMA_AUDIO_TASK]="Audio task failed",
    [LUMA_STORAGE_ERROR]="Key not saved",
    [LUMA_SETUP_ERROR]="Key setup unavailable",
    [LUMA_TIMED_OUT]="QR code expired",
    [LUMA_KEY_ERROR]="API auth failed",
    [LUMA_LIMIT]="429 Rate or quota",
    [LUMA_DNS_ERROR]="DNS lookup failed",
    [LUMA_CONNECT_ERROR]="API unreachable",
    [LUMA_TLS_ERROR]="TLS handshake failed",
    [LUMA_CERT_ERROR]="TLS cert failed",
    [LUMA_CONNECT_TIMEOUT]="Connection timeout",
    [LUMA_UPGRADE_ERROR]="WebSocket failed",
    [LUMA_ACCESS_ERROR]="403 Access denied",
    [LUMA_MODEL_ERROR]="Check model access",
    [LUMA_API_PATH_ERROR]="404 API not found",
    [LUMA_API_REQUEST_ERROR]="Request rejected",
    [LUMA_SERVICE_ERROR]="API server error",
    [LUMA_SESSION_TIMEOUT]="Live start timeout",
    [LUMA_SESSION_CLOSED]="Live start closed",
    [LUMA_NO_CREDIT]="Check API balance",
    [LUMA_RATE_LIMIT]="Rate limit reached",
    [LUMA_MEMORY_ERROR]="Low memory",
    [LUMA_API_DENIED]="API access denied",
    [LUMA_STREAM_ERROR]="Live link lost",
    [LUMA_SEND_TIMEOUT]="Send timeout",
    [LUMA_SEND_FAILED]="Send failed",
    [LUMA_READ_FAILED]="Receive failed",
    [LUMA_LINK_CLOSED]="Link closed",
    [LUMA_PEER_CLOSED]="WS closed",
    [LUMA_BAD_FRAME]="WS frame error",
    [LUMA_FRAME_LIMIT]="WS message too big",
    [LUMA_REMOTE_LOST]="Live disconnected",
};

static bool live(luma_state_t s) { return s==LUMA_LISTEN || s==LUMA_MUTED || s==LUMA_SPEAK; }
static bool notice(void) { return notice_until && (int32_t)(notice_until-now_ms())>0; }
static const char *state_text(void)
{
    if (shown.state==LUMA_PEER_CLOSED && shown.ws_close_code) {
        static char code[24];
        snprintf(code,sizeof code,"WS closed %u",shown.ws_close_code);
        return code;
    }
    return status[shown.state];
}

enum { CALL_DOT_X=297, CALL_DOT_Y=63 };
static void portrait(lv_draw_ctx_t *ctx)
{
    tile(ctx,PORTRAIT,0,0);
    if (face.eyes_closed) tile(ctx,BLINK,luma_blink_x,luma_blink_y);
    else if (motion.wink) {
        lv_area_t left=box(face_x()+scale(luma_blink_x),face_y()+scale(luma_blink_y),
                           scale(luma_blink_w/2),scale(luma_blink_h)),clip;
        const lv_area_t *saved=ctx->clip_area;
        if (_lv_area_intersect(&clip,saved,&left)) {
            ctx->clip_area=&clip;
            tile(ctx,BLINK,luma_blink_x,luma_blink_y);
            ctx->clip_area=saved;
        }
    }
    if (face.lips==LIPS_OPEN) tile(ctx,SMILE,luma_smile_x,luma_smile_y);
    if (face.lips==LIPS_SMALL) tile(ctx,ROUND_LIPS,luma_round_x,luma_round_y);
    decorate(ctx);
    bool call=shown.active && !pairing;
    if (notice() || (call && !live(shown.state))) {
        rim_text(ctx,state_text(),shown.state>=LUMA_WIFI_ERROR?CORAL:ICE,LV_OPA_COVER);
    } else if (call) {
        int r=3+face.meter/4;
        rect(ctx,CALL_DOT_X-7,CALL_DOT_Y-7,14,14,7,BG,210);
        rect(ctx,CALL_DOT_X-r,CALL_DOT_Y-r,2*r,2*r,r,shown.state==LUMA_MUTED?CORAL:MINT,255);
    } else if (launch_hint.opacity) {
        rim_text(ctx,"Power to talk / end",ICE,launch_hint.opacity);
    }
    if (page==HOME && sheet_y==SHEET_HIDDEN) {
        rect(ctx,140,335,80,10,5,BG,188);
        rect(ctx,144,337,72,6,3,ICE,248);
    }
}

static void menu_icon(lv_draw_ctx_t *ctx,int index,int x,int y,uint32_t color)
{
    rect(ctx,x-27,y-24,54,54,19,BG,110);
    rect(ctx,x-26,y-26,52,52,18,color,255);
    if (index==0) {
        /* Speech bubble */
        rect(ctx,x-15,y-12,30,21,7,INK,255);
        rect(ctx,x-12,y+3,8,11,3,INK,255);
        for (int j=-1;j<=1;j++) rect(ctx,x+j*7-2,y-3,4,4,2,color,255);
    } else if (index==1) {
        /* QR finder squares */
        for (int j=0;j<3;j++) {
            int left=x-14+16*(j%2),top=y-14+16*(j/2);
            rect(ctx,left,top,12,12,3,INK,255);
            rect(ctx,left+4,top+4,4,4,1,color,255);
        }
        rect(ctx,x+2,y+2,5,12,1,INK,255);
        rect(ctx,x+9,y+2,5,5,1,INK,255);
        rect(ctx,x+10,y+10,4,4,1,INK,255);
    } else {
        for (int j=-2;j<=2;j++) {
            int half=14-abs(j)*5;
            rect(ctx,x+j*6-2,y-half,4,2*half,2,INK,255);
        }
    }
}

static void menu_draw(lv_draw_ctx_t *ctx)
{
    static const char *const items[]={"Captions","API setup","Volume"};
    static const uint32_t colors[]={MINT,GOLD,VIOLET};
    lv_area_t panel=box(0,sheet_y,360,SHEET_HIDDEN-sheet_y);
    if (!_lv_area_is_on(&panel,ctx->clip_area)) return;

    /* Blend directly over the live portrait. Leave the eyes clearer than the
     * label area, without an extra framebuffer or a full-screen scrim. */
    for (int i=0;i<18;i++)
        rect(ctx,0,sheet_y+4*i,360,4,0,SHEET,32+166*luma_ease(i,18)/255);
    rect(ctx,0,sheet_y+72,360,108,0,SHEET,198);
    int offset=sheet_y-SHEET_TOP;
    for (int i=0;i<3;i++) {
        int x=luma_menu_x(i);
        menu_icon(ctx,i,x,SHEET_ICON+offset,colors[i]);
        text_at(ctx,x,SHEET_LABEL+offset,86,ICE,items[i]);
    }
    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.width=3;
    line.color=lv_color_hex(ICE);
    line.opa=220;
    line.round_start=line.round_end=1;
    lv_point_t tip={panel.x1+180,panel.y1+156};
    for (int side=-1;side<=1;side+=2) {
        lv_point_t end={tip.x+side*10,tip.y-6};
        lv_draw_line(ctx,&line,&end,&tip);
    }
}

static void sound_draw(lv_draw_ctx_t *ctx)
{
    text_at(ctx,180,55,180,ICE,"Volume / mute");
    int vol=luma_audio_volume();
    char number[12];
    snprintf(number,sizeof number,"%d%%",vol);
    rect(ctx,69,79,56,56,24,PANEL,255);
    rect(ctx,235,79,56,56,24,PANEL,255);
    rect(ctx,88,105,18,4,2,ICE,255);
    rect(ctx,254,105,18,4,2,ICE,255);
    rect(ctx,261,98,4,18,2,ICE,255);
    text_at(ctx,180,107,90,MINT,number);
    int thumb=luma_thumb_at(vol),radius=adjusting?11:9;
    rect(ctx,VOL_LEFT,VOL_Y-4,VOL_RIGHT-VOL_LEFT,8,4,PANEL,255);
    if (thumb>VOL_LEFT) rect(ctx,VOL_LEFT,VOL_Y-4,thumb-VOL_LEFT,8,4,MINT,255);
    rect(ctx,thumb-radius,VOL_Y-radius,radius*2,radius*2,radius,ICE,255);
    rect(ctx,thumb-4,VOL_Y-4,8,8,4,vol?INK:CORAL,255);
    rect(ctx,62,181,236,51,21,vol?PANEL:MINT,255);
    text_at(ctx,180,206,224,vol?ICE:INK,vol?"Mute speaker":"Unmute speaker");
    if (shown.active && !pairing) {
        rect(ctx,81,241,198,50,20,PANEL,255);
        text_at(ctx,180,266,187,luma_mic_muted()?CORAL:ICE,luma_mic_muted()?"Unmute mic":"Mute mic");
    } else text_at(ctx,180,261,244,VIOLET,"Mic controls during calls");
}

static void api_draw(lv_draw_ctx_t *ctx)
{
    if (qr_visible) {
        /* Keep an out-of-band identity check for the local HTTPS site. */
        char code[30];
        snprintf(code,sizeof code,"SHA-256 %.16s",shown.fingerprint);
        lv_draw_label_dsc_t label;
        lv_draw_label_dsc_init(&label);
        label.font=&luma_caption_font;
        label.color=lv_color_hex(VIOLET);
        label.align=LV_TEXT_ALIGN_CENTER;
        lv_area_t check=box(80,30,200,20);
        lv_draw_label(ctx,&label,&check,code,NULL);
        text_at(ctx,180,294,224,ICE,"Phone and badge must");
        text_at(ctx,180,315,194,MINT,"use the same Wi-Fi.");
        return;
    }
    text_at(ctx,180,82,206,GOLD,"API setup");
    if (shown.active && !pairing) {
        text_at(ctx,180,157,280,ICE,"End your call to set a key.");
        text_at(ctx,180,192,280,MINT,"Press Power to end");
    } else {
        text_at(ctx,180,162,276,ICE,shown.state==LUMA_PORTAL?"QR unavailable":state_text());
        if (!shown.active || shown.state==LUMA_PORTAL) {
            rect(ctx,104,212,152,55,22,MINT,255);
            text_at(ctx,180,239,144,INK,"Try again");
        }
    }
}

/* The left gutter stays clear of the QR quiet zone and caption viewport. */
static void back_hint(lv_draw_ctx_t *ctx)
{
    lv_area_t a=box(14,170,20,21);
    if (!_lv_area_is_on(&a,ctx->clip_area)) return;
    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.width=3;
    line.color=lv_color_hex(MINT);
    line.round_start=line.round_end=1;
    lv_point_t tip={a.x1+16,a.y1+10},tail={a.x1+2,a.y1+10};
    lv_draw_line(ctx,&line,&tail,&tip);
    for (int sign=-1;sign<=1;sign+=2) {
        lv_point_t wing={tip.x-7,tip.y+sign*7};
        lv_draw_line(ctx,&line,&wing,&tip);
    }
}

static void draw(lv_event_t *e)
{
    lv_draw_ctx_t *ctx=lv_event_get_draw_ctx(e);
    switch (page) {
    case HOME: case MENU:
        portrait(ctx);
        if (sheet_y<SHEET_HIDDEN) menu_draw(ctx);
        break;
    case SOUND: sound_draw(ctx); break;
    case CAPTIONS:
        text_at(ctx,180,37,185,ICE,"Captions");
        caption_ui_draw(e,&shown);
        break;
    case API_SETUP: api_draw(ctx); break;
    }
    if (luma_subpage(page)) back_hint(ctx);
}

static void dirty(int x,int y,int w,int h)
{
    lv_area_t a=box(x,y,w,h);
    lv_obj_invalidate_area(art,&a);
}

static void dirty_face(int x,int y,int w,int h)
{
    dirty(face_x()+scale(x)-2,face_y()+scale(y)-2,scale(w)+5,scale(h)+5);
}

static void animate(void)
{
    if (!has_portrait(page)) return;
    luma_motion_t old=motion;
    luma_view_t v=shown;
    uint32_t now=now_ms();
    if (sheet_y!=sheet_target()) {
        int y=luma_slide(sheet_from,sheet_target(),now-sheet_started);
        if (sheet_y!=y) {
            int top=y<sheet_y ? y : sheet_y;
            sheet_y=y;
            if (y==SHEET_HIDDEN && top>335) top=335; /* restore swipe handle */
            dirty(0,top,360,SHEET_HIDDEN-top);
        }
    }
    luma_reaction_apply(&reactions,&v,now);
    luma_expression_t next=luma_animate(&motion,&v,holding,now);
    if (old.dy!=motion.dy) dirty(face_x(),(360-scale(209))/2-6,scale(198),scale(209)+12);
    else {
        if (old.mood!=motion.mood || old.alpha!=motion.alpha || old.tear!=motion.tear) {
            dirty_face(36,84,126,79);
            if (old.mood==LUMA_HAPPY || motion.mood==LUMA_HAPPY) {
                dirty_face(0,47,26,40);
                dirty_face(172,118,26,34);
                dirty_face(148,4,20,22);
            }
            if (old.mood==LUMA_DIZZY || motion.mood==LUMA_DIZZY) dirty_face(29,25,140,43);
            dirty_face(152,29,44,52);
            dirty_face(16,87,44,51);
        }
        if (old.wink!=motion.wink || face.eyes_closed!=next.eyes_closed)
            dirty_face(luma_blink_x,luma_blink_y,luma_blink_w,luma_blink_h);
        if (face.lips!=next.lips)
            dirty_face(luma_smile_x,luma_smile_y,luma_smile_w,luma_smile_h);
    }
    if (luma_hint_tick(&launch_hint,now)) {
        dirty(RIM_X,RIM_Y,RIM_W,RIM_H);
        if (!launch_hint.opacity) ESP_LOGI("Luma","launch hint hidden");
    }
    if (face.meter/4!=next.meter/4) dirty(CALL_DOT_X-8,CALL_DOT_Y-8,16,16);
    face=next;
}
static void clear_qr(void)
{
    if (!qr_visible) return;
    lv_obj_add_flag(pad,LV_OBJ_FLAG_HIDDEN);
    lv_qrcode_update(qr,"expired",7);
    qr_visible=false;
}

static void sync_page(void)
{
    shown=luma_view();
    if (page==API_SETUP && pairing && shown.state==LUMA_PORTAL) {
        if (!qr_visible && lv_qrcode_update(qr,shown.url,strlen(shown.url))==LV_RES_OK) {
            qr_visible=true;
            lv_obj_clear_flag(pad,LV_OBJ_FLAG_HIDDEN);
        }
    } else clear_qr();
    if (page==CAPTIONS) caption_ui_poll(art);
    if (has_portrait(page)) animate();
    lv_obj_invalidate(art);
}

static void cancel_adjustment(void)
{
    preview_pending=false;
    if (!adjusting) return;
    adjusting=false;
    luma_audio_preview_volume(-1);
    dirty(58,78,244,158);
}

static void navigate(luma_page_t next)
{
    cancel_adjustment();
    if (page==API_SETUP && pairing && next!=API_SETUP && luma_view().active)
        luma_cancel();
    tracked=holding=scrolling=false;
    if (next!=CAPTIONS) caption_ui_reset();
    if (has_portrait(page) && has_portrait(next) && page!=next) {
        sheet_from=sheet_y;
        sheet_started=now_ms();
    } else {
        sheet_from=sheet_y=next==MENU?SHEET_TOP:SHEET_HIDDEN;
        motion=(luma_motion_t){0};
        reactions=(luma_reaction_t){0};
    }
    notice_until=0;
    if (next!=HOME) {
        launch_hint.opacity=0;
        luma_stop_effects();
    }
    page=next;
    luma_sensors_enable(page==HOME && !paused);
    if (page==API_SETUP && !luma_view().active) {
        pairing=true;
        luma_begin(true);
    }
    ESP_LOGI("Luma","page %s",((const char *[]){"home","menu","captions","api","sound"})[page]);
    sync_page();
}

static bool power_short(void)
{
    if (sdgoods_cc_power_short()) return true;
    if (!screen || paused || lv_scr_act()!=screen || sdgoods_app_shell_menu_is_open())
        return false;
    tracked=holding=false;
    cancel_adjustment();
    launch_hint.opacity=0;
    luma_view_t v=luma_view();
    if (v.active) {
        if (pairing) {
            navigate(MENU);
            return true;
        }
        ESP_LOGI("Luma","power end");
        luma_cancel();
    } else if (!v.paired || page==API_SETUP) {
        navigate(API_SETUP);
        return true;
    } else {
        pairing=false;
        ESP_LOGI("Luma","power start");
        luma_begin(false);
    }
    sync_page();
    return true;
}

static void set_level(int next)
{
    int v=sugarat_board_audio_get_volume();
    if (next<0) next=0;
    if (next>100) next=100;
    if (v>0 && !next) restore_volume=v;
    adjusting=false;
    luma_stop_effects();
    luma_audio_commit_volume(next);
    if (v!=next) sdgoods_cc_flush();
    dirty(58,78,244,158);
    adjusted_at=now_ms();
    preview_pending=next>0 && !luma_view().active;
    ESP_LOGI("Luma","speaker %d",next);
}

static void volume(luma_touch_t hit)
{
    int v=sugarat_board_audio_get_volume();
    if (hit==TOUCH_UP) set_level(v+10);
    else if (hit==TOUCH_DOWN) set_level(v-10);
    else set_level(v?0:restore_volume);
}

static void drag_level(int x)
{
    int next=luma_volume_at(x);
    if (adjusting && next==luma_audio_volume()) return;
    adjusting=true;
    preview_pending=false;
    luma_audio_preview_volume(next);
    dirty(58,78,244,158);
}

static void interact(luma_mood_t mood)
{
    /* Keep the heart and star effects clear of the introductory lettering. */
    if (launch_hint.opacity) {
        launch_hint.opacity=0;
        dirty(RIM_X,RIM_Y,RIM_W,RIM_H);
    }
    luma_react(&reactions,mood,now_ms());
    luma_cue(mood);
    animate();
    ESP_LOGI("Luma","reaction %d",(int)mood);
}

static void dispatch(luma_touch_t kind)
{
    switch (kind) {
    case TOUCH_MENU: navigate(MENU); break;
    case TOUCH_BACK: navigate(page==MENU?HOME:MENU); break;
    case TOUCH_CHAT: navigate(CAPTIONS); break;
    case TOUCH_API: navigate(API_SETUP); break;
    case TOUCH_SOUND: navigate(SOUND); break;
    case TOUCH_LATEST: caption_ui_scroll(art,0,true); break;
    case TOUCH_RETRY:
        if (page==API_SETUP && !shown.active) navigate(API_SETUP);
        break;
    case TOUCH_UP: case TOUCH_DOWN: case TOUCH_SILENCE: volume(kind); break;
    case TOUCH_MIC:
        if (shown.active && !pairing) { luma_mute(); dirty(78,239,204,54); }
        break;
    case TOUCH_PAT: case TOUCH_STROKE:
        interact(luma_pat(&reactions,now_ms(),kind==TOUCH_STROKE));
        break;
    default: break;
    }
}

static void touch(lv_event_t *e)
{
    lv_event_code_t code=lv_event_get_code(e);
    lv_indev_t *dev=lv_indev_get_act();
    if (paused || !screen) return;
    if (code==LV_EVENT_PRESS_LOST || !dev) {
        if (adjusting) cancel_adjustment();
        tracked=holding=false;
        animate();
        return;
    }
    lv_point_t pos;
    lv_indev_get_point(dev,&pos);
    if (code==LV_EVENT_PRESSED) {
        if (pos.y<50) return;
        tracked=true;
        down=pos;
        /* Hit-test against the row the user actually touched, even if it
         * finishes sliding between the press and the release. */
        press_offset=page==MENU && pos.y>=sheet_y ? sheet_y-SHEET_TOP : 0;
        pressed_at=now_ms();
        scrolling=false;
        moved=page==MENU && pos.y>=SHEET_TOP && pos.y<sheet_y;
        previous_y=pos.y;
        previous_x=pos.x;
        travel=0;
        inside=holding=page==HOME && luma_head(pos.x,pos.y);
        if (holding) animate();
        if (page==SOUND && luma_hit(page,pos.x,pos.y)==TOUCH_GAIN) drag_level(pos.x);
        return;
    }
    if (!tracked) return;
    if (adjusting) {
        if (code==LV_EVENT_RELEASED) {
            tracked=false;
            set_level(luma_volume_at(pos.x));
        } else drag_level(pos.x);
        return;
    }
    int dx=pos.x-down.x,dy=pos.y-down.y;
    if (abs(dx)>=14 || abs(dy)>=14) moved=true;
    if (!luma_head(pos.x,pos.y)) inside=holding=false;
    if (abs(pos.x-previous_x)>=4) {
        travel+=abs(pos.x-previous_x);
        previous_x=pos.x;
    }
    luma_touch_t kind=luma_gesture(page,down.x,down.y-press_offset,dx,dy,moved,travel,inside);
    if (kind==TOUCH_SCROLL) scrolling=true;
    if (scrolling && previous_y!=pos.y) caption_ui_scroll(art,previous_y-pos.y,false);
    previous_y=pos.y;
    if (code!=LV_EVENT_RELEASED) return;
    tracked=holding=false;
    if (scrolling && kind!=TOUCH_BACK) ESP_LOGI("Luma","chat scroll");
    else if (kind==TOUCH_PAT && now_ms()-pressed_at>360) dispatch(TOUCH_STROKE);
    else dispatch(kind);
    animate();
}

static void pause_play(void)
{
    cancel_adjustment();
    paused=true;
    sheet_from=sheet_y=SHEET_HIDDEN;
    launch_hint.opacity=0;
    tracked=holding=false;
    clear_qr();
    luma_sensors_enable(false);
    caption_ui_reset();
    motion=(luma_motion_t){0};
    reactions=(luma_reaction_t){0};
    luma_cancel();
    ESP_LOGI("Luma","paused");
}
static void resume_play(void)
{
    paused=false;
    if (screen) navigate(HOME);
    ESP_LOGI("Luma","resumed");
}
static void release_play(void)
{
    pause_play();
    sdgoods_set_power_short_handler(NULL);
    luma_leave();
    memset(&shown,0,sizeof shown);
    screen=NULL;
    /* Cached immutable images survive an in-process relaunch. */
}

void ui_helloapp_start(void)
{
    if (screen) { lv_scr_load(screen); resume_play(); return; }
    paused=pairing=qr_visible=false;
    screen=lv_obj_create(NULL);
    lv_obj_clear_flag(screen,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(screen,lv_color_hex(BG),0);
    art=lv_obj_create(screen);
    lv_obj_remove_style_all(art);
    lv_obj_set_size(art,360,360);
    lv_obj_clear_flag(art,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(art,draw,LV_EVENT_DRAW_MAIN,NULL);
    pad=lv_obj_create(screen);
    lv_obj_remove_style_all(pad);
    lv_obj_set_size(pad,220,220);
    lv_obj_set_style_radius(pad,20,0);
    lv_obj_set_style_bg_color(pad,lv_color_white(),0);
    lv_obj_set_style_bg_opa(pad,LV_OPA_COVER,0);
    lv_obj_align(pad,LV_ALIGN_CENTER,0,-14);
    lv_obj_clear_flag(pad,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    qr=lv_qrcode_create(pad,180,lv_color_black(),lv_color_white());
    lv_obj_center(qr);
    lv_obj_clear_flag(qr,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(pad,LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(screen,touch,LV_EVENT_PRESSED,NULL);
    lv_obj_add_event_cb(screen,touch,LV_EVENT_PRESSING,NULL);
    lv_obj_add_event_cb(screen,touch,LV_EVENT_RELEASED,NULL);
    lv_obj_add_event_cb(screen,touch,LV_EVENT_PRESS_LOST,NULL);
    if (!rim_mask) rim_mask=heap_caps_malloc(RIM_W*RIM_H,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if (!atlas) enlarge();
    lv_scr_load(screen);
    sugarat_app_shell_bind(screen);
    sugarat_app_shell_set_exit_cb(release_play);
    sugarat_app_shell_set_pause_cb(pause_play);
    sugarat_app_shell_set_resume_cb(resume_play);
    sdgoods_set_power_short_handler(power_short);
    luma_init();
    launch_hint=(luma_hint_t){.started=now_ms(),.opacity=255};
    navigate(HOME);
    ESP_LOGI("Luma","ready, paired=%d, app=%s",shown.paired,SUGARAT_APP_DISPLAY_NAME);
}

void ui_helloapp_poll(void)
{
    if (!screen || paused) return;
    const bool fading=launch_hint.opacity && now_ms()-launch_hint.started>=HINT_HOLD_MS;
    const bool moving=has_portrait(page) && (sheet_y!=sheet_target() || fading ||
        live(shown.state) || motion.mood || motion.nodding || reactions.pose.mood);
    if (lv_tick_elaps(last_draw)<(moving?33U:page==CAPTIONS?75U:95U)) return;
    last_draw=lv_tick_get();
    luma_view_t v=luma_view();
    if (preview_pending && now_ms()-adjusted_at>=180) {
        preview_pending=false;
        /* Audition only the last adjustment, off-call, through the same mixer. */
        if (page==SOUND && !v.active && !adjusting && luma_audio_volume()>0)
            luma_cue(LUMA_HAPPY);
    }
    if (v.state!=shown.state || v.paired!=shown.paired || v.active!=shown.active) {
        bool finished=shown.active && !v.active;
        if (!v.active && pairing) {
            pairing=false;
            if (page==API_SETUP && v.state==LUMA_PENDING) {
                navigate(HOME);
                notice_until=now_ms()+1800;
                return;
            }
        }
        if (finished && page==API_SETUP && !pairing && v.state==LUMA_IDLE) {
            navigate(API_SETUP);
            return;
        }
        if (finished && !pairing && page!=API_SETUP && v.state>=LUMA_WIFI_ERROR) {
            navigate(HOME);
            notice_until=now_ms()+3600;
        }
        if (finished) caption_ui_reset();
        sync_page();
    } else if (page==CAPTIONS) caption_ui_poll(art);
    else if (has_portrait(page)) {
        shown=v;
        if (notice_until && !notice()) { notice_until=0; dirty(RIM_X,RIM_Y,RIM_W,RIM_H); }
        if (page==HOME && luma_shaken() && !tracked) interact(luma_shake_mood(&reactions,now_ms()));
        else animate();
    }
}
