// The boot helper runs before login on the temporary Data volume. Replace
// only the exact M6 defaults. Leave user preferences and the UFS seed alone.
#include <stdio.h>

static int hes_menu_defaults(const char *directory){
    const char *name="com.apple.controlcenter.plist";
    const char *stage=".hes-controlcenter.tmp";
    int dir=open(directory,O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW_ANY);
    if(dir<0)return 0;
    int ok=0;
    struct stat st;
    if(fstat(dir,&st) || st.st_uid!=501 || (st.st_mode&0022) ||
       !hes_original(dir,name,501,HES_MENU_ORIGINAL_BYTES,HES_MENU_ORIGINAL_SHA))goto done;
    int fd=openat(dir,stage,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC|O_NOFOLLOW_ANY,0600);
    if(fd<0)goto done;
    size_t at=0;
    while(at<sizeof hes_menu_plist){
        ssize_t n=write(fd,hes_menu_plist+at,sizeof hes_menu_plist-at);
        if(n<0 && errno==EINTR)continue;
        if(n<=0)break;
        at+=(size_t)n;
    }
    ok=at==sizeof hes_menu_plist && !fchown(fd,501,20) && !fchmod(fd,0600);
    if(close(fd))ok=0;
    if(ok)ok=hes_original(dir,name,501,HES_MENU_ORIGINAL_BYTES,HES_MENU_ORIGINAL_SHA) &&
             !renameat(dir,stage,dir,name);
    if(!ok)unlinkat(dir,stage,0);
done:
    close(dir);
    return ok;
}
