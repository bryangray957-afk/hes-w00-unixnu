"""Compose the validated Iceland playback transport with the HES .117 board."""
from pathlib import Path
from speakers import generate
root=Path(__file__).resolve().parents[2]
ref=(root/'iceland/package/audio/IcelandAudioProbe.cpp').read_text()

def part(begin,end):
    i=ref.index(begin)
    return ref[i:ref.index(end,i+len(begin))]

def reach():
    s=(root/'sheng/package/ShengAudioReach.c').read_text()
    assert s.count('put32(&w, LPAIF); put32(&w, I2S_SECONDARY); put16(&w, I2S_SD1);')==1
    s=s.replace('put32(&w, LPAIF); put32(&w, I2S_SECONDARY); put16(&w, I2S_SD1);',
                'put32(&w, 3); put32(&w, 0); put16(&w, 1);')
    # The application still writes packed 16-bit stereo PCM. Convert only
    # the sink side to the .117 dual 32-bit speaker slots.
    k='pcm_output(&w, converter, f, DEINTERLEAVED_UNPACKED);'
    assert s.count(k)==1
    # The HDMI/DP transport on .117 expects 24 valid bits. Keep the
    # existing PCM decoder input at 16 bits and the I2S graph at 32.
    bits='put16(w, f->bits); put16(w, f->bits - 1u);'
    assert s.count(bits)==1
    s=s.replace(bits,'put16(w, f->bits==24 ? 32 : f->bits); put16(w, f->bits - 1u);')
    s=s.replace(k,'''ArFormat wire = { f->rate, converter==HesDpaCnv ? 24u : 32u, f->channels };
    pcm_output(&w, converter, &wire, DEINTERLEAVED_UNPACKED);''')
    return '#include "HesDpaGraph.h"\n'+s+'\n#include "HesDpaGraph.inc"\n'

def compose(dest,capture=False):
    generate(dest)
    s='// SPDX-License-Identifier: BSD-2-Clause-Patent\n'
    s+=part('#include <IOKit/IOLib.h>','#include "IcelandTfa98xx.h"')
    s+=part('#include "ShengAdsp.h"','void iceland_adsp_start(').replace('../common/','')
    s+='void hes_record(const char *);\n'
    s+=part('void native_audio_service_static_init','volatile uint32_t native_audio_tfa_revs')
    s+='}\n#include "HesFs.h"\n#include "HesPlayback.h"\n#include "HesAudioRecovery.h"\nnamespace {\n'
    s+=part('constexpr uint64_t kGcc','constexpr uint64_t kMicDmaPa').replace('0xac000000ULL','0xafd00000ULL')
    s+=part('constexpr uint32_t kDmaBytes','constexpr uint32_t kMicPort')
    s+=part('constexpr uint32_t kRate','constexpr uint32_t kMicPeriodFrames')
    s+=part('constexpr uint32_t kRingFrames','constexpr uint64_t kI2cBase')
    s+='''
static_assert(kSlots*kPeriodBytes<=kDmaBytes,"periods outside speaker DMA arena");
static_assert(hes::pcm::warmup<=kInFlight && kInFlight<kSlots,"invalid playback depth");
'''
    s+=part('struct Region {','struct AudioCtx {')
    ctx=part('struct AudioCtx {','void ensureI2cClocks(')
    ctx=ctx.replace('se[2], dmaWin, micDmaWin','se[1], dmaWin').replace('bus[2]','bus[1]').replace('busReady[2]','busReady[1]')
    ctx=ctx.replace('outRing, inRing','outRing').replace('    bool tone;','    fs19::Filter filter;')
    ctx=ctx.replace('    uint32_t inFlight;','    uint32_t inFlight;\n    hes::pcm::Output<kSlots> playback;')
    assert ctx.count('IOLock *rxLock;')==1
    ctx=ctx.replace('IOLock *rxLock;','uint32_t wakeSeq;')
    s+=''.join(l for l in ctx.splitlines(True) if not any(k in l for k in ('mic','IcelandTfa','inSamples','ampsPowered','sleepReq')))
    callbacks=part('void onAdspState(', 'bool nextAnswer(')
    assert callbacks.count('IOLockWakeup(a->rxLock, &a->rxCount, false);')==1
    assert callbacks.count('    IOLog("iceland-audio: GLINK')==1
    s+='#include "HesAudioEvent.inc"\n'
    if capture:
        s+='#include "HesMicCallback.inc"\n#include "HesDpaCallback.inc"\n'
        callbacks=callbacks.replace('    if (a) __atomic_store_n(&a->adspUp',
            '    if(!up){captureLinkDown();dpaLinkDown();}\n    if (a) __atomic_store_n(&a->adspUp')
        callbacks=callbacks.replace('    IOSimpleLockLock(a->rxSpin);',
            '    if(ans.dst_port==HesDpaPort){dpaAnswer(ans);return;}\n    if(hes::mic::isCapture(ans)){captureAnswer(ans);return;}\n    IOSimpleLockLock(a->rxSpin);')
    s+=callbacks.replace(' || !a->rxLock','').replace(
        'IOLockWakeup(a->rxLock, &a->rxCount, false);','wakeAudio(a);').replace(
        '    IOLog("iceland-audio: GLINK','    if(a)wakeAudio(a);\n    IOLog("iceland-audio: GLINK')
    s+=part('bool gprSend(', 'bool gprCmd(')
    s+='#include "HesAudioReply.inc"\n'
    s+='#include "HesSpeaker.inc"\n'
    s+=part('bool graphsCmd(', 'bool openMicGraph(')
    s+=part('void cacheClean(', '// Audiophile').replace(' || a->tone','')
    s+=part('bool submitPeriod(', '    const uint32_t slot =').replace('uint64_t n) {','uint64_t n,bool silent=false) {')
    s+='''    if(!a->ctl || !a->outSamples)return false;
    const uint32_t ticket=a->playback.acquire(silent);
    if(!ticket)return false;
    const uint32_t slot=ticket%kSlots;
    auto *dst=reinterpret_cast<int16_t *>(a->dmaVa+slot*kPeriodBytes);
    if(silent)memset(tmp,0,sizeof tmp);
    else{
        a->playback.take(a->ctl,a->outSamples,tmp,n);
'''
    s+=part('        uint64_t recent = 0;\n        nanoseconds_to_absolutetime(100000000ULL, &recent);',
            '            processSpeakerPair').replace('!a->tone && ','')
    s+='''            tmp[2*i]=a->filter.run(tmp[2*i],0);
            tmp[2*i+1]=a->filter.run(tmp[2*i+1],1);
'''
    s+='''        }
        if((__atomic_load_n(&a->ctl->state,__ATOMIC_ACQUIRE)&hes::pcm::muted) ||
           !(wantNow&ShengAudioOutputRunning)){
            a->filter={};
            memset(tmp,0,sizeof tmp);
        }
    }
    memcpy(dst,tmp,kPeriodBytes);
    cacheClean(dst,kPeriodBytes);
    const unsigned bytes=ar_write(b,sizeof b,kPort,ticket,a->dspAddr+slot*kPeriodBytes,a->memHandle,kPeriodBytes);
    if(!bytes || !gprSend(a,b,bytes)){a->playback.complete(ticket);return false;}
    ++a->inFlight;
    native_audio_stats[4]=native_audio_stats[4]+1;
    return true;
}
'''
    s+=part('void startOutput(', '    // Power up pre-initialized')
    s+='    a->filter={};\n'
    start=part('    a->nextPeriod = a->donePeriod = a->firstPeriod =','    if (a->ampsPowered) {').replace(
        '    a->ctl->out_frames = 0;', '    a->ctl->out_frames = 0;\n    a->playback.start(a->ctl,a->firstPeriod);')
    initial='while (a->inFlight < kInFlight && submitPeriod(a, a->nextPeriod)) a->nextPeriod++;'
    assert start.count(initial)==1
    s+=start.replace(initial,'while(a->inFlight<hes::pcm::warmup)if(!submitPeriod(a,0,true))return;')
    s+='''    if(!graphsCmd(a,AR_OP_GRAPH_STOP))
        __atomic_store_n(&a->graphReady,false,__ATOMIC_RELEASE);
    const uint64_t end=nowMs()+80;
    while(a->inFlight){
        ArAnswer ans{};
        const auto now=nowMs();
        if(now>=end || !nextAnswer(a,ans,uint32_t(end-now>20?20:end-now)))break;
        (void)drainingReply(a,ans);
    }
    a->inFlight=0;
'''
    s+=part('    // Clear stale ring samples only when idle','bool submitMicRead(').replace('!a->tone && ','')
    s+=part('void handleAnswer(', '    } else if (ans.opcode == AR_OP_READ_DONE) {')+'    }\n}\n'
    s+=part('bool configureAudioSmmuBypass()', '    const uint32_t scr0 =')
    s+='    HesSmmuGuard lock;\n'
    s+=part('    static const uint16_t kAudSids[4]', '    IOLog("iceland-audio: SMMU audio bypass')
    s+='    return mapped==4;\n}\n'
    s+='bool allocateRings(AudioCtx *a){\n'
    mem=part('    const size_t outBytes =','    a->inRing = OSSharedPtr')
    s+=''.join(l for l in mem.splitlines(True) if 'inBytes' not in l)
    s+=part('    if (mapRegion(kLowDmaPa', '    if (mapRegion(kMicDmaPa')
    mem=part('    if (a->control && a->outRing && a->inRing) {','    // 2. Publish')
    mem=mem.replace(' && a->inRing',' && a->dmaVa').replace('SHENG_AUDIO_IN_CHANNELS','0').replace(' | ShengAudioInputReady','')
    mem=mem[:mem.index('        iceland_power_log(')]+mem[mem.index('        uint64_t anchor'):]
    s+=''.join(l for l in mem.splitlines(True) if 'inRing' not in l)
    s+='    return a->ctl!=nullptr;\n}\n'
    if capture:
        s+='#include "HesMicWorker.inc"\n#include "HesDpaWorker.inc"\n'
    s+='#include "HesAudioWorker.inc"\n'
    s+='} // namespace\n'
    s+=part('extern "C" IOBufferMemoryDescriptor *sheng_audio_memory','    if (selector == ShengAudioStartInput)')
    old='if (gAudio->rxLock) IOLockWakeup(gAudio->rxLock, &gAudio->rxCount, false);'
    assert s.count(old)==2
    s=s.replace(old,'wakeAudio(gAudio);')
    assert 'rxLock' not in s
    s=s.replace('    else if (type == ShengAudioMemoryInput) m = gAudio->inRing.get();','')
    # A microphone or DP-only provider must not expose an unusable speaker.
    assert s.count('    if (!gAudio) return nullptr;')==1
    s=s.replace('    if (!gAudio) return nullptr;',
                '    if (!gAudio || !__atomic_load_n(&gAudio->graphReady,__ATOMIC_ACQUIRE))return nullptr;')
    s=s.replace('    if (!gAudio) return -1;', '    if (!gAudio || !__atomic_load_n(&gAudio->graphReady,__ATOMIC_ACQUIRE))return -1;')
    s+='''    return -1;
}
extern "C" bool hes_audio_register(){return registerAudio();}
extern "C" void hes_audio_start(){
    if(!pendingAudio || !speakerLaunch.claim())return;
    thread_t t=nullptr;
    if(kernel_thread_start(audioWorker,pendingAudio,&t)==KERN_SUCCESS)thread_deallocate(t);
    else {soundLog(-1);speakerLaunch.release();}
}
'''
    if capture:
        assert s.count('captureAnswer(ans);')==s.count('captureLinkDown();')==1
        s=s.replace('native_audio_stats[3] = native_audio_stats[3] + 1;', '__atomic_fetch_add(&native_audio_stats[3],1,__ATOMIC_RELAXED);')
        s=('#define HES_MIC_INPUT 1\n#include "HesDpaAbi.h"\n#include "HesDpaPcm.h"\n#include "HesMicHw.h"\n#include "HesMicQueue.h"\n'
           'extern "C" unsigned hes_panel_dark;\n'+s+
           'extern "C" bool hes_mic_available(){return inputReady();}\n'
           'extern "C" bool hes_mic_request(IOBufferMemoryDescriptor *m,bool start){return inputRequest(m,start);}\n')
        s+='#include "HesDpaExports.inc"\n'
    # Keep the ABI unchanged while backing all user mappings with whole VM
    # pages. The control structure remains at offset zero.
    for orig,replacement in [('memOpts, 4096, 4096','memOpts, 16384, 16384'),
                             ('memOpts, outBytes, 4096','memOpts, outBytes, 16384'),
                             ('a->control->getBytesNoCopy(), 0, 4096','a->control->getBytesNoCopy(), 0, 16384')]:
        assert s.count(orig)==1,orig
        s=s.replace(orig,replacement)
    return '#include "HesSmmuGuard.h"\n'+s
