#include "../driver/ptp_core.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint32_t cid(const uint8_t *r,unsigned i)
{ const uint8_t *p=r+2+9*i; return p[0]|(p[1]<<8)|(p[2]<<16)|((uint32_t)p[3]<<24); }
static PTP_FINGER finger(unsigned id,unsigned x)
{ PTP_FINGER f={0}; f.FingerId=(uint8_t)id;f.ContactStatus=1;f.X=(uint16_t)x;f.Y=500;return f; }
static void packet(uint8_t *p,unsigned ts,unsigned n,int eof,unsigned a,unsigned b)
{
    memset(p,0,16); p[0]=(uint8_t)(ts>>8);p[1]=(uint8_t)ts;
    p[8]=(uint8_t)((a<<4)|(eof ? 1:0));p[15]=(uint8_t)((b<<4)|n);
    if(a) p[4]=0x40; if(b) p[11]=0x40;
}
int main(void)
{
    PTP_CONTACT_STATE s={0}; PTP_QUEUE q={0}; PTP_RAW_ASSEMBLER a={0};
    PTP_FINGER f[16],out[16]; uint8_t r[2][50],old[50],p[16],btn;
    unsigned i,n,nr; uint32_t oldCid;
    f[0]=finger(1,100);
    assert(PtpUpdate(&s,f,1,0,10,r)==1); oldCid=cid(r[0],0);
    assert(PtpTips(r[0])==1 && r[0][48]==1);
    PtpUpdate(&s,f,1,0,20,r); assert(cid(r[0],0)==oldCid);
    PtpUpdate(&s,NULL,0,0,30,r);
    assert(PtpTips(r[0])==0 && r[0][48]==1 && cid(r[0],0)==oldCid);
    PtpUpdate(&s,f,1,0,31,r); assert(cid(r[0],0)!=oldCid);
    /* Real lifts must never extrapolate or reuse a recent contact ID. */
    assert(r[0][6]==100 && r[0][7]==0);
    for(i=0;i<3;i++) f[i]=finger(i+1,100+i);
    PtpUpdate(&s,f,3,0,40,r);
    f[2]=finger(4,400); PtpUpdate(&s,f,3,0,50,r);
    assert(PtpTips(r[0])==3 && r[0][48]==4); /* 3 tips + explicit old-ID up */
    for(i=0;i<5;i++) f[i]=finger(i+1,200+i);
    PtpUpdate(&s,f,5,0,60,r);
    for(i=0;i<5;i++) f[i]=finger(i+6,300+i);
    nr=PtpUpdate(&s,f,5,0,70,r);
    assert(nr==2 && r[0][48]==5 && PtpTips(r[0])==0 && PtpTips(r[1])==5);
    /* A sixth contact stays suppressed for its lifetime, even after
     * an older finger lifts. A genuinely new seventh contact may enter. */
    memset(&s,0,sizeof(s));
    for(i=0;i<6;i++) f[i]=finger(i+1,100+i);
    PtpUpdate(&s,f,6,0,71,r);assert(PtpTips(r[0])==5);
    PtpUpdate(&s,f+1,5,0,72,r);assert(PtpTips(r[0])==4);
    f[6]=finger(7,777);PtpUpdate(&s,f+1,6,0,73,r);assert(PtpTips(r[0])==5);
    /* Saturated consumer: thousands of moves become first-down + latest
     * move, with a following release kept in order. */
    memset(&s,0,sizeof(s)); f[0]=finger(1,100);
    PtpUpdate(&s,f,1,0,80,r);assert(PtpQueuePush(&q,r[0],80));
    for(i=0;i<10000;i++) {
        f[0].X=(uint16_t)(100+i%1000); PtpUpdate(&s,f,1,0,(uint16_t)i,r);
        assert(PtpQueuePush(&q,r[0],i));
    }
    assert(q.count==2 && q.coalesced==9999);
    PtpUpdate(&s,NULL,0,0,90,r);assert(PtpQueuePush(&q,r[0],90));
    assert(q.count==3 && PtpTips(q.entries[2].report)==0);
    /* A button-down report between compatible moves is a barrier. */
    memset(&q,0,sizeof(q));memset(&s,0,sizeof(s));
    PtpUpdate(&s,f,1,0,100,r);PtpQueuePush(&q,r[0],100);memcpy(old,r[0],50);
    old[49]=1;PtpQueuePush(&q,old,101);old[49]=0;PtpQueuePush(&q,old,102);
    assert(q.count==3 && q.entries[0].report[49]==0 && q.entries[1].report[49]==1);
    /* All-transition overflow is reported, not silently dropped. */
    memset(&q,0,sizeof(q));
    for(i=0;i<64;i++) { old[49]=(uint8_t)(i&1);assert(PtpQueuePush(&q,old,i)); }
    old[49]=0;assert(!PtpQueuePush(&q,old,65));assert(q.count==64 && q.overflows==1);
    /* Delayed second packet of a three-contact frame retains all IDs. */
    packet(p,65535,3,0,1,2);assert(PtpRawPush(&a,p,out,&n,&btn)==0);
    packet(p,65535,3,1,3,0);assert(PtpRawPush(&a,p,out,&n,&btn)==1 && n==3);
    /* Timestamp rollover/new frame cannot mix a lost EOF with new IDs. */
    packet(p,0,3,0,1,2);assert(PtpRawPush(&a,p,out,&n,&btn)==0);
    packet(p,10,3,0,4,5);assert(PtpRawPush(&a,p,out,&n,&btn)==0);
    packet(p,10,3,1,6,0);assert(PtpRawPush(&a,p,out,&n,&btn)==1 && n==3);
    assert(out[0].FingerId==4 && a.discarded==1);
    /* Missing beginning is incomplete, never a fabricated one-finger frame. */
    packet(p,20,3,1,3,0);assert(PtpRawPush(&a,p,out,&n,&btn)==-1);
    packet(p,21,0,1,0,0);assert(PtpRawPush(&a,p,out,&n,&btn)==1 && n==0);
    puts("PASS: contact lifetime, 3-to-3 ID replacement, 5-to-5 transitions, queue ordering/backpressure, raw frame boundaries");
    return 0;
}
