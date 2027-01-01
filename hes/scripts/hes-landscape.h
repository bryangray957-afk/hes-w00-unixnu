// Guest-only. The mount helper installs a single Aqua login task, and
// returns immediately. Only the separately launched user process connects
// to WindowServer. No GPU worker, display timer, or touch filter is added.
#include <dlfcn.h>
#include <spawn.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/wait.h>

static void hes_land_report(const char *event,int code,int degrees,unsigned w,unsigned h){
    char line[90];
    int n=snprintf(line,sizeof line,"GPU PROBE HES %s rc=%d rot=%d wh=%ux%u",event,code,degrees,w,h);
    if(n>0 && n<(int)sizeof line)(void)write(STDERR_FILENO,line,(size_t)n);
}

typedef struct { double x,y,w,h; } HesDesktopBounds;
typedef struct {
    uint32_t (*main_display)(void);
    int (*active)(uint32_t,uint32_t *,uint32_t *);
    HesDesktopBounds (*bounds)(uint32_t);
    double (*rotation)(uint32_t);
    int (*set)(uint32_t,int);
    int (*pause)(useconds_t);
    uint32_t (*builtin)(uint32_t);
    uint32_t (*vendor)(uint32_t);
    uint32_t (*model)(uint32_t);
} HesDesktop;
static uint32_t hes_panel_id(const HesDesktop *api){
    // NativeLegacyDisplay publishes UNX product 0 (attributes) / 1 (EDID).
    // SkyLight may already have moved the menu bar to the DP display.
    uint32_t list[3]={0},n=0,internal=0,panel=0;
    if(api->active(3,list,&n) || !n || n>2)return 0;
    const uint32_t main=api->main_display();
    for(unsigned i=0;i<n;i++){
        uint32_t id=list[i];
        if(!id)return 0;
        if(api->builtin && api->builtin(id)){
            if(internal)return 0;
            internal=id;
        }
        uint32_t vendor=api->vendor?api->vendor(id):0;
        if(vendor==0x55d8 && api->model && api->model(id)<=1){
            if(panel)return 0;
            panel=id;
        }
        // Preserve single-panel startup on older builds without metadata.
        if(n==1 && id==main && !vendor && !internal)return id;
    }
    if(internal && panel && internal!=panel)return 0;
    return internal?internal:panel;
}
static int hes_desktop_read(const HesDesktop *api,uint32_t id,int *angle,unsigned *w,unsigned *h){
    if(!id || hes_panel_id(api)!=id)return 0;
    HesDesktopBounds rect=api->bounds(id);
    double deg=api->rotation(id);
    if(!(rect.w>=360 && rect.w<=2304 && rect.h>=360 && rect.h<=2304))return 0;
    if(deg!=0 && deg!=90 && deg!=180 && deg!=270 && deg!=-90)return 0;
    *w=(unsigned)rect.w;*h=(unsigned)rect.h;*angle=deg==-90?270:(int)deg;
    return 1;
}
static int hes_make_landscape(const HesDesktop *api){
    // The USB edge is at the right. CGDisplayRotation reports clockwise
    // physical rotation. Never apply another transform in the HID driver.
    int angle=0;unsigned w=0,h=0;
    uint32_t id=0;
    for(unsigned i=0;i<40;i++){
        id=hes_panel_id(api);
        if(hes_desktop_read(api,id,&angle,&w,&h))break;
        id=0;api->pause(250000);
    }
    if(!id || angle || w>=h || w*8!=h*5){
        hes_land_report("unchanged",id?0:-1,angle,w,h);
        return id && w>h?0:1;
    }
    const int rc=api->set(id,270);
    // A successful message alone does not establish the new desktop size.
    // Require a stable pair of samples. Never rotate a newly connected screen.
    unsigned ready=0;
    for(unsigned i=0;i<24;i++){
        api->pause(250000);
        if(!hes_desktop_read(api,id,&angle,&w,&h)){ready=0;continue;}
        if(angle==270 && w>h && h*8==w*5){
            if(++ready==2){hes_land_report("landscape",rc,angle,w,h);return 0;}
        }else ready=0;
        if(rc && i>=3 && !angle && w<h)break;
    }
    int back=0;
    if(hes_desktop_read(api,id,&angle,&w,&h) && (angle || w>h)){
        back=api->set(id,0);
        api->pause(500000);
        (void)hes_desktop_read(api,id,&angle,&w,&h);
    }
    hes_land_report("fallback",rc?rc:back,angle,w,h);
    return 1;
}
static int hes_agent_command(const char *verb,const char *target){
    char path[]="/bin/launchctl";
    char *args[]={path,(char *)verb,(char *)target,NULL};
    char *env[]={"PATH=/usr/bin:/bin:/usr/sbin:/sbin","LANG=C",NULL};
    pid_t pid;
    int rc=posix_spawn(&pid,path,NULL,NULL,args,env);
    if(rc)return rc;
    int status=0;
    while(waitpid(pid,&status,0)<0){if(errno!=EINTR)return -1;}
    return WIFEXITED(status)?WEXITSTATUS(status):-1;
}
static void hes_pause_agents(int (*run)(const char *,const char *)){
    // A2L6jG: disable returned success, but the existing mediaanalysisd
    // still accumulated 256 MiB of deferred writes after login. Remove
    // only a service whose override was accepted, never the GUI domain.
    const char *media="gui/501/com.apple.mediaanalysisd";
    const char *photos="gui/501/com.apple.photoanalysisd";
    int m=run("disable",media),p=run("disable",photos);
    hes_land_report("agents",m,p,0,0);
    // No --wait, retry, process signal or forced termination. Keep the
    // two results separate from the successful rotation and overrides.
    int stopped_m=m?-2:run("bootout",media);
    int stopped_p=p?-2:run("bootout",photos);
    hes_land_report("bootout",stopped_m,stopped_p,0,0);
}
static int hes_land_login(void){
    const char *home=getenv("HOME");
    if(getuid()!=501 || geteuid()!=501 || !home || strcmp(home,"/Users/hes"))return 1;
    alarm(35);
    void *cg=dlopen("/System/Library/Frameworks/CoreGraphics.framework/CoreGraphics",RTLD_NOW|RTLD_LOCAL);
    void *sl=dlopen("/System/Library/PrivateFrameworks/SkyLight.framework/SkyLight",RTLD_NOW|RTLD_LOCAL);
    if(!cg || !sl){hes_land_report("framework",-1,0,0,0);return 1;}
    HesDesktop api={dlsym(cg,"CGMainDisplayID"),dlsym(cg,"CGGetActiveDisplayList"),
                    dlsym(cg,"CGDisplayBounds"),dlsym(cg,"CGDisplayRotation"),
                    dlsym(sl,"SLSSetDisplayRotation"),usleep,
                    dlsym(cg,"CGDisplayIsBuiltin"),dlsym(cg,"CGDisplayVendorNumber"),
                    dlsym(cg,"CGDisplayModelNumber")};
    if(!api.main_display || !api.active || !api.bounds || !api.rotation || !api.set){
        hes_land_report("api",-1,0,0,0);return 1;
    }
    int result=hes_make_landscape(&api);
    hes_pause_agents(hes_agent_command);
    return result;
}
