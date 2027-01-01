#pragma once
#include "HesQr.h"
#include "HesRank.h"
extern "C" void hes_panel_cpu(unsigned *);
extern "C" unsigned hes_panel_gpu();
extern "C" void hes_wait_stats(unsigned *);
extern "C" unsigned hes_preempt_slow;
static unsigned hesUsbReports;
extern "C" void hes_panel_usb_done(){
    __atomic_fetch_add(&hesUsbReports,1u,__ATOMIC_RELAXED);
}
struct HesPanel {
    struct Sample {
        unsigned ms,flips,ws,touch,fail,us,timeouts,io,slow;
        unsigned temp,load[2];
    } prev,history[60];
    unsigned lastWs[7],lastTouch[2],lastRepeat,lastPages;
    unsigned cursor,count,sequence,cpu[11],gpu,usbBefore;
    uint64_t previousTime;
    struct Snapshot {
        char lines[8][40];
        HesQr qr[2];
        unsigned end;
    } images[2];
    unsigned shown,reader;
    static unsigned cap(unsigned v,unsigned limit=9999){return v>limit?limit:v;}
    static unsigned rate(unsigned v,unsigned ms){return ms?unsigned(uint64_t(v)*1000/ms):0;}
    static unsigned load(const volatile unsigned *v){return __atomic_load_n(v,__ATOMIC_RELAXED);}
    static unsigned gpuMHz(unsigned g){
        switch(g&255){case 3:return 222;case 7:return 422;case 11:return 646;default:return 0;}
    }
    void pack(HesQr &qr,unsigned n){
        if(n>count)n=count;
        Sample t={};
        unsigned minimum=999,valid[2]={};
        for(unsigned i=0;i<n;i++){
            const auto &s=history[(cursor+59-i)%60];
            t.ms+=s.ms;t.flips+=s.flips;t.ws+=s.ws;t.touch+=s.touch;
            t.fail+=s.fail;t.us+=s.us;t.timeouts+=s.timeouts;t.io+=s.io;t.slow+=s.slow;
            if(s.temp!=9999 && s.temp>t.temp)t.temp=s.temp;
            unsigned hz=rate(s.flips,s.ms);if(hz<minimum)minimum=hz;
            for(unsigned j=0;j<2;j++)if(s.load[j]<=100){t.load[j]+=s.load[j];valid[j]++;}
        }
        char text[108];
        // Decimal ASCII, fixed field order. Averages use valid samples only.
        int k=snprintf(text,sizeof text,"HES1 %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u",
            sequence%1000000,n,cap(t.ms,999999),cap(rate(t.flips,t.ms),999),minimum,
            cap(rate(t.ws,t.ms)),cap(rate(t.touch,t.ms)),cap(t.fail,999),
            cap(t.us/1000,99999),cap(t.timeouts),cap(rate(t.io,t.ms),99999),cap(t.slow),
            valid[0]?t.load[0]/valid[0]:999,valid[1]?t.load[1]/valid[1]:999,
            cap(cpu[3]/1000),cap(cpu[4]/1000),cap(t.temp),cap(gpu&255,99),cap((gpu>>8)&255,99),
            cap(gpu>>16,99),cap(cpu[2],9),cap(cpu[1]));
        if(k<0 || k>106 || !qr.encode(text))qr.encode("HES1 OVERFLOW");
    }
    void tick(uint64_t now){
        unsigned waits[2];hes_wait_stats(waits);hes_panel_cpu(cpu);gpu=hes_panel_gpu();
        Sample a={0,load(&latchedFrames),load(&hes_ws_submit_ok),load(hes_diag_touch+2),
             load(&hes_ws_submit_fail)+load(hes_diag_touch+4),waits[0],waits[1],cpu[7],
             load(&hes_preempt_slow),cpu[0] && cpu[8]<1500?cap(cpu[6]):9999,{cpu[9],cpu[10]}};
        uint64_t ns=0;absolutetime_to_nanoseconds(now-previousTime,&ns);
        bool valid=previousTime && ns>=1000000 && ns<600000000000ULL;
        previousTime=now;
        Sample s={valid?unsigned(ns/1000000):0,a.flips-prev.flips,a.ws-prev.ws,a.touch-prev.touch,
            a.fail-prev.fail,a.us-prev.us,a.timeouts-prev.timeouts,a.io-prev.io,a.slow-prev.slow,
            a.temp,{a.load[0],a.load[1]}};
        unsigned delivered=load(&hesUsbReports),usb=delivered-usbBefore;
        usbBefore=delivered;
        prev=a;
        if(!valid){count=0;return;}
        history[cursor]=s;cursor=(cursor+1)%60;if(count<60)++count;
        ++sequence;
        unsigned old=__atomic_load_n(&shown,__ATOMIC_SEQ_CST),next=1-old;
        if(__atomic_load_n(&reader,__ATOMIC_SEQ_CST)==next+1)return;
        auto &img=images[next];auto &l=img.lines;
        if(!images[old].end || sequence%5==0){
            pack(img.qr[0],5);pack(img.qr[1],60);img.end=sequence;
        }else{
            memcpy(img.qr,images[old].qr,sizeof img.qr);img.end=images[old].end;
        }
        snprintf(l[0],40,"HES %06u  QR %06u  5S/60S",sequence%1000000,img.end%1000000);
        for(unsigned j=0;j<2;j++){
            char busy[8]=" --";
            if(s.load[j]<=100)snprintf(busy,sizeof busy,"%3u",s.load[j]);
            snprintf(l[1+j],40,"CPU %s   %4u MHZ   %s %%",j?"6-7":"0-5",cap(cpu[3+j]/1000),busy);
        }
        if(!gpu)snprintf(l[3],40,"GPU NO VOTE ACK");
        else if(gpu>>16)snprintf(l[3],40,"GPU VOTE ERROR %u",gpu>>16);
        else snprintf(l[3],40,"GPU REQ %3u MHZ  BW %2u  RC %2u",gpuMHz(gpu),(gpu>>8)&255,gpu>>16);
        snprintf(l[4],40,"FLIP %3u/S WS %4u/S HID %3u/S",cap(rate(s.flips,s.ms),999),cap(rate(s.ws,s.ms)),cap(rate(s.touch,s.ms),999));
        snprintf(l[5],40,"WAIT %4u MS  TMO %3u  ERR %3u",cap(s.us/1000),cap(s.timeouts,999),cap(s.fail,999));
        snprintf(l[6],40,"UFS %5u/S  PRE %3u  MODE %u",cap(rate(s.io,s.ms),99999),cap(s.slow,999),cpu[2]);
        unsigned reports=cap(rate(usb,s.ms));
        if(s.temp==9999)snprintf(l[7],40,"TEMP -- STALE   USB %4u/S",reports);
        else snprintf(l[7],40,"TEMP %u.%uC AGE %4u USB %4u/S",s.temp/10,s.temp%10,cap(cpu[8]),reports);
        unsigned delta[7],prime[4]={};hes_prime_stats(prime);
        for(unsigned i=0;i<7;i++){
            unsigned n=load(hes_ws_activity+i);delta[i]=n-lastWs[i];lastWs[i]=n;
        }
        unsigned raw=load(&hes_diag_contacts),up=load(hes_diag_touch+3);
        if((sequence/5)&1){
            ranking.copy(l+1);
            snprintf(l[4],40,"WS IN %u LOCK %u OUT %u",cap(delta[0]),cap(delta[1]),cap(delta[2]));
            snprintf(l[5],40,"FENCE %u/%u GOP %u/%u",cap(delta[3]),cap(delta[4]),cap(delta[5]),cap(delta[6]));
            snprintf(l[6],40,"RAW %u HID %u UP %u IO %u",cap(raw-lastTouch[0],999),cap(s.touch,999),cap(up-lastTouch[1],999),cap(s.io));
            unsigned state=hes_usb_state();
            snprintf(l[0],40,"USB %08X MB %u REP %u",state,cap(rate(prime[3]-lastPages,s.ms)/256),cap(prime[2]-lastRepeat));
            snprintf(l[7],40,"P SEL %u CAP %u GOT %u",prime[0]/1000,prime[1]/1000,cpu[4]/1000);
        }
        lastRepeat=prime[2];lastPages=prime[3];
        lastTouch[0]=raw;lastTouch[1]=up;
        __atomic_store_n(&shown,next,__ATOMIC_SEQ_CST);
    }
    static void text(uint32_t *p,const char *str,unsigned color){
        static constexpr char keys[]="0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ-/% .";
        static constexpr unsigned short bits[]={075557,026227,071747,071717,055711,074717,074757,071111,075757,075717,
            025755,065656,074447,065556,074647,074644,074557,055755,072227,011157,055655,044447,057755,057775,
            075557,075744,075577,075765,074717,072222,055557,055552,055775,055255,055222,071247,000700,011244,051245,0,000002};
        static_assert(sizeof(bits)/sizeof(bits[0])==sizeof(keys)-1);
        for(unsigned k=0;k<32 && str[k];k++,p+=24){
            unsigned i=0;while(keys[i] && keys[i]!=str[k])i++;
            if(!keys[i])continue;
            for(unsigned y=0;y<5;y++)for(unsigned x=0;x<3;x++)
                if(bits[i]&(1u<<(14-y*3-x)))
                    for(unsigned a=0;a<6;a++)for(unsigned b=0;b<6;b++)p[(y*6+a)*W+x*6+b]=color;
        }
    }
    // One presenter plus this single timer writer. Timer can directly
    // read its own snapshot; a slow presenter pins only its selected slot.
    void draw(uint32_t *pixels,bool timer){
        unsigned idx=__atomic_load_n(&shown,__ATOMIC_SEQ_CST);
        if(!timer){
            __atomic_store_n(&reader,idx+1,__ATOMIC_SEQ_CST);
            if(idx!=__atomic_load_n(&shown,__ATOMIC_SEQ_CST)){
                __atomic_store_n(&reader,0u,__ATOMIC_SEQ_CST);return;
            }
        }
        const auto &img=images[idx];
        if(img.end){
            auto base=pixels+(H-430)*W;
            for(unsigned y=0;y<331;y++){
                auto p=base+y*W;
                for(unsigned x=0;x<W;x++)p[x]=0xff101828;
            }
            for(unsigned j=0;j<8;j++)text(base+(10+40*j)*W+18,img.lines[j],j==0?0xff54e7cd:j==7?0xffffcf75:0xfff4f7ff);
            for(unsigned i=0;i<2;i++)for(unsigned y=0;y<315;y++){
                auto p=base+(y+8)*W+788+326*i;
                unsigned b=y/7-4;
                for(unsigned x=0;x<315;x++){
                    unsigned a=x/7-4;
                    p[x]=a<37 && b<37 && (img.qr[i].cell[b][a]&1)?0xff000000:0xffffffff;
                }
            }
        }
        if(!timer)__atomic_store_n(&reader,0u,__ATOMIC_SEQ_CST);
    }
};
static HesPanel hesPanel;
