/* Chat is drawn on the portrait layer, in LVGL's UI thread. */
#include "luma_gesture.h"
#include "luma_caption_ui.h"
#include "luma_caption.h"
#include "caption_index.h"
#include <string.h>

/* Luma Caption Bitmap, OFL 1.1. Attribution and license are in the asset. */
extern const uint8_t bitmap[] asm("_binary_caption_font_dat_start");

static bool describe(const lv_font_t *font,lv_font_glyph_dsc_t *d,uint32_t cp,uint32_t next)
{
    (void)next;
    if (cp<32) return false;
    const unsigned w=cap_width(cp)*8;
    *d=(lv_font_glyph_dsc_t){.resolved_font=font,.adv_w=w,.box_w=w,.box_h=16,.bpp=1};
    return true;
}

static const uint8_t *glyph(const lv_font_t *font,uint32_t cp)
{
    (void)font;
    return bitmap+caption_offset(cp);
}

const lv_font_t luma_caption_font={
    .get_glyph_dsc=describe,.get_glyph_bitmap=glyph,.line_height=20,.base_line=2
};

LV_FONT_DECLARE(si_yuan_black_icon_16);
static cap_window_t visible;

void caption_ui_reset(void)
{
    memset(&visible,0,sizeof(visible));
}

static bool show_latest(void)
{
    return visible.limit && !visible.following;
}

void caption_ui_scroll(lv_obj_t *art,int delta,bool latest)
{
    if (latest && !show_latest()) return;
    if (luma_caption_read(&visible,delta,latest)) {
        lv_area_t a;
        lv_obj_get_coords(art,&a);
        lv_area_t body={a.x1+53,a.y1+CAP_TOP,a.x1+316,a.y1+CAP_TOP+CAP_HEIGHT-1};
        lv_area_t foot={a.x1+100,a.y1+289,a.x1+259,a.y1+348};
        lv_obj_invalidate_area(art,&body);
        lv_obj_invalidate_area(art,&foot);
    }
}

void caption_ui_poll(lv_obj_t *art)
{
    caption_ui_scroll(art,0,false);
}

static void rect(lv_draw_ctx_t *ctx,lv_area_t a,int radius,uint32_t color)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius=radius;
    d.bg_opa=LV_OPA_COVER;
    d.bg_color=lv_color_hex(color);
    lv_draw_rect(ctx,&d,&a);
}

static void title(lv_draw_ctx_t *ctx,int cx,int cy,int width,uint32_t ink,const char *text)
{
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.font=&si_yuan_black_icon_16;
    d.color=lv_color_hex(ink);
    d.align=LV_TEXT_ALIGN_CENTER;
    int height=lv_font_get_line_height(d.font);
    lv_area_t a={cx-width/2,cy-height/2,cx-width/2+width-1,cy-height/2+height-1};
    lv_draw_label(ctx,&d,&a,text,NULL);
}

static void bubble(lv_draw_ctx_t *ctx,int ox,int y,const cap_message_t *m)
{
    const bool user=m->who==CAP_USER;
    const int x=ox+cap_left(m), w=cap_bubble_width(m), h=cap_height(m);
    lv_area_t a={x,y,x+w-1,y+h-1};
    if (!_lv_area_is_on(&a,ctx->clip_area)) return;
    const uint32_t fill=user?0x163b46:0x332952;
    rect(ctx,a,14,fill);
    int edge=user?x+w-14:x;
    rect(ctx,(lv_area_t){edge,y+h-14,edge+13,y+h-1},4,fill);
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.font=&si_yuan_black_icon_16;
    d.color=lv_color_hex(user?0x66f3d2:0xffcd74);
    d.align=user?LV_TEXT_ALIGN_RIGHT:LV_TEXT_ALIGN_LEFT;
    lv_area_t name={x+12,y+3,x+w-13,y+24};
    lv_draw_label(ctx,&d,&name,user?"You":"Luma",NULL);

    d.color=lv_color_hex(0xf7f4ff);
    d.font=&luma_caption_font;
    for (unsigned row=0;row<m->rows;row++) {
        const cap_row_t *r=&m->line[row];
        lv_point_t pos={x+12,y+25+20*(int)row};
        if (pos.y>ctx->clip_area->y2 || pos.y+19<ctx->clip_area->y1) continue;
        for (unsigned i=0;i<r->count;i++) {
            lv_draw_letter(ctx,&d,&pos,r->glyph[i]);
            pos.x+=8*cap_width(r->glyph[i]);
        }
    }
}

static void empty(lv_draw_ctx_t *ctx,int x,int y,bool live)
{
    rect(ctx,(lv_area_t){x+139,y+97,x+193,y+132},13,0x332952);
    rect(ctx,(lv_area_t){x+139,y+121,x+150,y+132},3,0x332952);
    rect(ctx,(lv_area_t){x+170,y+122,x+223,y+157},13,0x163b46);
    rect(ctx,(lv_area_t){x+212,y+146,x+223,y+157},3,0x163b46);
    for (int i=0;i<3;i++) {
        int px=x+153+10*i;
        rect(ctx,(lv_area_t){px,y+111,px+5,y+116},3,0xffcd74);
        rect(ctx,(lv_area_t){px+31,y+136,px+36,y+141},3,0x66f3d2);
    }
    title(ctx,x+180,y+188,240,0xf7f4ff,live?"Waiting for speech":"Your chat starts here");
    if (!live) title(ctx,x+180,y+212,240,0xbdb4de,"Captions appear during calls");
}

static void messages(lv_draw_ctx_t *ctx,int x,int y,bool live)
{
    if (!visible.count) {
        empty(ctx,x,y,live);
        return;
    }
    int top=y+CAP_TOP+visible.y;
    for (unsigned i=0;i<visible.count;i++) {
        const cap_message_t *m=&visible.message[i];
        /* Do not leave a thin strip of a previous bubble along the edge. */
        if (top+cap_height(m)>y+CAP_TOP+6 && top<y+CAP_TOP+CAP_HEIGHT-6)
            bubble(ctx,x,top,m);
        top+=cap_height(m)+CAP_GAP;
    }
    if (visible.limit) {
        int h=116*CAP_HEIGHT/(visible.limit+CAP_HEIGHT);
        if (h<16) h=16;
        int ty=y+102+(116-h)*visible.top/visible.limit;
        rect(ctx,(lv_area_t){x+312,y+102,x+314,y+217},2,0x332952);
        rect(ctx,(lv_area_t){x+312,ty,x+314,ty+h-1},2,0xb0a1ff);
    }
}

void caption_ui_draw(lv_event_t *event,const luma_view_t *v)
{
    lv_area_t a, clip;
    lv_obj_get_coords(lv_event_get_target(event),&a);
    const int x=a.x1,y=a.y1;
    lv_draw_ctx_t *ctx=lv_event_get_draw_ctx(event);
    const lv_area_t *saved=ctx->clip_area;
    const lv_area_t viewport={x+53,y+CAP_TOP,x+315,y+CAP_TOP+CAP_HEIGHT-1};
    if (_lv_area_intersect(&clip,saved,&viewport)) {
        ctx->clip_area=&clip;
        messages(ctx,x,y,v->state==LUMA_SPEAK || v->state==LUMA_LISTEN || v->state==LUMA_MUTED);
        ctx->clip_area=saved;
    }
    if (show_latest()) {
        rect(ctx,(lv_area_t){x+125,y+295,x+234,y+326},16,0x203953);
        title(ctx,x+180,y+310,100,0x66f3d2,"Latest");
    }
}
