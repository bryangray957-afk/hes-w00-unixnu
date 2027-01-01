// Runs in the APFS helper before user login. Never overwrite a policy
// already created by launchd. This function only writes the user domain.
// The separate HES location restore runs afterwards on temporary Data.
#include <stdio.h>
static int hes_install_once(const char *directory,uid_t owner,const char *name,const char *tmp,
                            const unsigned char *data,size_t length,int require_policy){
    int dir=open(directory,O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW_ANY);
    if(dir<0)return 0;
    struct stat st;
    int ok=0;
    if(fstat(dir,&st) || st.st_uid!=owner || (st.st_mode&0022) ||
       (require_policy && !hes_original(dir,"disabled.plist",owner,1514,HES_AGENT_BASE)) ||
       !fstatat(dir,name,&st,AT_SYMLINK_NOFOLLOW) || errno!=ENOENT)goto out;
    int fd=openat(dir,tmp,O_WRONLY|O_EXCL|O_CREAT|O_CLOEXEC|O_NOFOLLOW_ANY,0600);
    if(fd<0)goto out;
    size_t at=0;
    while(at<length){
        ssize_t n=write(fd,data+at,length-at);
        if(n<0 && errno==EINTR)continue;
        if(n<=0)break;
        at+=(size_t)n;
    }
    ok=at==length && !fchmod(fd,0644);
#ifdef HES_AVC_CHART
    if(ok && owner==501 && data==hes_avc_chart && length==sizeof hes_avc_chart)
        ok=!fchown(fd,501,20) && !fchmod(fd,0600);
#endif
#ifdef HES_POWER_READER
    if(ok && owner==501 && data==hes_power_reader && length==sizeof hes_power_reader)
        ok=!fchown(fd,501,20) && !fchmod(fd,0700);
#endif
#ifdef HES_LIGHTING
    if(ok && owner==501 && ((data==hes_lighting && length==sizeof hes_lighting) ||
        (data==hes_bluetooth && length==sizeof hes_bluetooth) ||
#ifdef HES_GUEST_REFRESH
        (data==hes_refresh && length==sizeof hes_refresh) ||
#endif
        (data==hes_device && length==sizeof hes_device) ||
        (data==hes_devices && length==sizeof hes_devices) ||
        (data==hes_transfer && length==sizeof hes_transfer)))
        ok=!fchown(fd,501,20) && !fchmod(fd,0700);
#endif
    if(close(fd))ok=0;
    if(ok)ok=!renameatx_np(dir,tmp,dir,name,RENAME_EXCL);
    if(!ok)unlinkat(dir,tmp,0);
out:
    close(dir);
    return ok;
}
static int hes_user_idle(const char *directory,uid_t owner){
    return hes_install_once(directory,owner,"disabled.501.plist",".hes-501.tmp",
                            hes_agent_plist,sizeof hes_agent_plist,1);
}
