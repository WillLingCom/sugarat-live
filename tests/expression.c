/* Exercise the real expression selector without any device, Wi-Fi or API. */
#include <assert.h>
#include <stdio.h>
#include "luma_motion.h"
#include "luma_interact.h"

int main(void)
{
    luma_hint_t hint={.started=UINT32_MAX-1450U,.opacity=255};
    assert(!luma_hint_tick(&hint,hint.started+2639U) && hint.opacity==255);
    for (unsigned t=2640;t<=3000;t++) {
        unsigned before=hint.opacity;
        bool changed=luma_hint_tick(&hint,hint.started+t);
        assert(hint.opacity<=before && changed==(hint.opacity!=before));
        if (t==2820) assert(hint.opacity>=126 && hint.opacity<=130);
    }
    assert(!hint.opacity && !luma_hint_tick(&hint,hint.started+10U));
    hint=(luma_hint_t){.started=1024,.opacity=255};
    assert(luma_hint_tick(&hint,5800) && !hint.opacity);
    hint=(luma_hint_t){.started=1024,.opacity=255};
    hint.opacity=0; /* Power, menu or pause during launch. */
    assert(!luma_hint_tick(&hint,3830) && !hint.opacity);
    puts("PASS launch-only hint, fade, dismissal, skipped frames and clock wrap");

    int prior=360;
    for (unsigned ms=0;ms<=210;ms++) {
        int y=luma_slide(360,180,ms);
        assert(y<=prior && y>=180);
        assert(luma_slide(180,360,ms)==540-y);
        prior=y;
    }
    assert(prior==180 && luma_slide(239,360,0)==239);
    assert(luma_slide(239,360,500)==360);
    puts("PASS menu slide, reversal and skipped frames");

    luma_view_t v={.state=LUMA_IDLE};
    unsigned changes=0;
    luma_expression_t last=luma_expression(&v,false,0);
    for(unsigned t=0;t<8700;t+=100) {
        luma_expression_t f=luma_expression(&v,false,t);
        assert(!f.meter && f.lips==LIPS_REST);
        if(f.eyes_closed!=last.eyes_closed) ++changes;
        last=f;
    }
    assert(changes==4);
    luma_expression_t f=luma_expression(&v,true,1300);
    assert(f.eyes_closed && f.lips==LIPS_OPEN);
    v.active=true;
    v.state=LUMA_LISTEN;
    v.level=7;
    f=luma_expression(&v,false,160);
    assert(!f.eyes_closed && f.lips==LIPS_REST && f.meter==7);
    v.state=LUMA_SPEAK;
    assert(luma_expression(&v,false,160).lips==LIPS_OPEN);
    assert(luma_expression(&v,false,480).lips==LIPS_SMALL);
    v.level=1;
    assert(luma_expression(&v,false,160).lips==LIPS_SMALL);
    v.level=0;
    assert(luma_expression(&v,false,160).lips==LIPS_REST);
    v.level=9;
    v.state=LUMA_MUTED;
    f=luma_expression(&v,false,2500);
    assert(f.eyes_closed && !f.meter && f.lips==LIPS_REST);
    v.state=LUMA_PORTAL;
    f=luma_expression(&v,true,3300);
    assert(!f.eyes_closed && !f.meter && f.lips==LIPS_REST);
    v.state=LUMA_CLOUD;
    assert(luma_expression(&v,false,800).meter==4);
    v.state=LUMA_TLS_ERROR;
    v.active=false;
    assert(luma_expression(&v,false,UINT32_MAX).lips==LIPS_SMALL);
    puts("PASS blink, press, listen, speak, silence, mute, QR, connecting, error");
    for (int strength=0;strength<=1;strength++) for (int kind=0;kind<=LUMA_DIZZY;kind++) {
        luma_motion_t m={0};
        uint32_t start=UINT32_MAX-150;
        v=(luma_view_t){.state=kind>=LUMA_SHY?LUMA_SPEAK:LUMA_LISTEN,.active=true,
                        .pose={.mood=kind,.started_ms=start,.strong=strength}};
        for (int t=0;t<=1000;t+=10) {
            f=luma_animate(&m,&v,false,start+t);
            assert(m.dy>=-5 && m.dy<=4 && m.tear<=(kind==LUMA_DIZZY?11:5));
            if (t==300 && kind) {
                assert(m.alpha==(strength?255:166));
                if (kind==LUMA_HAPPY || kind==LUMA_SHY) assert(f.eyes_closed);
                if (kind==LUMA_CARE) assert(f.lips==LIPS_REST);
                if (kind==LUMA_SURPRISE) assert(f.lips==LIPS_SMALL);
                if (kind==LUMA_PLAYFUL) assert(m.wink && !f.eyes_closed);
            }
            if (t==900) assert(!m.wink);
        }
        v.pose=(luma_pose_t){0};
        luma_animate(&m,&v,false,start+1010);
        luma_animate(&m,&v,false,start+1270);
        assert(!m.alpha && !m.dy && !m.wink && m.mood==LUMA_NATURAL);
        v.state=LUMA_MUTED;
        assert(luma_animate(&m,&v,false,start+1300).eyes_closed && !m.alpha);
    }
    puts("PASS nine looks, two intensities, eye masks, easing, clock wrap, reset");
    luma_reaction_t r={0};
    assert(luma_pat(&r,100,false)==LUMA_HAPPY);
    assert(luma_pat(&r,250,false)==LUMA_HAPPY);
    assert(luma_pat(&r,410,false)==LUMA_ANGRY);
    assert(luma_shake_mood(&r,900)==LUMA_DIZZY);
    assert(luma_shake_mood(&r,4000)==LUMA_ANGRY);
    assert(luma_pat(&r,4500,true)==LUMA_PET);
    assert(luma_shake_mood(&r,6200)==LUMA_DIZZY);
    luma_react(&r,LUMA_PET,7000);
    v=(luma_view_t){.state=LUMA_IDLE};
    luma_reaction_apply(&r,&v,7350);
    luma_motion_t model={0};
    assert(luma_animate(&model,&v,false,7350).eyes_closed && model.mood==LUMA_PET);
    luma_imu_t imu={0};
    int raw[]={0,0,8192,0,0,0};
    for (int t=0;t<1600;t+=40) {
        raw[0]=t==320 ? 16000 : (t%200)*14;
        assert(!luma_detect(&imu,raw,t));
    }
    raw[0]=20000; assert(!luma_detect(&imu,raw,1760));
    raw[0]=-21000; assert(!luma_detect(&imu,raw,1880));
    raw[0]=20000; assert(luma_detect(&imu,raw,2000));
    for (int t=2100;t<4300;t+=100) {
        raw[0]=-raw[0];
        assert(!luma_detect(&imu,raw,t));
    }
    puts("PASS local touch, shake reversal, knock rejection, cooldown, soothing and idle animation");
    return 0;
}
