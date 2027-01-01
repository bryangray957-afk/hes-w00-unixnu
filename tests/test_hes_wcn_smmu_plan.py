# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Actual read-only WCN census/choice code, not SMMU hardware acceptance."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

HARNESS = r'''
#include "HesWcn7850SmmuPlan.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static const uint32_t valid = 0x80000000U;
static const uint64_t table = 0x123450000ULL;
static struct hes_wcn_smmu_census c, saved;
static struct hes_wcn_smmu_exclusions x;
static struct hes_wcn_smmu_plan p;
static void fixture(void) {
    memset(&c, 0, sizeof(c)); memset(&x, 0, sizeof(x));
    c.id0 = 0x48000008; c.id1 = 0x30010008; c.id2 = 0x1022;
}
static enum hes_wcn_smmu_choice choose(void) {
    saved = c;
    const struct hes_wcn_smmu_exclusions before=x;
    enum hes_wcn_smmu_choice rc = hes_wcn_smmu_choose(&c, &x, table, &p);
    assert(!memcmp(&c, &saved, sizeof(c)));
    assert(!memcmp(&x, &before, sizeof(x))); return rc;
}
static void refuse(enum hes_wcn_smmu_choice expected) {
    struct hes_wcn_smmu_plan before; memset(&p, 0xa5, sizeof(p)); before=p;
    assert(choose()==expected); assert(!memcmp(&p, &before, sizeof(p)));
}
static void mark(uint64_t *bits, unsigned n) { bits[n/64] |= 1ULL<<(n%64); }
static bool marked(const uint64_t *bits, unsigned n) { return (bits[n/64]>>(n%64))&1; }
static void live(unsigned b,unsigned format) {
    c.sctlr[b]=1; c.cbar[b]=format?1U<<16:0;
    c.cba2r[b]=format==1?1:0; c.tcr[b]=format==2?valid:0;
}
static void result_valid(void) {
    assert(choose()==HES_WCN_SMMU_CHOSEN);
    const struct hes_wcn_reservation *r=&p.reservation;
    struct hes_wcn_stage1 stage; assert(hes_wcn_stage_plan(r,&stage));
    const unsigned streams=c.id0&255, banks=c.id1&255, first=(c.id1>>16)&255;
    assert(stage.bank>=first && stage.bank<banks-2 && !(c.sctlr[stage.bank]&1));
    assert(stage.asid>2 && stage.asid<256 && stage.asid!=0xa3 && stage.ttbr0==table);
    assert(!marked(x.reserved,stage.bank) && !marked(x.shared,stage.bank));
    assert(!marked(x.used_asids,stage.asid));
    for(unsigned b=0;b<banks;++b) if(c.sctlr[b]&1) {
        if(!((c.cbar[b]>>16)&3)) continue;
        if((c.cba2r[b]&1) || (c.tcr[b]&valid)) {
            assert(stage.asid!=((c.ttbr0_hi[b]>>16)&255));
            assert(stage.asid!=((c.ttbr1_hi[b]>>16)&255));
        } else assert(stage.asid!=(c.contextidr[b]&255));
    }
    assert(p.stream[0]<streams && p.stream[1]<streams && p.stream[0]!=p.stream[1]);
    for(unsigned n=0;n<2;++n) {
        assert(!marked(x.streams,p.stream[n]));
        if(p.reuse[n]) assert(c.smr[p.stream[n]]==(valid| (n?0x1401U:0x1400U)));
        else assert(!(c.smr[p.stream[n]]&valid));
    }
    for(unsigned i=0;i<streams;++i) if(c.smr[i]&valid) {
        if(i==p.stream[0] || i==p.stream[1]) continue;
        if(((c.s2cr[i]>>16)&3)==0) assert((c.s2cr[i]&255)!=stage.bank);
    }
}
static void basic(void) {
    fixture(); result_valid();
    assert(p.stream[0]==0 && p.stream[1]==1 && p.reservation.context.bank==1);
    assert(p.reservation.context.asid==3);
    // Invalid SMRs may already belong to an incomplete software owner.
    mark(x.streams,0); mark(x.streams,1); result_valid();
    assert(p.stream[0]==2 && p.stream[1]==3);
    memset(x.streams,255,sizeof(x.streams)); refuse(HES_WCN_SMMU_NO_STREAM);
    fixture(); c.smr[4]=valid|0x1400; c.s2cr[4]=2U<<16;
    mark(x.streams,4); refuse(HES_WCN_SMMU_AMBIGUOUS);
    fixture(); c.smr[7]=valid|0x1401; c.s2cr[7]=2U<<16;
    mark(x.streams,7); refuse(HES_WCN_SMMU_AMBIGUOUS);
    fixture(); c.id0=0x48000080; c.id1=0x60000080;
    memset(x.streams,255,sizeof(x.streams));
    x.streams[1]&=~((1ULL<<62)|(1ULL<<63)); result_valid();
    assert(p.stream[0]==126 && p.stream[1]==127);
    mark(x.streams,126); refuse(HES_WCN_SMMU_NO_STREAM);
    fixture();
    mark(x.reserved,1); mark(x.shared,2); live(3,1);
    c.ttbr0_hi[3]=3U<<16; c.ttbr1_hi[3]=4U<<16; c.contextidr[3]=5;
    mark(x.used_asids,5); mark(x.used_asids,6); result_valid();
    assert(p.reservation.context.bank==4 && p.reservation.context.asid==7);
    // A disabled context referenced by unrelated SID is still unavailable.
    c.smr[0]=valid|0xa3; c.s2cr[0]=4; result_valid();
    assert(p.reservation.context.bank==5 && p.stream[0]==1 && p.stream[1]==2);
    mark(x.reserved,5); refuse(HES_WCN_SMMU_NO_BANK);
    fixture(); c.smr[4]=valid|0x1400; c.s2cr[4]=1U<<16;
    c.smr[6]=valid|0x1401; c.s2cr[6]=2; result_valid();
    assert(p.stream[0]==4 && p.stream[1]==6 && p.reuse[0] && p.reuse[1]);
    c.sctlr[2]=1; refuse(HES_WCN_SMMU_AMBIGUOUS);
    fixture(); c.smr[7]=valid|0x1401; c.s2cr[7]=2U<<16; result_valid();
    assert(p.stream[0]==0 && p.stream[1]==7 && !p.reuse[0] && p.reuse[1]);
    fixture(); c.smr[0]=valid|0x1400; c.smr[1]=valid|0x1400;
    refuse(HES_WCN_SMMU_AMBIGUOUS);
    fixture(); c.smr[0]=valid|0x1400|(1U<<16); refuse(HES_WCN_SMMU_AMBIGUOUS);
    fixture(); c.smr[0]=0xffffffffU; refuse(HES_WCN_SMMU_AMBIGUOUS);
    fixture(); c.smr[0]=valid|0xa3; c.s2cr[0]=3U<<16; refuse(HES_WCN_SMMU_AMBIGUOUS);
    c.s2cr[0]=8; refuse(HES_WCN_SMMU_AMBIGUOUS);
    c.s2cr[0]=0xffffffffU; refuse(HES_WCN_SMMU_AMBIGUOUS);
    fixture(); c.sctlr[0]=UINT32_MAX; refuse(HES_WCN_SMMU_AMBIGUOUS);
    fixture(); live(2,1); c.ttbr0_hi[2]=UINT32_MAX; refuse(HES_WCN_SMMU_AMBIGUOUS);
    fixture(); live(2,2); c.ttbr1_hi[2]=UINT32_MAX; refuse(HES_WCN_SMMU_AMBIGUOUS);
    fixture(); live(2,3); c.contextidr[2]=UINT32_MAX; refuse(HES_WCN_SMMU_AMBIGUOUS);
    fixture(); live(2,1); c.cbar[2]=UINT32_MAX; refuse(HES_WCN_SMMU_AMBIGUOUS);
    fixture(); live(2,1); c.cba2r[2]=UINT32_MAX; refuse(HES_WCN_SMMU_AMBIGUOUS);
    fixture(); live(2,2); c.tcr[2]=UINT32_MAX; refuse(HES_WCN_SMMU_AMBIGUOUS);
    fixture(); live(1,3); c.contextidr[1]=3; result_valid(); assert(p.reservation.context.asid==4);
    live(2,2); c.ttbr0_hi[2]=4U<<16; c.ttbr1_hi[2]=5U<<16; result_valid();
    assert(p.reservation.context.asid==6);
    fixture(); for(unsigned i=0;i<8;++i) { c.smr[i]=valid|i; c.s2cr[i]=1U<<16; }
    refuse(HES_WCN_SMMU_NO_STREAM); c.smr[0]=0; refuse(HES_WCN_SMMU_NO_STREAM);
    c.smr[1]=0; result_valid();
    fixture(); memset(x.used_asids,255,sizeof(x.used_asids)); refuse(HES_WCN_SMMU_NO_ASID);
    x.used_asids[3]&=~(1ULL<<63); result_valid(); assert(p.reservation.context.asid==255);
    fixture(); memset(x.used_asids,255,sizeof(x.used_asids));
    x.used_asids[0xa3/64]&=~(1ULL<<(0xa3%64)); refuse(HES_WCN_SMMU_NO_ASID);
    x.used_asids[0xa4/64]&=~(1ULL<<(0xa4%64)); result_valid();
    assert(p.reservation.context.asid==0xa4);
    for(unsigned bit=0;bit<15;++bit) {
        fixture(); c.smr[7]=valid|0x1400|(1U<<(16+bit));
        refuse(HES_WCN_SMMU_AMBIGUOUS);
    }
    fixture(); memset(x.reserved,255,sizeof(x.reserved)); refuse(HES_WCN_SMMU_NO_BANK);
    fixture(); memset(x.shared,255,sizeof(x.shared)); refuse(HES_WCN_SMMU_NO_BANK);
    fixture(); c.id0=0x48000080; c.id1=0x60000080;
    memset(x.reserved,255,sizeof(x.reserved));
    x.reserved[1]&=~(1ULL<<61); result_valid(); assert(p.reservation.context.bank==125);
    x.reserved[1]|=1ULL<<61; x.reserved[1]&=~(1ULL<<62); refuse(HES_WCN_SMMU_NO_BANK);
}
static void invalid(void) {
    fixture(); memset(&p,0x5a,sizeof(p)); struct hes_wcn_smmu_plan before=p;
    assert(hes_wcn_smmu_choose(NULL,&x,table,&p)==HES_WCN_SMMU_INPUT);
    assert(hes_wcn_smmu_choose(&c,NULL,table,&p)==HES_WCN_SMMU_INPUT);
    assert(hes_wcn_smmu_choose(&c,&x,table,NULL)==HES_WCN_SMMU_INPUT);
    const uint64_t bad[]={0,1,table+1,1ULL<<40,UINT64_MAX};
    for(unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);++i)
        assert(hes_wcn_smmu_choose(&c,&x,bad[i],&p)==HES_WCN_SMMU_INPUT);
    assert(!memcmp(&p,&before,sizeof(p)));
    for(unsigned i=0;i<19;++i) {
        fixture();
        switch(i) {
        case 0:c.cr0=1;break; case 1:c.cr0=8;break;
        case 2:c.id0=0x40000008;break; case 3:c.id0=0x08000008;break;
        case 4:c.id0=0x48000001;break; case 5:c.id0=0x48000081;break;
        case 6:c.id1|=valid;break; case 7:c.id1=0x30010002;break;
        case 8:c.id1=0x30060008;break; case 9:c.id1=0x30010011;break;
        case 10:c.id1=0x70000080;break; case 11:c.id1=0x60000081;break;
        case 12:c.id2=0x22;break; case 13:c.id2=0x1012;break;
        case 14:c.id2=0x1026;break; case 15:c.id2=0x1062;break;
        case 16:c.id2=0x1622;break; case 17:c.id0=0;break;
        case 18:c.id1=0x30090008;break;
        }
        refuse(HES_WCN_SMMU_GEOMETRY);
    }
}
static uint32_t registers[HES_WCN_SMMU_SIZE/4];
static unsigned calls,fail_at,ones_at;
static bool read_reg(void *ctx,uint64_t pa,uint32_t *value) {
    assert(ctx==registers && value && !(pa&3) && pa>=HES_WCN_SMMU_BASE);
    const uint64_t off=pa-HES_WCN_SMMU_BASE;
    assert(off<HES_WCN_SMMU_SIZE && off!=0x618 && off!=0x610 && off!=0x7f0);
    ++calls; if(calls==fail_at) return false;
    *value=calls==ones_at?UINT32_MAX:registers[off/4]; return true;
}
static bool write_reg(void *ctx,uint64_t pa,uint32_t value) {
    (void)ctx; (void)pa; (void)value; assert(!"read-only census wrote MMIO"); return false;
}
static void census(void) {
    fixture(); memset(registers,0,sizeof(registers));
    registers[0x20/4]=c.id0; registers[0x24/4]=c.id1; registers[0x28/4]=c.id2;
    registers[0x800/4]=valid|0xa3; registers[0xc00/4]=1;
    const unsigned cb=(16+1)*4096; registers[cb/4]=1;
    registers[(0x1000+4)/4]=1U<<16; registers[(0x1800+4)/4]=1;
    registers[(cb+0x24)/4]=3U<<16; registers[(cb+0x2c)/4]=4U<<16;
    registers[(cb+0x34)/4]=5;
    const struct hes_wcn_pcie_io io={registers,read_reg,write_reg};
    assert(!hes_wcn_smmu_census_read(&io,NULL));
    assert(!hes_wcn_smmu_census_read(NULL,&c) && !c.id0);
    struct hes_wcn_pcie_io no_read=io; no_read.read=NULL;
    assert(!hes_wcn_smmu_census_read(&no_read,&c) && !c.id0);
    calls=0; assert(hes_wcn_smmu_census_read(&io,&c)); unsigned total=calls;
    assert(total==25 && c.id0==0x48000008); result_valid();
    assert(p.reservation.context.bank==2 && p.reservation.context.asid==5);
    for(unsigned i=1;i<=total;++i) {
        fail_at=i; calls=0; c.id0=0x48000008;
        assert(!hes_wcn_smmu_census_read(&io,&c) && calls==i && !c.id0);
        refuse(HES_WCN_SMMU_GEOMETRY);
        fail_at=0; ones_at=i; calls=0; c.id0=0x48000008;
        assert(!hes_wcn_smmu_census_read(&io,&c) && calls==i && !c.id0);
        ones_at=0;
    }
    calls=0; assert(hes_wcn_smmu_census_read(&io,&c));
    registers[0x24/4]=UINT32_MAX; calls=0;
    assert(!hes_wcn_smmu_census_read(&io,&c) && calls==3 && !c.id0);
    // Verify short-descriptor and AArch32 LPAE select different ASID sources.
    registers[0x24/4]=0x30010008; registers[(0x1800+4)/4]=0; calls=0;
    assert(hes_wcn_smmu_census_read(&io,&c) && calls==25); result_valid();
    assert(p.reservation.context.asid==3);
    registers[(cb+0x30)/4]=valid; calls=0;
    assert(hes_wcn_smmu_census_read(&io,&c) && calls==26); result_valid();
    assert(p.reservation.context.asid==5);
    registers[(0x1000+4)/4]=0; calls=0;
    assert(hes_wcn_smmu_census_read(&io,&c) && calls==22); result_valid();
    assert(p.reservation.context.asid==3);
    puts("WCN SMMU: read-only census, 50 injected read failures and all context formats passed.");
}
static uint32_t seed=0x78501400;
static uint32_t random32(void) { seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed; }
static void randomized(void) {
    for(unsigned trial=0;trial<10000;++trial) {
        fixture();
        for(unsigned b=0;b<8;++b) {
            unsigned which=random32()%5;
            if(which==0) mark(x.reserved,b);
            if(which==1) mark(x.shared,b);
            if(which==2) {
                live(b,random32()%4); c.ttbr0_hi[b]=(random32()%256)<<16;
                c.ttbr1_hi[b]=(random32()%256)<<16; c.contextidr[b]=random32()%256;
            }
        }
        for(unsigned a=0;a<256;++a) if(random32()%4==0) mark(x.used_asids,a);
        for(unsigned i=0;i<8;++i) if(random32()%3==0) {
            c.smr[i]=valid|(random32()%0x1000);
            c.s2cr[i]=(random32()%3)<<16;
            if(!c.s2cr[i]) c.s2cr[i]=random32()%8;
        }
        for(unsigned i=0;i<8;++i) if(random32()%4==0) mark(x.streams,i);
        unsigned free_streams=0;
        for(unsigned i=0;i<8;++i)
            if(!(c.smr[i]&valid) && !marked(x.streams,i)) ++free_streams;
        bool bank=false;
        for(unsigned b=1;b<6;++b) {
            bool taken=(c.sctlr[b]&1) || marked(x.reserved,b) || marked(x.shared,b);
            for(unsigned i=0;i<8;++i) if((c.smr[i]&valid) && !((c.s2cr[i]>>16)&3) && (c.s2cr[i]&255)==b) taken=true;
            if(!taken) bank=true;
        }
        if(free_streams<2) refuse(HES_WCN_SMMU_NO_STREAM);
        else if(!bank) refuse(HES_WCN_SMMU_NO_BANK);
        else result_valid();
    }
    puts("WCN SMMU: stream leases and 10000 independent randomized resource censuses passed (no hardware writes).");
}
int main(void) { basic();invalid();census();randomized();return 0; }
'''


@unittest.skipUnless(os.name == 'posix', 'requires POSIX compiler and sanitizers')
class WcnSmmuPlanTests(unittest.TestCase):
    def test_production_census_and_choices(self):
        root = Path(__file__).resolve().parents[1]
        source = root / 'package/HesWireless'
        with tempfile.TemporaryDirectory(prefix='hes-wcn-smmu-') as temp:
            out = Path(temp)
            harness = out / 'test.c'
            harness.write_text(HARNESS)
            exe = out / 'test'
            units = ('SmmuPlan', 'StageProto', 'Proto', 'Fw', 'BtFw', 'Qmi', 'BtUart')
            command = [*shlex.split(os.environ.get('CC', 'gcc')), '-std=c11',
                       '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                       '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                       '-I', str(source), str(harness),
                       *[str(source / ('HesWcn7850' + unit + '.c')) for unit in units],
                       '-o', str(exe)]
            result = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            result = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            print(result.stdout.strip())


if __name__ == '__main__':
    unittest.main()
