// Only the M6 disposable Data mount, while the system launch jobs are being
// staged. Do not change user preferences, client permissions or the AP list.
// The normal login helper runs first so that it can verify the same baseline.
static int hes_location_jobs_restore(const char *directory,uid_t owner){
    const char *name="disabled.plist",*draft=".hes-wlan-location.tmp";
    int dir=open(directory,O_RDONLY|O_DIRECTORY|O_NOFOLLOW_ANY|O_CLOEXEC);
    if(dir<0)return 0;
    struct stat st;
    int ok=0;
    if(fstat(dir,&st) || st.st_uid!=owner || (st.st_mode&0022) ||
       !hes_original(dir,name,owner,1514,HES_AGENT_BASE))goto out;
    int fd=openat(dir,draft,O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW_ANY|O_CLOEXEC,0600);
    if(fd<0)goto out;
    size_t n=0;
    while(n<sizeof hes_location_jobs){
        ssize_t wrote=write(fd,hes_location_jobs+n,sizeof hes_location_jobs-n);
        if(wrote==-1 && errno==EINTR)continue;
        if(wrote<=0)break;
        n+=(size_t)wrote;
    }
    ok=n==sizeof hes_location_jobs && !fchmod(fd,0644);
    if(close(fd))ok=0;
    if(ok)ok=hes_original(dir,name,owner,1514,HES_AGENT_BASE) && !renameat(dir,draft,dir,name);
    if(!ok)unlinkat(dir,draft,0);
out:
    close(dir);
    return ok;
}
