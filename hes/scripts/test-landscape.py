"""Check Aqua orientation without connecting to the host WindowServer."""
from pathlib import Path
import os,plistlib,subprocess,tempfile
import hes_user_idle as policy

assert plistlib.loads(policy.LOGIN)==dict(Label=policy.AGENT.stem,RunAtLoad=True,
    LimitLoadToSessionType='Aqua',ProgramArguments=[policy.HELPER,policy.ARG])
assert policy.ARG not in policy.header(False)
root=Path(__file__).resolve().parent
with tempfile.TemporaryDirectory() as t:
    w=Path(t).resolve()
    c=w/'test.c'
    c.write_text('#include "retire-controls.h"\n'+policy.header(True)+r'''
#include <assert.h>
static int rot,scenario,elapsed,requests;
// Never run launchctl on the host. Simulate a mixed result, an absent
// service and a failed override independently for the two user agents.
static unsigned denied,overrides,stopped;
static int mock_agent(const char *verb,const char *label){
    unsigned id=!strcmp(label,"gui/501/com.apple.mediaanalysisd")?1:
                !strcmp(label,"gui/501/com.apple.photoanalysisd")?2:0;
    assert(id);
    if(!strcmp(verb,"disable")){
        assert(!(overrides&id) && !stopped);
        overrides|=id;
        return denied&id?5:0;
    }
    assert(!strcmp(verb,"bootout") && overrides==3 && !((denied|stopped)&id));
    stopped|=id;
    return id==1?3:0;
}
static uint32_t screen(void){return (scenario==6 && requests) || scenario==10 || scenario==12?2:1;}
static int active(uint32_t max,uint32_t *ids,uint32_t *n){
    assert(max==3);ids[0]=1;ids[1]=2;*n=scenario==1 || scenario>=9?2:1;
    if(scenario==10){ids[0]=2;ids[1]=1;}
    if(scenario==11 && requests)*n=1;
    if(scenario==12){ids[0]=2;*n=1;}
    if(scenario==13)*n=3;
    if(scenario==14 && requests){ids[0]=2;*n=1;}
    return 0;
}
static uint32_t builtin(uint32_t id){
    return scenario==9 || scenario==11 || scenario==14?id==1:scenario==15?id==2:0;
}
static uint32_t vendor(uint32_t id){
    if(scenario<9)return 0;
    return id==1?0x55d8:0x04ac;
}
static uint32_t model(uint32_t id){
    return id==2?99:scenario==11?0:1;
}
static double angle(uint32_t id){assert(id==1);return rot;}
static HesDesktopBounds bounds(uint32_t id){
    assert(id==1);
    if(scenario==2)return (HesDesktopBounds){0,0,1920,1080};
    if(scenario==3)return (HesDesktopBounds){0,0,1280,2000};
    const int wide=rot && scenario!=4 && (scenario!=7 || elapsed>7);
    return (HesDesktopBounds){0,0,wide?2304:1440,wide?1440:2304};
}
static int set(uint32_t id,int r){
    assert(id==1 && ((requests==0 && r==270) || (requests==1 && r==0)));
    ++requests;
    if(scenario==5)return 1001;
    rot=r;return 0;
}
static int tick(useconds_t usec){assert(usec==250000 || usec==500000);++elapsed;return 0;}
int main(int argc,char **argv){
    assert(argc==2);
    (void)hes_retire_controls;(void)hes_user_idle;(void)hes_land_login;
    for(denied=0;denied<=3;denied++){
        overrides=stopped=0;
        hes_pause_agents(mock_agent);
        assert(overrides==3 && stopped==(3u^denied));
    }
    const HesDesktop api={screen,active,bounds,angle,set,tick,builtin,vendor,model};
    for(scenario=0;scenario<16;scenario++){
        requests=elapsed=0;rot=scenario==8?270:0;
        int r=hes_make_landscape(&api);
        if(scenario==0 || scenario==7){assert(!r && requests==1 && rot==270);}
        if(scenario>=1 && scenario<=3)assert(requests==0);
        if(scenario==4)assert(r && !rot && requests==2);
        if(scenario==5)assert(r && !rot && requests==1);
        if(scenario==6)assert(r && requests==1);
        if(scenario==8)assert(!r && !requests);
        if(scenario>=9 && scenario<=11)assert(!r && requests==1 && rot==270);
        if(scenario==12 || scenario==13 || scenario==15)assert(r && !requests);
        if(scenario==14)assert(r && requests==1);
    }
    int created=hes_install_once(argv[1],getuid(),HES_LAND_PLIST,".tmp",
        hes_land_plist,sizeof hes_land_plist,0);
    return created?0:1;
}
''')
    exe=w/'test'
    subprocess.run(['xcrun','clang','-std=gnu17','-O1','-Wall','-Werror','-I',root,c,'-o',exe],check=True)
    def run(place,expected):
        x=subprocess.run([exe,place],stderr=subprocess.PIPE)
        assert x.returncode==expected,(x.returncode,x.stderr[-210:])
    d=w/'agents';d.mkdir(mode=0o755)
    run(d,0);p=d/policy.AGENT.name
    assert p.read_bytes()==policy.LOGIN and p.stat().st_mode&0o777==0o644
    run(d,1);assert p.read_bytes()==policy.LOGIN
    p.unlink();p.symlink_to('absent');run(d,1);assert p.is_symlink()
    p.unlink();link=w/'alias';link.symlink_to(d);run(link,1)
    d.chmod(0o777);run(d,1);assert not list(d.iterdir())
    print('HES 270° login, internal panel with DP attached or hotplugged, delayed bounds, rollback, two scoped agent overrides and no overwrite OK')
