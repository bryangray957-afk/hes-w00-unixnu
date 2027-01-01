"""Exercise the actual patched BSD queue with overflow and a real DE replay."""
import json,os,runpy,subprocess,tempfile
from pathlib import Path
root=Path(__file__).resolve().parents[2]
source=os.getenv('HES_SYSTEMCALLS_SOURCE')
src=(Path(source) if source else next(root.glob('upstream/out/hes/*/*/tree/.cache/xnu-work/bsd/dev/arm/systemcalls.c'))).read_text()
start=src.index('struct hes_events {')
end=src.index('\n}',src.index('\nhes_take(char *',start))+2
queue=src[start:end]+'\n'
stub=r'''
static bool irq_enabled=true;
static unsigned masks,restores;
static bool ml_set_interrupts_enabled(bool on){
    bool old=irq_enabled;
    // Restoring an already masked interrupt state is a no-op.
    if(old!=on){if(on)restores++;else masks++;}
    irq_enabled=on;return old;
}
'''
main=r'''
int main(void) {
    char buf[96];
    assert(!hes_take(buf));
    hes_record("AKS stage=3");
    for(int i=0;i<1000;i++) hes_record("normal");
    hes_record("ABORT 11 applekeystored");
    hes_record("EXIT 11 applekeystored");
    hes_record("OD 73 open err=0 Configurations/Search.plist");
    assert(hes_drops==744);
    assert(hes_take(buf)==0x30000001 && !strcmp(buf,"ABORT 11 applekeystored"));
    assert(hes_take(buf)==0x20000001 && !strcmp(buf,"AKS stage=3"));
    assert(hes_take(buf)==0x20000002 && !strcmp(buf,"EXIT 11 applekeystored"));
    assert(hes_take(buf)==0x20000003 && !strcmp(buf,"OD 73 open err=0 Configurations/Search.plist"));
    for(int i=0;i<256;i++) assert(hes_take(buf)==745+i && !strcmp(buf,"normal"));
    assert(!hes_take(buf));
    hes_gate=1; hes_record("collision"); assert(!hes_take(buf)); hes_gate=0;
    assert(hes_drops==745 && irq_enabled && masks==restores);
    const unsigned beforeNested=masks;
    irq_enabled=false;hes_gate=1;
    hes_record("nested");assert(!hes_take(buf) && !irq_enabled);
    hes_gate=0;assert(!hes_take(buf) && !irq_enabled);
    assert(masks==beforeNested && restores==beforeNested);
    irq_enabled=true;
    hes_record("OD DB 118 authd db open err=13");
    for(int i=0;i<1000;i++) hes_record("EXEC 72 xpcproxy");
    hes_record("EXIT 105 WindowServer");
    assert(hes_take(buf)==0x30000002 && !strncmp(buf,"OD DB ",6));
    assert(hes_take(buf)==0x30000003 && !strcmp(buf,"EXIT 105 WindowServer"));
    assert(hes_take(buf)==0x200002ec && !strcmp(buf,"EXEC 72 xpcproxy"));
    for(int i=0;i<68;i++)
        hes_record(i<40?"OD DB 115 securityd_system keychain stat64 err=0":
                        "OD DB 115 securityd_system keychain stat64 err=2");
    hes_record("MARK THP FRAME");
    hes_record("OD DB 115 authd db open err=20");
    hes_record("OD DB 115 unknown");
    hes_record("MARK RAM4K n=16384");
    assert(hes_take(buf)==0x30000004 && !strcmp(buf,"MARK THP FRAME"));
    assert(hes_take(buf)==0x30000005 && strstr(buf,"err=20"));
    assert(hes_take(buf)==0x30000006 && strstr(buf,"unknown"));
    assert(hes_take(buf)==0x30000007 && strstr(buf,"RAM4K"));
    int ordinary=0;
    while(hes_take(buf))if(!strncmp(buf,"OD DB ",6))ordinary++;
    assert(ordinary==68);
    if(getenv("HES_ROOT_STAGE") && !strcmp(getenv("HES_ROOT_STAGE"),"1")){
        for(unsigned i=0;i<13;++i){
            hes_record("MARK METER2 q=7");
            for(unsigned j=0;j<30;++j)hes_record("MARK C4");
        }
        hes_record("MARK ROOT READ n=512");
        hes_record("MARK ROOT DMA 1 100 1 15 16");
        hes_record("MARK DAILY POWER 80 11 -1 -1 4401 418 4716000 502000");
        hes_record("MARK DPU DRAG x");
        unsigned meters=0,roots=0,drags=0,burst=0,power=0;
        for(unsigned id;(id=hes_take(buf))!=0;){
            if(id>>28==1){
                ++burst;assert(burst<=3);
                meters+=!strncmp(buf,"MARK METER2 ",12);
                roots+=!strncmp(buf,"MARK ROOT ",10);
                drags+=!strncmp(buf,"MARK DPU DRAG ",14);
                power+=!strncmp(buf,"MARK DAILY POWER ",17);
            }else{assert((id>>28)==3);burst=0;}
        }
        assert(meters==13 && roots==2 && drags==1 && power==1);
        const char *events[]={
            "MARK DAILY UNIT 1 1 1","MARK DAILY MOTION 7 1 1 0 0 0",
            "MARK DAILY SENSOPEN 2 0 0 0 1 0 0 0","MARK DAILY SENSORPD 1 2",
            "MARK DAILY IMUEVENT 5 0 0 0 0 0 0 0","MARK DAILY IMUDROP 0 0 0 0 0 0 0 0",
            "MARK DAILY WCDPATH 1 0 0","MARK DAILY VTFLOW 4 4 4 4","MARK DAILY VTRECOVER 0"
        };
        const unsigned total=sizeof events/sizeof *events;
        for(unsigned i=0;i<total;++i){
            hes_record(events[i]);
            for(unsigned j=0;j<512;++j)hes_record("MARK C4");
        }
        unsigned peripheral=0,critical=0;
        burst=0;
        for(unsigned id;(id=hes_take(buf))!=0;){
            if(id>>28==1){
                assert(++burst<=3 && peripheral<total && !strcmp(buf,events[peripheral]));
                ++peripheral;
            }else{
                assert((id>>28)==3 && !strcmp(buf,"MARK C4"));
                ++critical;burst=0;
            }
        }
        assert(peripheral==total && critical==256 && masks==restores && irq_enabled);

    }
    return 0;
}
'''
with tempfile.TemporaryDirectory() as tmp:
    exe=Path(tmp)/'test'
    subprocess.run(['xcrun','clang','-fsanitize=address,undefined','-x','c','-','-o',exe],
        input='#include <assert.h>\n#include <stdbool.h>\n#include <stdlib.h>\n#include <string.h>\n'+stub+queue+main,text=True,check=True)
    subprocess.run([exe],check=True)
print('Compiled queue overflow, priority order, contention and drain passed')
de=root/'private/boot-log.SwzVBv/raw.jsonl'
if de.exists():
    summarize=runpy.run_path(str(root/'hes/scripts/boot-events.py'))['summarize']
    with de.open() as f:
        out=list(summarize(f))
    panic=[s for s in out if ' PANIC ' in s]
    assert len(panic)==1 and 'applekeystored[11]' in panic[0] and '[missing' not in panic[0]
    records=[s for s in out if ' #' in s]
    print('DE panic complete; received records',len(records),'FeatureFlags ENOENT filtered',sum('err=2 ' in s and 'FeatureFlags/' in s for s in records))
