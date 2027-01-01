// A name verified in a user-writable directory cannot authorize a replacing
// rename. Claim the entry in a private directory, validate what actually
// moved, and publish with EXCL. A concurrent replacement always wins. If it
// occupies the destination during rollback, keep the prior file intact.
#ifndef HES_CHECKED_INSTALL_H
#define HES_CHECKED_INSTALL_H
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

static int hes_checked_install(int dir,const char *name,const char *stage,
    uid_t owner,gid_t group,mode_t mode,off_t original_size,const char *digest,
    const unsigned char *data,size_t count){
    struct stat before,box,entry,old;
    int ok=0,claimed=0,created=0;
    if(!name || !stage || !data || !count ||
       fstat(dir,&entry) || !S_ISDIR(entry.st_mode) || entry.st_uid!=owner ||
       (entry.st_mode&0022) || !hes_original(dir,name,owner,original_size,digest) ||
       fstatat(dir,name,&before,AT_SYMLINK_NOFOLLOW) || !S_ISREG(before.st_mode) ||
       mkdirat(dir,stage,0700))return 0;
    int tmp=openat(dir,stage,O_RDONLY|O_DIRECTORY|O_NOFOLLOW_ANY|O_CLOEXEC);
    if(tmp<0)return 0;
    if(fstat(tmp,&box) || box.st_uid!=geteuid() || (box.st_mode&0777)!=0700 ||
       box.st_dev!=before.st_dev){close(tmp);return 0;}
    int fd=openat(tmp,"new",O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW_ANY|O_CLOEXEC,0600);
    if(fd<0)goto out;
    created=1;
    size_t at=0;
    while(at<count){
        ssize_t n=write(fd,data+at,count-at);
        if(n==-1 && errno==EINTR)continue;
        if(n<=0)break;
        at+=(size_t)n;
    }
    int ready=at==count && (owner==geteuid() || !fchown(fd,owner,group)) &&
              !fchmod(fd,mode);
    if(close(fd) || !ready)goto out;
    if(renameatx_np(dir,name,tmp,"old",RENAME_EXCL|RENAME_NOFOLLOW_ANY))goto out;
    claimed=1;
    if(fstatat(tmp,"old",&old,AT_SYMLINK_NOFOLLOW) ||
       old.st_dev!=before.st_dev || old.st_ino!=before.st_ino ||
       !hes_original(tmp,"old",owner,original_size,digest))goto out;
    if(renameatx_np(tmp,"new",dir,name,RENAME_EXCL|RENAME_NOFOLLOW_ANY))goto out;
    ok=1;
    created=claimed=0;
    (void)unlinkat(tmp,"old",0);
out:
    if(claimed)(void)renameatx_np(tmp,"old",dir,name,RENAME_EXCL|RENAME_NOFOLLOW_ANY);
    if(created)(void)unlinkat(tmp,"new",0);
    if(!fstatat(dir,stage,&entry,AT_SYMLINK_NOFOLLOW) &&
       box.st_dev==entry.st_dev && box.st_ino==entry.st_ino)
        (void)unlinkat(dir,stage,AT_REMOVEDIR);
    close(tmp);
    return ok;
}
#endif
