#include "luma_caption.h"
#include <string.h>

/* The transport validates whole UTF-8 messages. Also guard malformed strings
 * here so a broken fragment can never read beyond the terminating NUL. */
static uint32_t decode(const unsigned char **src)
{
    unsigned c=*(*src)++;
    if (c<128) return c;
    if (c<0xc2 || c>0xf4) return 0xfffd;
    int n=c<0xe0?1:c<0xf0?2:3;
    unsigned min=n==1?128:n==2?2048:65536;
    c&=0x7f>>(n+1);
    while (n--) {
        if ((**src&0xc0)!=0x80) return 0xfffd;
        c=(c<<6)|(*(*src)++&63);
    }
    return c<min || c>0x10ffff || (c>=0xd800 && c<=0xdfff) ? 0xfffd : c;
}

static cap_message_t *new_message(cap_history_t *h,unsigned who)
{
    if (h->count==CAP_HISTORY) {
        h->first=(h->first+1)%CAP_HISTORY;
        --h->count;
    }
    cap_message_t *m=&h->message[(h->first+h->count++)%CAP_HISTORY];
    memset(m,0,sizeof(*m));
    m->id=++h->sequence;
    m->who=who;
    m->rows=1;
    return m;
}

static cap_message_t *continuation(cap_history_t *h,unsigned who,bool timed,uint32_t start)
{
    if (!h->count) return NULL;
    unsigned tail=(h->first+h->count-1)%CAP_HISTORY;
    cap_message_t *m=&h->message[tail];
    if (m->who!=who) {
        /* The end of a sentence can arrive just after the other speaker
         * starts. Only join overlapping, timestamped fragments. */
        if (h->count<2 || !timed || !m->timed || start>=m->end_ms) return NULL;
        m=&h->message[(tail+CAP_HISTORY-1)%CAP_HISTORY];
        if (m->who!=who || !m->timed || start<m->end_ms) return NULL;
    }
    if (timed && m->timed && start>m->end_ms && start-m->end_ms>=1600) return NULL;
    return m;
}

bool cap_append(cap_history_t *h,unsigned who,const char *text,uint32_t start,uint32_t end)
{
    if (!h || who>=CAP_SPEAKERS || !text || !*text) return false;
    bool timed=start!=UINT32_MAX && end!=UINT32_MAX && end>=start;
    cap_message_t *m=continuation(h,who,timed,start);
    if (m && m->break_after) m=NULL;
    const unsigned char *p=(const unsigned char *)text;
    bool changed=false;
    while (*p) {
        uint32_t c=decode(&p);
        if (c=='\t') c=' ';
        if (c=='\n') {
            if (m && m->line[m->rows-1].count) {
                if (m->rows<CAP_ROWS) ++m->rows;
                else { m->break_after=true; m=NULL; }
                changed=true;
            }
            continue;
        }
        if (c<32 || (c>=127 && c<160) || c==0xfe0f || c==0x200d) continue;
        if (c>0xffff) c=0xfffd;
        unsigned units=cap_width(c);
        if (m && m->line[m->rows-1].units+units>CAP_COLS) {
            if (m->rows<CAP_ROWS) ++m->rows;
            else m=NULL;
        }
        if (!m) m=new_message(h,who);
        if (timed) {
            if (!m->timed) m->start_ms=start;
            if (m->end_ms<end) m->end_ms=end;
            m->timed=true;
        }
        cap_row_t *row=&m->line[m->rows-1];
        row->glyph[row->count++]=(uint16_t)c;
        row->units+=units;
        if (m->width<row->units) m->width=row->units;
        changed=true;
    }
    if (changed) h->revision++;
    return changed;
}

/* Positive delta moves towards newer messages. When reading history anchor
 * the first visible bubble, even if an earlier bubble grows or rolls off. */
bool cap_snapshot(const cap_history_t *h,cap_window_t *win,int delta,bool latest)
{
    if (!h || !h->count) {
        if (win->count==0 && win->following) return false;
        memset(win,0,sizeof(*win));
        win->following=true;
        return true;
    }
    if (!delta && !latest && win->revision==h->revision && win->count) return false;
    uint32_t anchor=win->count && !win->following && !latest ? win->message[0].id : 0;
    int total=0, top=0;
    for (unsigned i=0;i<h->count;i++) {
        const cap_message_t *m=cap_at(h,i);
        if (anchor==m->id) top=total-win->y;
        total+=cap_height(m)+CAP_GAP;
    }
    total-=CAP_GAP;
    int limit=total>CAP_HEIGHT ? total-CAP_HEIGHT : 0;
    if (!anchor) top=limit;
    if (latest || delta>limit-top) top=limit;
    else if (delta < -top) top=0;
    else top+=delta;
    if (win->count && win->revision==h->revision && top==win->top) return false;
    win->top=top;
    win->limit=limit;
    win->following=top==limit;
    win->revision=h->revision;
    win->count=0;
    int y=-top;
    for (unsigned i=0;i<h->count && y<CAP_HEIGHT;i++) {
        const cap_message_t *m=cap_at(h,i);
        int height=cap_height(m);
        if (y+height>0 && win->count<CAP_VISIBLE) {
            if (!win->count) win->y=y;
            win->message[win->count++]=*m;
        }
        y+=height+CAP_GAP;
    }
    return true;
}
