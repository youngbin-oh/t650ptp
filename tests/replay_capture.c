#include "../driver/ptp_core.h"
#include <stdio.h>
#include <string.h>
#include <assert.h>
int main(int argc,char **argv)
{
    FILE *fp; unsigned bytes[20],n,packets=0,frames=0,maximum=0,zeros=0,i;
    PTP_RAW_ASSEMBLER a={0}; PTP_CONTACT_STATE s={0};
    PTP_FINGER f[16]; uint8_t p[16],r[2][50],button;
    if(argc!=2 || fopen_s(&fp,argv[1],"r")) return 2;
    for(;;) {
        unsigned k, reports, tips;
        for(i=0;i<20;i++) if(fscanf_s(fp,"%x",bytes+i)!=1) break;
        if(!i) break;
        assert(i==20); packets++;
        for(i=0;i<16;i++) p[i]=(uint8_t)bytes[i+4];
        if(PtpRawPush(&a,p,f,&n,&button)!=1) continue;
        frames++;if(!n) zeros++;
        reports=PtpUpdate(&s,f,n,button,(uint16_t)packets,r);
        for(k=0;k<reports;k++) {
            assert(r[k][48]<=5); tips=PtpTips(r[k]);
            assert(tips<=n);if(tips>maximum) maximum=tips;
        }
    }
    fclose(fp);
    printf("REPLAY packets=%u complete_frames=%u empty_frames=%u discarded=%u max_tips=%u\n",
           packets,frames,zeros,a.discarded,maximum);
    assert(packets==3836 && zeros==20 && maximum==3);
    return 0;
}
