#include "ptp_core.h"
#include <string.h>

static void put16(uint8_t *p, uint16_t n)
{ p[0] = (uint8_t)n; p[1] = (uint8_t)(n >> 8); }
static void put32(uint8_t *p, uint32_t n)
{ unsigned i; for (i=0;i<4;i++) p[i]=(uint8_t)(n >> (8*i)); }
static void initReport(uint8_t *r, uint8_t button, uint16_t scan)
{ memset(r, 0, CORE_REPORT_LEN); r[0]=5; put16(r+46,scan); r[49]=button & 1; }
static void addContact(uint8_t *r, const PTP_SLOT *s, int down)
{
    uint8_t *p=r+1+9*r[48]++;
    p[0]=(uint8_t)(down ? 3 : 1);
    put32(p+1,s->cid); put16(p+5,s->x); put16(p+7,s->y);
}
static int findFinger(const PTP_FINGER *f, unsigned n, uint8_t fid)
{
    unsigned i;
    for (i=0;i<n;i++) if (f[i].FingerId==fid && f[i].ContactStatus &&
                          !f[i].ContactType) return (int)i;
    return -1;
}
unsigned PtpUpdate(PTP_CONTACT_STATE *s, const PTP_FINGER *f, unsigned count,
                   uint8_t button, uint16_t scan, uint8_t r[2][CORE_REPORT_LEN])
{
    unsigned i, j, nr=1;
    uint16_t present=0;
    for (i=0;i<count;i++) if (f[i].FingerId && f[i].FingerId<16 &&
                             f[i].ContactStatus && !f[i].ContactType)
        present|=(uint16_t)(1u<<f[i].FingerId);
    s->ignored&=present;
    initReport(r[0],button,scan);
    for (i=0;i<CORE_CONTACTS;i++) if (s->slots[i].fid) {
        int k=findFinger(f,count,s->slots[i].fid);
        if (k>=0) {
            s->slots[i].x=f[k].X > 2832 ? 2832 : f[k].X;
            s->slots[i].y=(uint16_t)(2364-(f[k].Y > 2364 ? 2364 : f[k].Y));
        }
        addContact(r[0],s->slots+i,k>=0);
        if (k<0) s->slots[i].fid=0;
    }
    for (i=0;i<count;i++) {
        if (!f[i].FingerId || f[i].FingerId>=16 || !f[i].ContactStatus || f[i].ContactType ||
            (s->ignored & (1u<<f[i].FingerId))) continue;
        for (j=0;j<CORE_CONTACTS;j++) if (s->slots[j].fid==f[i].FingerId) break;
        if (j<CORE_CONTACTS) continue;
        for (j=0;j<CORE_CONTACTS;j++) if (!s->slots[j].fid) break;
        if (j==CORE_CONTACTS) {
            s->ignored|=(uint16_t)(1u<<f[i].FingerId);
            continue;
        }
        if (r[nr-1][48]==CORE_CONTACTS && nr==1) {
            unsigned k;
            nr=2; initReport(r[1],button,(uint16_t)(scan+1));
            for (k=0;k<CORE_CONTACTS;k++) if (s->slots[k].fid)
                addContact(r[1],s->slots+k,1);
        }
        s->slots[j].fid=f[i].FingerId;
        if (++s->nextCid==0) ++s->nextCid;
        s->slots[j].cid=s->nextCid;
        s->slots[j].x=f[i].X > 2832 ? 2832 : f[i].X;
        s->slots[j].y=(uint16_t)(2364-(f[i].Y > 2364 ? 2364 : f[i].Y));
        addContact(r[nr-1],s->slots+j,1);
    }
    return nr;
}
unsigned PtpTips(const uint8_t *r)
{
    unsigned i,n=0;
    for(i=0;i<r[48] && i<CORE_CONTACTS;i++) if(r[1+9*i]&2) n++;
    return n;
}
int PtpSameContacts(const uint8_t *a, const uint8_t *b)
{
    unsigned i;
    if (a[48]!=b[48] || a[49]!=b[49] || a[48]>CORE_CONTACTS) return 0;
    for(i=0;i<a[48];i++)
        if(memcmp(a+1+9*i,b+1+9*i,5)) return 0;
    return 1;
}
int PtpQueuePush(PTP_QUEUE *q, const uint8_t *r, uint32_t tick)
{
    unsigned i, pos;
    int edge=!q->havePrevious || !PtpSameContacts(q->previous,r) || PtpTips(r)!=r[48];
    if(q->count && !edge) {
        PTP_QUEUE_ENTRY *tail=q->entries+(q->head+q->count-1)%CORE_QUEUE_SIZE;
        /* Only the adjacent tail can be replaced. Never search backwards
         * across button transitions or a release/re-down boundary. */
        if(!tail->edge && PtpSameContacts(tail->report,r)) {
            memcpy(tail->report,r,CORE_REPORT_LEN); tail->tick=tick;
            q->coalesced++; goto accepted;
        }
    }
    if(q->count==CORE_QUEUE_SIZE) {
        for(i=0;i<q->count;i++) if(!q->entries[(q->head+i)%CORE_QUEUE_SIZE].edge) break;
        if(i==q->count) { q->overflows++; return 0; }
        for(;i+1<q->count;i++) q->entries[(q->head+i)%CORE_QUEUE_SIZE]=q->entries[(q->head+i+1)%CORE_QUEUE_SIZE];
        q->count--; q->coalesced++;
    }
    pos=(q->head+q->count)%CORE_QUEUE_SIZE;
    memcpy(q->entries[pos].report,r,CORE_REPORT_LEN);
    q->entries[pos].tick=tick; q->entries[pos].edge=(uint8_t)edge;
    q->count++; if(q->count>q->highWater) q->highWater=q->count;
accepted:
    memcpy(q->previous,r,CORE_REPORT_LEN); q->havePrevious=1;
    return 1;
}
static unsigned bitCount(uint16_t v)
{ unsigned n=0; while(v) { n+=v&1; v>>=1; } return n; }
int PtpRawPush(PTP_RAW_ASSEMBLER *a, const uint8_t p[16],
               PTP_FINGER out[16], unsigned *count, uint8_t *button)
{
    unsigned i,n=p[15]&15;
    uint16_t ts=(uint16_t)((p[0]<<8)|p[1]);
    *count=0; *button=(p[8]>>2)&1;
    if(p[8]&2) { a->discarded++; a->pending=0; return -1; }
    if(a->pending && (a->timestamp!=ts || a->expected!=n)) {
        a->discarded++; a->pending=0;
    }
    if(!a->pending) {
        memset(a->fingers,0,sizeof(a->fingers)); a->seen=0;
        a->timestamp=ts; a->expected=(uint8_t)n; a->pending=1;
    }
    if(n) for(i=0;i<2;i++) {
        const uint8_t *b=p+2+7*i;
        uint8_t id=b[6]>>4;
        PTP_FINGER *f;
        if(!id) continue;
        f=a->fingers+id;
        f->FingerId=id; f->ContactType=b[0]>>6; f->ContactStatus=b[2]>>6;
        f->X=(uint16_t)(((b[0]&63)<<8)|b[1]);
        f->Y=(uint16_t)(((b[2]&63)<<8)|b[3]); f->Z=b[4]; f->Area=b[5];
        a->seen|=(uint16_t)(1u<<id);
    }
    if(!(p[8]&1) && n>2) return 0;
    a->pending=0;
    if(bitCount(a->seen)!=n) { a->discarded++; return -1; }
    for(i=1;i<16;i++) if(a->fingers[i].ContactStatus && !a->fingers[i].ContactType)
        out[(*count)++]=a->fingers[i];
    a->completed++;
    return 1;
}
