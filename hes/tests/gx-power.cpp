// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <cassert>
#include <cstdio>
#include <cstdint>
#include <initializer_list>
extern "C" {
#include "IcelandHfi.h"
#include "../gpu/HesGxPower.h"
#include "../gpu/HesClockGating.h"
static uint16_t u16(const uint8_t *p) {return uint16_t(p[0] | (uint16_t(p[1]) << 8));}
#include "../gpu/HesArcVotes.inc"
}
#ifdef HES_BALDUR_ORACLE
#include "BaldurA840Ifpc.h"
#endif

static void tables() {
    // Odd addresses and a clipped secondary rail with trailing zero slots.
    uint16_t pri[]={0,50,56,76,128,256,432,0},sec[]={0,50,52,64,80,128,256,0,0};
    uint8_t a[1+sizeof pri]{},b[1+sizeof sec]{};
    __builtin_memcpy(a+1,pri,sizeof pri);
    __builtin_memcpy(b+1,sec,sizeof sec);
    icd_resource p{0,a+1,sizeof pri},s{0,b+1,sizeof sec};
    assert(hes_arc_count(&p)==7 && hes_arc_count(&s)==7);
    int failed=-1;
    uint32_t out=0;
    for (unsigned i=0;i<=512;++i) {
        ihf_level level{0,uint16_t(i),0};
        int rc=arc_votes(&p,&s,&level,1,&out,&failed);
        assert(i>432 ? rc==-2 && failed==int(i) : rc==0);
        if (!i) assert(!out);
        if (i==51) assert(out==((56u<<16)|(3u<<8)|2u));
        if (i==432) assert(out==((432u<<16)|(6u<<8)|6u));
#ifdef HES_BALDUR_ORACLE
        uint32_t want=0;
        const auto have=baldur_a840_arc_vote(i,pri,baldur_a840_arc_count(pri,8),
                                              sec,baldur_a840_arc_count(sec,9),&want);
        assert(have==(rc==0) && (!have || out==want));
#endif
    }
    ihf_level level{0,50,0};
    for(unsigned n : {0u,1u,2u,3u,7u}) {
        s.aux_bytes=n;
        assert(arc_votes(&p,&s,&level,1,&out,&failed)==-1);
    }
    s.aux_bytes=sizeof sec;
    s.aux=nullptr;
    assert(arc_votes(&p,&s,&level,1,&out,&failed)==-1);
    uint8_t overflow[514]{};
    overflow[513]=1;s={0,overflow,sizeof overflow};
    assert(arc_votes(&p,&s,&level,1,&out,&failed)==-1);
}

static void gating(){
    using namespace HesClockGating;
    struct Model {
        unsigned checks=0,reads=0,writes=0,delays=0,ack=1,fault=0;
        bool ready(){return ++checks!=fault;}
        bool readAo(unsigned reg,unsigned &v){
            assert(!writes && reads<3 && reg==0x23b09+reads);
            ++reads;v=fault==3?~0u:0u;return true;
        }
        bool writeAo(unsigned reg,unsigned v){
            constexpr unsigned golden[]={0x02220000,0x00110111,0x55555};
            assert(reads==3 && writes<3 && reg==0x23b09+writes && v==golden[writes]);
            return ++writes!=fault-10;
        }
        bool read(unsigned reg,unsigned &v){
            if(reg==0x9a){
                assert(!writes || writes==7);
                v=writes?(fault==4):unsigned(fault==5?~0u:1u);return true;
            }
            assert(reg==0x9f && writes==6 && delays>0 && delays<=3);
            v=fault==6?~0u:unsigned(delays==ack);
            return fault!=7;
        }
        bool write(unsigned reg,unsigned v){
            assert((writes>=3 && writes<=5 && reg==0x9a+writes-3 && v==1) ||
                   (writes==6 && reg==0x9a && !v && checks==2 && delays==ack));
            return ++writes!=fault-10;
        }
        void delayUs(){++delays;}
    };
    for(unsigned ack=1;ack<=4;ack++){
        Model m;m.ack=ack;
        assert(enable(m)==(ack<=3?Enabled:Timeout));
        assert(m.writes==(ack<=3?7u:6u));
    }
    for(unsigned fail=1;fail<=7;fail++){
        Model m;m.fault=fail;
        const auto rc=enable(m);
        if(fail==1 || fail==3 || fail==5)assert(!m.writes && rc!=Enabled);
        else if(fail==4)assert(m.writes==7 && rc==Unconfirmed);
        else assert(m.writes==6 && rc!=Enabled);
        Model io;io.fault=10+fail;
        assert(enable(io)==IoError && io.writes==fail);
    }
#ifdef HES_BALDUR_ORACLE
    static_assert(global==BALDUR_A840_RBBM_CLOCK_CNTL_GLOBAL &&
        load==BALDUR_A840_RBBM_CGC_GLOBAL_LOAD_CMD && trigger==BALDUR_A840_RBBM_CGC_P2S_TRIG_CMD &&
        status==BALDUR_A840_RBBM_CGC_P2S_STATUS && BALDUR_A840_RBBM_CGC_P2S_TXDONE==1 &&
        ao[1].value==BALDUR_A840_GMU_CGC_DELAY_VAL && ao[2].value==BALDUR_A840_GMU_CGC_HYST_VAL);
#endif
}
int main() {
    gating();
    using namespace HesGx;
    tables();
    unsigned runs=0;
    auto run=[&](uint32_t before,uint32_t cfg,bool ack,unsigned power,Result wanted,int fault=0) {
        unsigned writes=0,reads=0;
        uint32_t reg=before,hw=before;
        auto wr=[&](void*,unsigned win,unsigned off,uint32_t value) {
            assert(win==IG_WIN_GXCC && off==0x24 && !reads && !writes);
            assert((value & fields)==0x22f800 && !((before^value) & ~fields));
            ++writes;
            if (fault==1) return -1;
            if (fault!=3) hw=value;
            return 0;
        };
        auto rd=[&](void*,unsigned win,unsigned off,uint32_t *value) {
            assert(win==IG_WIN_GXCC && off==0x24+4*reads && writes==1);
            ++reads;
            if (fault==2) return -1;
            *value=off==0x24 ? hw : fault==4 ? 0 : cfg;
            return 0;
        };
        assert(configure(ack,power,reg,cfg,rd,wr)==wanted);
        assert(writes==(wanted!=Skipped && wanted!=Ready));
        assert(reads==(wanted==ReadError?1u:writes && wanted!=WriteError?2u:0u));
#ifdef HES_BALDUR_ORACLE
        if (!fault && ack && !power && !(before&1))
            assert(reg==baldur_a840_gx_wait_config(before,cfg));
#endif
        ++runs;
    };
    constexpr unsigned on=1u<<31,complete=1u<<16;
    for(unsigned ctrl=0;ctrl<8;ctrl++)for(unsigned field=0;field<4096;field++) {
        const unsigned raw=on|0x12000400|(field<<12)|ctrl;
        run(raw,complete,true,0,ctrl&1?Skipped:Applied);
    }
    run(on|waits,complete,true,0,Ready);
    run(on,complete,false,0,Skipped);
    run(on,complete,true,1,Skipped);
    run(on,complete,true,2,Skipped);
    run(on,0,true,0,Skipped);
    run(0,complete,true,0,Skipped);
    run(on,~0u,true,0,Skipped);
    run(~0u,complete,true,0,Skipped);
    run(on,complete,true,0,WriteError,1);
    run(on,complete,true,0,ReadError,2);
    run(on,complete,true,0,Mismatch,3);
    run(on,complete,true,0,Mismatch,4);
    printf("HES A840 %u GX waits, 513 ARC levels and malformed tables OK\n",runs);
}
