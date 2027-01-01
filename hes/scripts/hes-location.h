// Only the M6 disposable Data mount, while the system launch jobs are being
// staged. Do not change user preferences, client permissions or the AP list.
// The normal login helper runs first so that it can verify the same baseline.
#include "hes-checked-install.h"
static int hes_location_jobs_restore(const char *directory,uid_t owner){
    const char *name="disabled.plist",*draft=".hes-wlan-location.tmp";
    int dir=open(directory,O_RDONLY|O_DIRECTORY|O_NOFOLLOW_ANY|O_CLOEXEC);
    if(dir<0)return 0;
    int ok=hes_checked_install(dir,name,draft,owner,0,0644,1514,HES_AGENT_BASE,
                               hes_location_jobs,sizeof hes_location_jobs);
    close(dir);
    return ok;
}
