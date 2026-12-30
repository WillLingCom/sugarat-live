#include "luma.h"
#include "luma_gesture.h"
#include <assert.h>
#include <stdio.h>
#include <stdatomic.h>
#include <string.h>

typedef int esp_err_t;
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(p) assert(++*(p)==1)
#define portEXIT_CRITICAL(p) assert(--*(p)==0)
#define ESP_LOGI(...) ((void)0)
enum { BLOCK=240, ESP_OK=0, ESP_ERR_INVALID_STATE=1, ESP_ERR_INVALID_ARG=2,
       BOARD_AUDIO_PA_EN_GPIO=1, BOARD_AUDIO_PA_EN_ACTIVE_LEVEL=1 };
static struct {int16_t stereo[2*BLOCK];} scratch;
static int speaker=1,pin,level=30,saved,flushes,calls,peak;
static int restore_volume=30;
static bool adjusting,preview_pending;
static uint32_t adjusted_at;
static luma_view_t view;
luma_view_t luma_view(void){return view;}
static int sugarat_board_audio_get_volume(void){return level;}
/* The shared board setter switches the PA off outside BGM playback. */
static void sugarat_board_audio_set_volume(int v){level=v;pin=0;}
static int gpio_set_level(int p,int v){pin=v;return 0;}
static int gpio_get_level(int p){return pin;}
void luma_stop_effects(void){}
static void dirty(int x,int y,int w,int h){}
static unsigned now_ms(void){return 10;}
static void sdgoods_cc_flush(void){saved=level;flushes++;}
static int transfer_block(bool in,void *p,size_t bytes) {
    int16_t *s=p;
    assert(!in && bytes<=sizeof scratch && bytes%4==0);
    for(size_t i=0;i<bytes/2;i+=2){
        assert(s[i]==s[i+1]);
        if(abs(s[i])>peak)peak=abs(s[i]);
    }
    calls++;
    return 0;
}
#include "volume.inc"

static int measure(int count){
    int16_t src[480];
    for(int i=0;i<count;i++) src[i]=(i%2)?INT16_MIN:INT16_MAX;
    peak=calls=0;
    assert(luma_audio_write(src,count)==0 && calls==(count+239)/240);
    assert(pin==(luma_audio_volume()>0));
    return peak;
}
int main(void){
    assert(amplifier(true)==ESP_OK && pin);
    int prev=-1;
    for(int v=0;v<=100;v++){
        drag_level(luma_thumb_at(v));
        int a=measure(480),b=measure(183);
        assert(a==b && a>prev && a==32768*v*(v+100)/20000);
        assert(!flushes && level==30);
        prev=a;
    }
    cancel_adjustment();
    assert(!adjusting && luma_audio_volume()==30 && !flushes);
    drag_level(180);set_level(50);
    assert(saved==50 && level==50 && flushes==1 && pin && preview_pending);
    volume(TOUCH_UP);
    assert(saved==60 && pin && measure(480)>12000);
    volume(TOUCH_SILENCE);
    assert(!pin && saved==0 && !measure(480) && !preview_pending);
    volume(TOUCH_SILENCE);assert(saved==60 && measure(480)>12000);
    view.active=true;volume(TOUCH_DOWN);
    assert(!preview_pending && saved==50 && measure(480)==12288);
    amplifier(false);set_level(80);assert(!pin && saved==80 && !amp_requested);
    level=saved;assert(luma_audio_volume()==80);
    printf("PASS 101 levels, 480/183 samples, stereo, live drag, PA, release/save, cancel, mute/restore, no in-call preview\n");
}
