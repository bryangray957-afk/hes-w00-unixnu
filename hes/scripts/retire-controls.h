// Only the older M6 seed has this app. The original external image is
// immutable. Remove exactly its three packaged files from the RAM copy,
// before login. No traversal through symlinks, no shell, no recursive rm.
#include <CommonCrypto/CommonDigest.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <string.h>
#include <dirent.h>
#include <errno.h>

static int hes_dir(int parent,const char *name,uid_t owner,int expected) {
    int fd=openat(parent,name,O_RDONLY|O_DIRECTORY|O_NOFOLLOW_ANY|O_CLOEXEC);
    if(fd<0)return -1;
    struct stat st;
    if(fstat(fd,&st) || st.st_uid!=owner || (st.st_mode&0022)) {close(fd);return -1;}
    int copy=dup(fd);
    DIR *d=copy<0?NULL:fdopendir(copy);
    if(!d){if(copy>=0)close(copy);close(fd);return -1;}
    int count=0;
    errno=0;
    for(struct dirent *e;(e=readdir(d));)
        if(strcmp(e->d_name,".") && strcmp(e->d_name,".."))++count;
    int ok=!errno && count==expected;
    closedir(d);
    if(!ok){close(fd);return -1;}
    return fd;
}
static int hes_original(int parent,const char *name,uid_t owner,off_t size,const char *digest){
    int fd=openat(parent,name,O_RDONLY|O_NONBLOCK|O_NOFOLLOW_ANY|O_CLOEXEC);
    if(fd<0)return 0;
    struct stat st;
    int ok=!fstat(fd,&st) && S_ISREG(st.st_mode) && st.st_uid==owner &&
           !(st.st_mode&0022) && st.st_nlink==1 && st.st_size==size;
    CC_SHA256_CTX c;
    unsigned char buf[4096],got[CC_SHA256_DIGEST_LENGTH];
    if(ok)ok=CC_SHA256_Init(&c);
    while(ok && size){
        ssize_t n=read(fd,buf,size>(off_t)sizeof buf?sizeof buf:(size_t)size);
        if(n<=0){ok=0;break;}
        ok=CC_SHA256_Update(&c,buf,(CC_LONG)n);
        size-=n;
    }
    close(fd);
    if(!ok || !CC_SHA256_Final(got,&c))return 0;
    const char hex[]="0123456789abcdef";
    for(unsigned i=0;i<sizeof got;i++)
        if(digest[i*2]!=hex[got[i]>>4] || digest[i*2+1]!=hex[got[i]&15])return 0;
    return 1;
}
static int hes_retire_controls(const char *desktop,uid_t owner){
    int desk=open(desktop,O_RDONLY|O_DIRECTORY|O_NOFOLLOW_ANY|O_CLOEXEC);
    if(desk<0)return 0;
    const char *name="平板控制.app";
    int app=hes_dir(desk,name,owner,1);
    int contents=app<0?-1:hes_dir(app,"Contents",owner,3);
    int mac=contents<0?-1:hes_dir(contents,"MacOS",owner,1);
    int sig=contents<0?-1:hes_dir(contents,"_CodeSignature",owner,1);
    int removed=mac>=0 && sig>=0 &&
        hes_original(mac,"HesControls",owner,76016,"1870a0203a55b98d2055f9552d89430eeda578682948ad7f49fefd8498510ec5") &&
        hes_original(contents,"Info.plist",owner,826,"4e797757b7558608963e903b80bec6ba7a5d1e154dfbb4ace9b05bf21c4c2476") &&
        hes_original(sig,"CodeResources",owner,2200,"6686de10a28a2fe11b36cbb86dcbacc827cfc4ea116b4dabf1845e5aee629e9b") &&
        !unlinkat(mac,"HesControls",0) && !unlinkat(sig,"CodeResources",0) &&
        !unlinkat(contents,"Info.plist",0) && !unlinkat(contents,"MacOS",AT_REMOVEDIR) &&
        !unlinkat(contents,"_CodeSignature",AT_REMOVEDIR) &&
        !unlinkat(app,"Contents",AT_REMOVEDIR) && !unlinkat(desk,name,AT_REMOVEDIR);
    if(sig>=0)close(sig);
    if(mac>=0)close(mac);
    if(contents>=0)close(contents);
    if(app>=0)close(app);
    close(desk);
    return removed;
}
