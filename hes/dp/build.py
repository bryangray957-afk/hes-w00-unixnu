# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Build only the matched SM8850 DP components in a private output tree."""
from hashlib import sha256
from pathlib import Path
import os
import re
import subprocess

here=Path(__file__).resolve().parent
root=here.parents[1]
pkg=root/'iceland/package'
refs={
    'dp/IcelandDp.c':'da009b4f0ee6263ad5e2083554081a943be97a1623db24cf500601d731bf1d08',
    'dp/NativeLegacyDisplay.cpp':'6481782614742a5fa8e0557b7c032d8e7aaa3c55c0ae0024dd759b698d1d0253',
    'dp/iceland_dp_link.h':'9e3ea205105370ea7c6712e580f783292099e627402d21f2087954d78bf2c7c6',
    'dp/iceland_dp_modes.h':'9c61254d58844bfd08ad8f1444c5c9c18282d24d2d15303a0c08e71e688ab42a',
    'IcelandDpuDirect.cpp':'750ac2082af74fefd7b3f720e22135a8b2c52422a23abc6f2c490f1623d39a31',
}
def source(name):
    raw=(pkg/name).read_bytes()
    if sha256(raw).hexdigest()!=refs[name]:
        raise ValueError("Recheck DP port against updated "+name)
    lines=raw.decode().splitlines()
    return lambda a=1,b=None:'\n'.join(lines[a-1:b])+'\n'

def sub(s,a,b,n=1):
    if s.count(a)!=n:raise ValueError(('DP mismatch',a,s.count(a)))
    return s.replace(a,b)

def hardware(dt):
    node='/soc/qcom,dp_display@9ad2000'
    def get(k,t='x',p=node):
        s=subprocess.check_output(['fdtget','-t',t,str(dt),p,k],text=True).strip()
        return s if t=='s' else [int(x,16) for x in s.split()]
    def check(k,v,p=node):
        if get(k,'s' if isinstance(v,str) else 'x',p)!=v:
            raise ValueError(('HES .117 DP mismatch',dt,p,k))
    check('status','ok')
    check('compatible','qcom,dp-display')
    check('qcom,altmode-dev',[0x543,0])
    check('phandle',[0x543],'/soc/pmic-glink/altmode-glink')
    check('qcom,dp-aux-switch',[0x635])
    check('qcom,dp-pll',[0x727])
    check('phandle',[0x727],'/soc/qcom,dp_pll@88eb000')
    check('compatible','qcom,dp-pll-3nm-v1','/soc/qcom,dp_pll@88eb000')
    check('qcom,phy-version',[0x800])
    check('qcom,widebus-enable',[])
    check('qcom,max-pclk-frequency-khz',[675000])
    check('power-domains',[0x4a,5])
    check('clocks',[0x46,0x12,0x38,0,0x59,3,0x4a,0xb6,0x46,0x15,0x46,0x16,
                     0x727,0,0x46,0x18,0x46,0x1a,0x727,1,0x46,0x1c,0x46,0x19,0x46,0x1b])
    blocks=[(0x09ad2000,0x10c),(0x09ad2200,0xc8),(0x09ad3000,0xb78),(0x09ad4000,0xa0),
            (0x088ebc00,0x200),(0x088eb400,0x200),(0x088eb800,0x200),(0x088eb000,0x200),
            (0x088e8000,0x20),(0x09b41000,0x34),(0x09ad5000,0xa0),(0x09bab000,0x14)]
    check('reg',[v for a,n in blocks for v in (0,a,0,n)])
    link=source('dp/IcelandDp.c')
    values=lambda a,b:[int(x,16) for x in re.findall(r'0x[a-f0-9]+',link(a,b))]
    aux=values(916,916)[:10]
    if len(aux)!=10:raise ValueError('DP AUX table')
    for i,v in enumerate(aux):
        if get('qcom,aux-cfg%d-settings'%i,'bx')!=[32+4*i,v]:
            raise ValueError(('HES DP AUX coefficient',i))
    for name,row in [('voltage-swing',1971),('pre-emphasis',1975)]:
        for i,rate in enumerate(['hbr-rbr','hbr2-3']):
            check('qcom,'+rate+'-'+name,values(row+2*i,row+2*i+1))

def monitor_source():
    # Import the monitor parser alone. The HES route owns its own PLL,
    # CTA clock budget, transfer units and physical register sequence.
    if os.getenv('HES_PUBLIC_CI')=='1':
        return (here/'HesEdidParser.cpp').read_text()
    p=root/'UniXNU-baldur/package/BaldurUsbDp/BaldurDpModes.inc'
    raw=p.read_bytes()
    if sha256(raw).hexdigest()!='228ee8b137cec0113b91000b0b0c53f5c2e93b70fcab9004e058189ca16b2699':
        raise ValueError('Recheck Baldur DP modes')
    s='\n'.join(raw.decode().splitlines()[:214])+'\n'
    s=sub(s,'static unsigned parseDpTimings(', 'extern "C" unsigned hes_dp_timings(')
    return '#include "HesEdid.h"\n'+s

def link_source(with_audio=True):
    # The two boards share DPTX0, V8 PHY, PLL, AUX and swing data. Import
    # only those routines. Firmware, UCSI, WCD939x, IRQ and QMP ownership
    # remain with the single HES Type-C worker. No diagnostic or mock sink.
    source('dp/iceland_dp_link.h')
    modes=source('dp/iceland_dp_modes.h')()
    modes=sub(modes,'ICEDP_MODES_MAX         24u','ICEDP_MODES_MAX         128u')
    t=source('dp/IcelandDp.c')
    s='#include "HesTiming.h"\n'+t(261,282)+t(309,515)+(here/'HesLinkIO.inc').read_text()
    s=sub(s,t(277,277),modes+'#include "HesEdid.h"\n')
    s=sub(s,'uint8_t edid[512];', 'uint8_t edid[512],new_edid[512];\n    struct BaldurDpTiming timings[HES_EDID_TIMINGS];')
    s+=t(527,550)+t(583,610)
    s+=t(861,933)+(here/'HesCombo.inc').read_text()+'''
static bool s2_sbu(void) {
    if (!hes_current_connector()) return false;
    hes_aux=hes_dp_aux_switch(true,dp->rev)==0;
    return hes_aux;
}
static void s2_sbu_undo(void) {
    if (hes_aux && hes_dp_aux_switch(false,dp->rev)!=0) hes_fault=2;
    hes_aux=false;
}
'''
    s+=t(1180,1186)+'''
    if (!hes_current_connector() || !len || len>16 || !buf) return I_NONE;
'''+t(1187,1209)+t(1215,1242)+'''
        // HES .117 dp_catalog_aux_clear_hw_int_v420. Do not pulse
        // a shared PHY for a normal transfer, DEFER or downstream NACK.
        if(hes_current_connector()){
            dp->x_phy1=rd(q+QD_AUX_INT6);
            wr(q+QD_AUX_INTCLR,0x1f);hes_com_barrier();
            wr(q+QD_AUX_INTCLR,0x9f);hes_com_barrier();
            wr(q+QD_AUX_INTCLR,0);hes_com_barrier();
            dp->x_phy2=rd(q+QD_AUX_INT6);
        }
'''+t(1250,1298)+t(1384,1390)+t(1508,1512)+'''
    uint32_t st;
'''+t(1516,1541)+'''
    // Do not replay old shared registers if USB ownership changed while
    // issuing the DPTX reset. Apply the v420 AUX coefficients once here.
    if(!hes_current_connector())return false;
    for(unsigned i=0;i<6;i++)
        if(rd(q+hes_com_regs[i])!=dp->e_com[i])return false;
    if(qmp_aux_init(q) || !hes_current_connector())return false;
'''+(here/'HesSink.inc').read_text()+t(1658,1664)+t(1681,1716)
    s+=t(1817,1835)+(here/'HesEdid.inc').read_text()
    # Use the checked swing tables but not the generic Linux PHY table.
    s+=t(1914,1957)+t(1970,2234)+(here/'HesPll.inc').read_text()
    s+=t(2328,2520)+t(2545,2584)+(here/'HesModes.inc').read_text()+t(2668,3088)
    # No TPG. Supply real INTF0 pixels only after the DPU has latched
    # its mapped surface. SEND_VIDEO belongs to iceland_dp_stream().
    s+='''
    jw(p+P_TPG,0);
    jw(p+P_BIST,0);
    jw(p+P_TE,0);
    lflush();
'''+t(3117,3129)
    if with_audio:
        regs=t(3178,3180)+t(3201,3218)
        regs=regs.replace(', n0 = dp->nj','').replace('jw(', 'snd_write(').replace('& 0xfe0u','& ~31u')
        regs=''.join(line for line in regs.splitlines(True) if 'lgroup(' not in line)
        s+=t(3132,3154)+sub((here/'HesDpSound.inc').read_text(),'@SOUND_REGS@',regs)
    else:
        s+='static void hes_dpa_report(void){} static void snd_new_sink(void){} static void snd_remove(void){} static void snd_stream(bool ok){(void)ok;} static void snd_service(void){}\n'
    s+=t(3429,3514)+'    snd_remove();\n'+t(3516,3522)+'''
    if (dp->dpu_on || hes_dp_scanout_busy()) hes_fault=1;
}
'''+t(3530,3557)+'    snd_remove();\n'+t(3559,3637)+'''
static bool pan_gone(const char *where) {
    if (!hes_current_connector()) dp->gone=true;
    return dp->gone;
}
'''+t(3727,3897)+'''
    if (hes_fault || pan_gone("mode")) return;
'''+t(3898,3918)+t(3931,3938)+'''
    if (hes_fault) return;
'''+t(3939,3967)+t(3972,4022)
    s+=(here/'HesLink.inc').read_text()
    s+=t(4356,4359)+t(4363,4382)+'    return false;\n}\n'
    s+=(here/'HesRequest.inc').read_text()+t(4464,4495)+'        snd_remove();\n'+t(4497)
    s=re.sub(r'(?m)^\s*aux_(?:peek|census)\("[^\n]*\);[ \t]*$', '',s)
    s=s.replace('struct dp4 *d = dp;', 'struct dp4 *d = __atomic_load_n(&dp,__ATOMIC_ACQUIRE);')
    s=sub(s,'if (st != 0 || t >= 25000)', 'if (st || t>=2500 || ((t&31u)==0 && !hes_current_connector()))')
    s=sub(s,'st = aux_xfer(native, read, addr, buf, len);','''st = aux_xfer(native, read, addr, buf, len);
        if(!hes_current_connector())return I_NONE;''')
    s=sub(s,'if (st == 0 || !(st & (1u << 9 | 1u << 21', 'if (!hes_current_connector())return I_NONE;\n        if (st == 0 || !(st & (1u << 9 | 1u << 21')
    s=sub(s,'t < 12 && same < 2','t < 12 && same < 2 && hes_current_connector()')
    s=sub(s,'volatile uint32_t req;', 'uint64_t req;')
    s=sub(s,'dp->req = ~0u;', '__atomic_store_n(&dp->req,~0ull,__ATOMIC_RELEASE);')
    s=sub(s,'dp->lgen |= 1u;', '__atomic_fetch_or(&dp->lgen,1u,__ATOMIC_ACQ_REL);')
    s=sub(s,'const uint32_t g = d->lgen;', 'const uint32_t g=__atomic_load_n(&d->lgen,__ATOMIC_ACQUIRE);')
    s=sub(s,'if (d->lgen == g)', 'if (__atomic_load_n(&d->lgen,__ATOMIC_RELAXED) == g)')
    s=sub(s,'while (dp->dpu_on && ms < 1500)','while ((dp->dpu_on || hes_dp_scanout_busy()) && ms < 1500)')
    s=sub(s,'s3_branch();','dp->ml.tmds_max_khz=0;\n    s3_branch();')
    s=sub(s,'o->pclk_khz == m->pclk_khz)','''o->pclk_khz == m->pclk_khz &&
                o->hfp==m->hfp && o->hsw==m->hsw && o->vfp==m->vfp && o->vsw==m->vsw &&
                !((o->flags^m->flags)&(ICEDP_M_HNEG|ICEDP_M_VNEG)))''')
    s=sub(s,t(3456,3456),'''            if(n+1==ICELAND_DP_MODES && ch==~0u && (l->m[l->chosen].flags&ICEDP_M_FITS)){
                b=l->chosen; bk=mkey(&l->m[b]);
            }
'''+t(3456,3456))
    s=sub(s,t(3491,3491),t(3491,3491)+'''        // The public IOMFB ABI has room for just one extension.
        k->edid[127]+=(uint8_t)(k->edid[126]-(k->edid_len/128-1));
        k->edid[126]=(uint8_t)(k->edid_len/128-1);
''')
    s=sub(s,'dp->lgen++;','''__atomic_store_n(&dp->req,((uint64_t)k->seq<<32)|~0u,__ATOMIC_RELEASE);
    __atomic_add_fetch(&dp->lgen,1u,__ATOMIC_RELEASE);
    hes_dp_scanout_signal();''')
    s=sub(s,'if (m->w > iceland_dpout_max_width()) {','''if (m->w > iceland_dpout_max_width() ||
        !hes_dp_mode_safe(m->w,m->h,m->htot,m->vtot,m->hfp,m->vfp,m->hsw,m->vsw,
                          m->pclk_khz,m->refresh_mhz)) {''')
    # Keep the original kHz numerator. Doubling the parent instead
    # preserves a half-kHz input to the stock rational divider.
    s=sub(s,'s3_pclk_on(uint32_t ri, uint32_t pclk)',
          's3_pclk_on(uint32_t ri, uint32_t pclk, bool wide)')
    s=sub(s,'frac16(pclk, rate_px[ri], &m, &n);',
          'frac16(pclk, rate_px[ri]*(wide?2u:1u), &m, &n);')
    s=sub(s,'if (!s3_pclk_on(ri, m->pclk_khz)) {','''const bool wide=hes_dp_wide(m->w,m->pclk_khz);
    if (!s3_pclk_on(ri,m->pclk_khz,wide)) {''')
    s=sub(s,'mv = dp->pm * 5;', 'mv = dp->pm * (wide ? 10 : 5);')
    s=sub(s,t(3082,3082),'    jw(p+P_INTF,(rd(p+P_INTF)&~0x10u)|(wide?0x10u:0));\n')
    s=sub(s,'k->lanes = dp->s3_ln;', '''k->wide_bus=hes_dp_wide(l->m[l->chosen].w,l->m[l->chosen].pclk_khz);
        k->lanes = dp->s3_ln;''')
    return training(s,t)

def training(s,t):
    # The single Type-C port can replay only a brief diagnostic on USB
    # reconnect. Never persist the monitor ID, its EDID or a framebuffer.
    for tag,call in [('PH_PHY','s2_phy()'),('PH_AUX_SELECT','s2_sbu()'),
                     ('PH_DPCD','s2_aux()'),('PH_EDID','s2_edid()')]:
        key='if (!'+call+') {'
        s=sub(s,key,'hes_phase='+tag+';\n    '+key,2 if tag=='PH_EDID' else 1)
    # Check the same attachment while polling. Do not block the USB
    # role worker through four full AUX timeouts after cable removal.
    s=sub(s,'uint32_t raw = rd(b + A_INTR);', '''if(!(t&63) && !hes_current_connector())return I_NONE;
        uint32_t raw = rd(b + A_INTR);''')
    s=sub(s,'s3_edid_modes();','hes_phase=PH_MODES;\n    s3_edid_modes();')

    s=sub(s,'s3_phy_on(ri, ln);','hes_phase=PH_PLL;\n        s3_phy_on(ri, ln);')
    s=sub(s,'s3_ml_enable(ln);','hes_phase=PH_TRAIN;\n        s3_ml_enable(ln);')
    s=sub(s,'const bool wide=hes_dp_wide(m->w,m->pclk_khz);',
          'hes_phase=PH_PIXEL;\n    const bool wide=hes_dp_wide(m->w,m->pclk_khz);')
    s=sub(s,'return st ? st : I_NONE;', 'hes_bad_aux=st?st:I_NONE;\n        return hes_bad_aux;')
    s=sub(s,'return 1u << 30;', 'hes_bad_aux=1u<<30;\n                return hes_bad_aux;')
    # No downstream monitor to settle for native DisplayPort. A branch
    # device must re-read the real monitor after its sink count stabilizes.
    s=sub(s,'s3_settle();','if(c[5]&1u)s3_settle();')
    s=sub(s,'if (pan_gone("after the settle"))', 'if (!dp->eblocks || pan_gone("after the settle"))')
    s=sub(s,'IOSleep(250);', '''if(same>=2)break;
        IOSleep(100);''')
    s=sub(s,'memcpy(k, dp->edid + 8, 4);','if(!cnt || same<2){dp->eblocks=0;return;}\n    memcpy(k, dp->edid + 8, 4);')
    s=sub(s,'say_q("s3 edid: the re-read FAILED: the first read is used\\n");','dp->eblocks=0;')
    s=sub(s,'s3_phy_on(ri, ln);','if(!s3_phy_on(ri,ln))return false;')
    s=sub(s,'if (!s3_lclk_on()) {','if (!s3_lclk_on() || !hes_pll_late(ln)) {')
    s=sub(s,'s3_swing(ri, dp->tv, dp->tp);','if(!s3_swing(ri,dp->tv,dp->tp))return I_NONE;')
    s=sub(s,t(2983,2984),'''        if(dw(0x101,(uint8_t)(ln|(c[2]&0x80))) || dw(0x100,rate_bw[ri]))return false;
''')
    s=sub(s,'dwn(0x107, b, 2);','if(dwn(0x107,b,2))return false;')
    s=sub(s,'dw(0x10a, 1);','if(dw(0x10a,1))return false;')
    s=sub(s,t(2882,2882),'''    if(dw(0x102,0x21))return 1;
''')
    s=sub(s,t(2884,2884)+t(2885,2885),'''    if(s3_levels(ri,ln))return 1;
    unsigned cr_limit=0;
    for(n=0;n<4;n++){
        if(++cr_limit>16)return 1;
''')
    s=sub(s,t(2902,2903),'''        if(s3_levels(ri,ln))return 1;
    }
''',2)
    s=sub(s,'dw(0x102, (uint8_t)pat);','if(dw(0x102,(uint8_t)pat))return 2;')
    s=sub(s,t(3792,3793),'''    if(dw(0x102,0)){s3_down("sink pattern",true);return false;}
    lflush();
''')
    s=sub(s,t(3869,3872),'''    hes_phase=PH_SINK;
    if(aux_try(true,true,0x100,dp->f_d100,2) || aux_try(true,true,0x107,dp->f_d107,2) ||
       ((c[13]&1) && aux_try(true,true,0x10a,&dp->f_d10a,1)) ||
       aux_try(true,true,0x600,&dp->f_d600,1))return;
''')
    s=sub(s,t(3876,3878),'''    unsigned i=0;
    while(dw(0x600,v)){
        if(++i>=3 || !hes_current_connector())return;
        IOSleep(1);
    }
''')
    s=sub(s,'jw(d->dpl + L_STATE, 0x80);','''const uint32_t before=rd(d->dp+A_INTR2);
        if(before&1u)wr(d->dp+A_INTR2,2u|(before&(0x249u<<2)));
        jw(d->dpl + L_STATE, 0x80);''')
    s=sub(s,'d->dpu_on = 1;','''ok=ok && wait_bits(d->dpl+L_READY,1,1,10000,500) && hes_current_connector();
        if(!ok){
            jw(d->dpl+L_STATE,0x100);
            lflush();
            (void)intr2_wait(8,30);
        }
        __atomic_store_n(&d->dpu_on,ok?1u:0u,__ATOMIC_RELEASE);
        snd_stream(ok);''')
    s=sub(s,'d->dpu_on = 0;', '__atomic_store_n(&d->dpu_on,0u,__ATOMIC_RELEASE);',2)
    s=sub(s,'dp->dpu_on = 0;', '__atomic_store_n(&dp->dpu_on,0u,__ATOMIC_RELEASE);')
    s=sub(s,'d != NULL && d->dpu_on != 0','d && __atomic_load_n(&d->dpu_on,__ATOMIC_ACQUIRE)')
    return s

def build(env,bsd):
    if os.getenv('HES_PUBLIC_CI')!='1':
        for n in ('live','running'):
            hardware(root/'private'/(n+'.dtb'))
    out=env['out']/'dp'
    out.mkdir(exist_ok=True)
    src=out/'HesDpLink.c'
    src.write_text(link_source(os.getenv('HES_UFS_DATA')!='1'))
    obj=src.with_suffix('.o')
    bsd(env,src,obj,('-Oz','-I',str(here),'-I',str(pkg/'dp'),'-Wno-unused-variable','-Wno-unused-function',
                     '-Wno-unused-const-variable','-Wno-implicit-fallthrough'))
    monitor=out/'HesMonitor.cpp'
    monitor.write_text(monitor_source())
    env['compile_cpp'](monitor,monitor.with_suffix('.o'),('-Oz','-I',str(here)))
    return [obj,monitor.with_suffix('.o')]

# Iceland's 26C5035r display subclass uses process-wide globals for the
# primary. Give this object its own class, factory and counters. Share
# only the audited IOMFB bindings, not the primary swap observer.
def external_source():
    import runpy
    t=source('dp/NativeLegacyDisplay.cpp')
    s=(here/'HesSchedule.h').read_text().replace('#pragma once','')+t(1,161)+t(250,358)+t(377,406)+t(441,465)+t(467,491)+'''
        const bool done=iceland_dpout_flushed();
        if(!done && ns>120000000ULL){
            if(!dpoRej++)hes_record("MARK DAILY DPHEAD 5 0 0 0");
            hes_dp_latch_failed();
            return;
        }
'''+t(493,506)+t(507,529)+t(535,545)+t(546,750)+t(789,816)+t(823,825)+t(834,852)+t(1047,1168)
    s+=t(1176,1176)+t(1178,1182)+t(1196,1200)
    s+=t(1474,1482)+t(1489,1491)+t(1550,1556)+t(1558,1598)
    s+=t(1609,1623)+t(1633,1640)+t(1643,1706)+t(1710,1710).replace('} else if','if')+t(1711,1715)+'''
        if(!latchTimer || !fenceTimer || !vsyncTimer ||
           iceland_dpout_register(this,&dpoPrepCb,&dpoPlugCb)){
            // The superclass has already started. Detach alone would
            // leave callback sources or a logical PM node on the workloop.
            stop(provider);return false;
        }
        // Lifetime is that of the independent connector, including while no
        // sink is present. A single DP head owns all subsequent re-plugs.
        retain();
'''+t(1716,1728)+t(1734,1806)+(here/'HesTransfer.inc').read_text()+t(2066,2072)+t(2074,2092)+t(2094,2112)+t(2114,2301)+t(2305,2362)+'''
    IOReturn newUserClient(task_t task,void *security,UInt32 type,IOUserClient **client) override {
        return IOMobileFramebufferLegacy::newUserClient(task,security,type,client);
    }
    bool startHardware() override {
        IOService *provider=getProvider();
        OSNumber *mode=provider?OSDynamicCast(OSNumber,provider->getProperty("hes-dp-out")):nullptr;
        return mode && mode->unsigned32BitValue()==1 && startDpOut(1);
    }
'''+t(2411,2550)+t(2650,2659)+t(2668,2674)+(here/'HesOutput.inc').read_text()+t(2756,2765)+'''
                if(self->fenceTimer)self->fenceTimer->cancelTimeout();
                if(self->vsyncTimer)self->vsyncTimer->cancelTimeout();
                self->vsyncArmed=false;
                self->dpoDirectActive=false;
                self->dpoPendingSlot=-1;
                self->dpoGeneration=0;
                self->dpoModes=0;
                self->dpoSwaps=0;
                self->dpoRej=0;
                self->dpoShown=self->dpoPrev=-1;
                self->clear_up_swap_queue_gated();
                self->dpoReleaseDirect(false);
            }
            const uint32_t online=connect?1u:0u;
            OriginalLegacyStateRequest state={0,online,0,online,1,{}};
            self->applyStateRequest(&state,false);
            if(connect)native_legacy_set_refresh_properties(self);
            native_legacy_hotplug_notify(self,online);
            if(connect){self->armVsync();self->kickSwapQueue();}
            return kIOReturnSuccess;
        },this,on?this:nullptr);
    }
'''+t(2783,2788)+t(2790,2817)+'''
            if(!loop || loop->runAction(action,this,&swap)!=kIOReturnSuccess){
                OSSafeReleaseNULL(swap.map);return -1;
            }
'''+t(2820,2822)+'''
        if(!setDpRate(m))return -1;
        dpoName[0]=dpoMfr[0]=0;
        dpoProduct=0;
'''+t(2839,2853)+'''
        dpoL=nullptr;
        if(!published || !dpoModes || dpoCurrent>=dpoModes ||
           dpoIndex[dpoCurrent]!=l->chosen || !publishDpContainer(l))return -1;
        dpoGeneration=l->seq;
        setProperty("DisplayWidth",width,32);
        setProperty("DisplayHeight",height,32);
        setProperty("DPTimingModeId",kDpoTimingID+dpoCurrent,32);
'''+t(2859,2887)+t(2889,2898)+'''
        return true;
    }
    IOReturn get_block(task_t,uint32_t block,uint32_t offset,const uint64_t *,uint32_t count,
                       uint8_t *out,size_t size) const override {
        if(block!=65)return kIOReturnUnsupported;
        if(!dpPlugged || dpoCurrent>=dpoModes)return kIOReturnNotReady;
        const uint32_t info[11]={0,uint32_t(kDisplayColorID),uint32_t(kDpoTimingID+dpoCurrent)};
        if(offset || count || !out || sizeof(info)!=size)return kIOReturnBadArgument;
        memcpy(out,info,sizeof(info));
        return kIOReturnSuccess;
    }
'''+t(2924,2936)+t(2944,2944)
    s=sub(s,t(1668,1668),'')
    s=sub(s,t(2262,2263),'')
    s=sub(s,'(vm_size_t)bytes,PAGE_SIZE)', '(vm_size_t)bytes,16384)',2)
    s=sub(s,t(348,348),t(348,348)+'''
extern "C" bool hes_dp_direct_flip(unsigned,unsigned,bool);
extern "C" unsigned hes_dp_schedule(bool);
extern "C" unsigned hes_dp_copy_edid(uint32_t,uint8_t *,unsigned);
extern "C" int hes_dp_select_mode(uint32_t,uint32_t);
extern "C" void hes_record(const char *);
extern "C" void hes_dp_latch_failed(void);
''')
    s=sub(s,'            disarmFenceWatch();','',2)
    s=sub(s,'vsyncTimer->wakeAtTime(vsyncNext);native_legacy_vsync_observed(0,vsyncHz);',
            'vsyncTimer->wakeAtTime(vsyncNext);')
    s=re.sub(r'if\(!dpOut\)native_legacy_(pm|registration|vsync|swap_validation)_observed\([^;]*\);',
             '',s)
    s=sub(s,'else if(!accepted && dpoRej<6u)', 'if(!accepted && dpoRej<6u)')
    s=sub(s,'OriginalLegacyStateRequest request={1,0,0,1,1,{}};', 'OriginalLegacyStateRequest request={0,1,0,1,1,{}};')
    s=sub(s,'if(scans() && bootMapping)announcePoweredByFirmware();','if(!dpOut && scans() && bootMapping)announcePoweredByFirmware();')
    s=sub(s,'dpPlugged=false,dpoContainer=false','dpPlugged=false')
    s=sub(s,'uint32_t iova; uint32_t stride; };','uint32_t iova; uint32_t stride; uint64_t bytes; hesdp::Producer producer; };')
    s=sub(s,'dpoSlots[i].stride==stride && dpoSlots[i].iova','dpoSlots[i].stride==stride && dpoSlots[i].bytes==bytes && dpoSlots[i].iova')
    s=sub(s,'{surface,memory,iova,stride};','''{surface,memory,iova,stride,bytes,{}};
        dpoSlots[pick].producer.capture(memory->getLength(),[&](uint64_t off,uint64_t &length){
            IOByteCount n=0;
            const auto pa=memory->getPhysicalSegment(off,&n,kIOMemoryMapperNone);
            length=n;
            return pa;
        });''')
    s=sub(s,'latchTimer->setTimeoutUS(200);','latchTimer->setTimeoutUS(hes_dp_schedule(true));')
    s=sub(s,'bool gopSurfaceFence=false,','bool gopSurfaceFence=true,')
    s=sub(s,'    bool dpoDirectActive=false;','    unsigned dpoWaits=0; bool dpoDirectActive=false;')
    s=sub(s,'self->dpoRej=0;', 'self->dpoRej=self->dpoWaits=0;')
    s=sub(s,'const uint64_t interval=(1ull<<32)/hz;','''const uint64_t interval=dpoPeriodNs?
            ((dpoPeriodNs<<32)+500000000ULL)/1000000000ULL:(1ull<<32)/hz;''')
    s=sub(s,'nanoseconds_to_absolutetime(interval*1000000000ull>>32,&machTime);',
          'nanoseconds_to_absolutetime(dpoPeriodNs?dpoPeriodNs:(interval*1000000000ull>>32),&machTime);')
    s=sub(s,'(8ULL<<20)','(64ULL<<20)')
    s=sub(s,'            iceland_dpout_direct_map((uint32_t)pick,nullptr,0);',
            '            if(!iceland_dpout_direct_map((uint32_t)pick,nullptr,0))return -1;')
    s=sub(s,t(537,537),'                if(!iceland_dpout_direct_map((uint32_t)i,nullptr,0))continue;\n')
    s=sub(s,t(1564,1564),'        if(vsyncNext<=now)vsyncNext=now+vsyncInterval;\n')
    s=sub(s,'!putNumber(source,"IOMFBMaxCompressedSizeInBytes",0)',
          '''!putNumber(source,"IOMFBMaxCompressedSizeInBytes",0) ||
               !putNumber(source,"IOMFBCompressionSupport",0) ||
               !putNumber(source,"IOMFBAsyncRGBCompressionSupport",0)''')
    s=sub(s,'if(enabled==1 && logicalPM && scans() && bootMapping && request)',
          'if(enabled==1 && logicalPM && dpPlugged && bootMapping && request)')
    s=sub(s,'if(hz<=60 || hz>240)return true;', 'if(hz<23 || hz>240)return true;')
    s=sub(s,'if(!pa || (pa&0xfff) || !length)return -1;',
          'if(!pa || (pa&0xfff) || !length || (length<bytes-offset && (length&4095)))return -1;')
    s=sub(s,'            offset+=length;\n        }\n        return 0;\n    }\n    bool startDpOut',
          '            offset+=length<bytes-offset?length:bytes-offset;\n        }\n        return 0;\n    }\n    bool startDpOut')
    # No secondary-class path can touch the backlight, remap the panel,
    # set the global refresh policy or subscribe to the primary GPU IRQ.
    s=runpy.run_path(str(root/'hes/display/legacy_queue.py'))['queue_abi'](s)
    s=s.replace('NativeLegacyDisplay','HesExternalDisplay')
    owned=('c2_stats center_half direct direct_snapshot display_allocate e1_stats early_failures '
           'early_retires formats frame_lag gpu_complete latch_stats phase1_e1_snapshot '
           'phase1_latch_snapshot phase1_snapshot refresh_hz request_layout ring ring_cap ring_count '
           'scan_return snap snap_count surfaces swap_timeouts swapstat').split()
    s=re.sub(r'\bnative_legacy_('+'|'.join(owned)+r')\b',r'hes_external_\1',s)
    return s

def head(env):
    out=env['out']
    src=out/'HesExternalDisplay.cpp'
    src.write_text(external_source())
    obj=src.with_suffix('.o')
    env['compile_cpp'](src,obj,('-Oz','-I',str(out),'-I',str(root/'upstream/drivers/GopFramebuffer'),
                        '-I',str(pkg/'dp')))
    raw=obj.read_bytes()
    syms=env['object_symbols'](raw)
    slots=env['slots']
    table=env['object_vtable'](raw,syms,'__ZTV18HesExternalDisplay',len(slots)+1)
    if not all(table[:-1]) or table[-1] or len(table)!=len(slots)+1:
        raise ValueError('HES DP framebuffer vtable extent')
    imports={n for n,_,k in syms if k==1}
    defs={n for n,_,k in syms if k!=1}
    if any(n.startswith('_native_legacy_') for n in defs):
        raise ValueError('HES DP display overrides primary symbol')
    if any(n.startswith(('_iceland_dpu_','_iceland_backlight_','_native_legacy_gpu_',
                         '_native_adreno_register_display_wake','_native_ufs_',
                         '_PE_initialize_console','_vc_progress_set')) for n in imports):
        raise ValueError('HES DP display generated with primary operations')
    for required in ('_hes_dp_direct_flip','_iceland_dpout_register','_hes_dp_select_mode','_hes_dp_copy_edid',
                     '_native_legacy_hotplug_notify','_iceland_dpout_direct_map','_iceland_dpout_flushed'):
        if required not in imports:raise ValueError(('HES DP missing',required))
    for i,(name,word) in enumerate(table[:-1]):
        if not ((word>>63) and (word>>48)&1 and (word>>49)&3==0 and ((word>>32)&65535)==slots[i][1]):
            raise ValueError(('HES DP vtable diversity',i,name))
        if name.startswith(('__ZN18HesExternalDisplay','__ZNK18HesExternalDisplay')):continue
        if i in env['pure']:raise ValueError(('HES DP pure slot',i,name))
        if '25IOMobileFramebufferLegacy' in name:
            if env['bindings'].get(name)!=slots[i][0]+env['slide']:
                raise ValueError(('HES DP slot vs 26C5035r',i,name))
        elif i>=env['BASE'] or slots[i][0] in env['family']:
            raise ValueError(('HES DP unverified slot',i,name))
    for name in imports:
        if '25IOMobileFramebufferLegacy' in name and name not in env['bindings']:
            raise ValueError(('HES DP unmapped function',name))
    result=out/'HesExternalDisplay.late.o'
    env['make_late'](env['objcopy'],obj,result,src.name)
    print('HES DP head, 26C5035r verified',len(slots),'slots, isolated from panel')
    return result
