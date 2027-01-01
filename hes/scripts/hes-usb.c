// SPDX-License-Identifier: BSD-2-Clause-Patent
// Both machines choose their own path. There is no directory enumeration,
// remote filename, command channel, or background listener.
#include <sys/stat.h>
#include <sys/mount.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <zlib.h>
#include "../usb/HesBulkAbi.h"

#ifdef HES_USB_WINDOW
int hes_usb_window(void);
#endif
static volatile sig_atomic_t cancelled;
static int progress;
static void advance(uint64_t total,uint64_t copied){
    if(!progress)return;
    static uint64_t last;
    uint64_t now=clock_gettime_nsec_np(CLOCK_MONOTONIC);
    if(copied && copied<total && now-last<125000000)return;
    last=now;
    printf("HES %" PRIu64 " %" PRIu64 "\n",total,copied);
    fflush(stdout);
}
static void stop_signal(int signo){cancelled=signo;}
static int exact(int fd,int writing,uint8_t *p,size_t n){
    while(n && !cancelled){
        ssize_t k=writing?write(fd,p,n):read(fd,p,n);
        if(k<0 && errno==EINTR)continue;
        if(k<=0)return 0;
        p+=k;n-=(size_t)k;
    }
    return n==0;
}
#ifdef HES_USB_REPLAY
static int replay=-1;
static int connect_link(void){
    const char *fd=getenv("HES_TEST_FD");
    if(!fd || !*fd)return 0;
    char *end=NULL;
    errno=0;
    const long value=strtol(fd,&end,10);
    if(errno || *end || value<=2 || value>INT_MAX)return 0;
    replay=(int)value;
    return 1;
}
static void disconnect_link(void){if(replay>=0)close(replay);}
static int exchange_block(int send,void *p){return exact(replay,send,p,HES_BULK_BLOCK);}
#elif defined(HES_USB_GUEST)
static int pipe_fd=-1;
static int connect_link(void){
    for(unsigned i=0;i<450 && !cancelled;i++){
        int fd=open(HES_BULK_PATH,O_RDWR|O_CLOEXEC|O_NOFOLLOW);
        if(fd>=0){
            struct stat st;
            if(fstat(fd,&st) || !S_ISCHR(st.st_mode) || st.st_uid!=501 ||
               (st.st_mode&0777)!=0600){close(fd);return 0;}
            pipe_fd=fd;return 1;
        }
        if(errno!=ENXIO && errno!=ENOENT && errno!=EBUSY)return 0;
        usleep(100000);
    }
    return 0;
}
static void disconnect_link(void){if(pipe_fd>=0)close(pipe_fd);}
static int exchange_block(int send,void *block){
    ssize_t n=send?write(pipe_fd,block,HES_BULK_BLOCK):read(pipe_fd,block,HES_BULK_BLOCK);
    if(n<0)perror(HES_BULK_PATH);
    return n==HES_BULK_BLOCK;
}
#else
#include "hes-usb-host.h"
#endif

// HSB2 is a paired, authenticated channel. File contents remain plaintext.
// Use an independent pairing, never the credential that selects a boot mode.
// The receiver proves possession before learning the file size. HELLO proves
// the sender knows the fresh session key before a draft may be created.
#include <CommonCrypto/CommonHMAC.h>
#ifndef HES_USB_PAIR_BYTES
#error A private USB file-transfer pairing header is required
#endif
enum { HELLO=1, READY, DATA, COMMIT, RECEIPT, CHALLENGE=256, PROOF, TAG=32 };
typedef struct {
    uint32_t magic,type;
    uint64_t total,offset;
    uint32_t length,crc;
    uint8_t payload[HES_BULK_BLOCK-32-TAG],tag[TAG];
} Record;
_Static_assert(sizeof(Record)==HES_BULK_BLOCK,"wire size");
static Record block;
static const uint32_t magic=0x32425348;
static uint8_t session[TAG];
static void sign_record(uint8_t out[TAG]){
    CCHmac(kCCHmacAlgSHA256,session,sizeof session,&block,sizeof block-TAG,out);
}
static int verified(void){
    uint8_t mac[TAG];
    sign_record(mac);
    return !timingsafe_bcmp(mac,block.tag,TAG);
}
static void derive(const uint8_t a[TAG],const uint8_t b[TAG]){
    static const uint8_t key[]=HES_USB_PAIR_BYTES;
    _Static_assert(sizeof key==TAG,"pairing size");
    uint8_t context[8+TAG+TAG]="HESUSBv2";
    memcpy(context+8,a,TAG);memcpy(context+8+TAG,b,TAG);
    CCHmac(kCCHmacAlgSHA256,key,sizeof key,context,sizeof context,session);
}
static int authenticate(int sending){
    uint8_t a[TAG],b[TAG];
    if(sending){
        arc4random_buf(a,TAG);
        memset(&block,0,sizeof block);
        block.magic=magic;block.type=CHALLENGE;
        memcpy(block.payload,a,TAG);
        if(!exchange_block(1,&block) || !exchange_block(0,&block) ||
           block.magic!=magic || block.type!=PROOF)return 0;
        derive(a,block.payload);
        return verified();
    }
    if(!exchange_block(0,&block) || block.magic!=magic || block.type!=CHALLENGE)return 0;
    memcpy(a,block.payload,TAG);
    arc4random_buf(b,TAG);
    derive(a,b);
    memset(&block,0,sizeof block);
    block.magic=magic;block.type=PROOF;
    memcpy(block.payload,b,TAG);
    sign_record(block.tag);
    return exchange_block(1,&block);
}
static int send_frame(unsigned type,uint64_t total,uint64_t offset,uint32_t length,uint32_t crc){
    block.magic=magic;block.type=type;block.total=total;block.offset=offset;
    block.length=length;block.crc=crc;
    if(length<sizeof block.payload)memset(block.payload+length,0,sizeof block.payload-length);
    sign_record(block.tag);
    return !cancelled && exchange_block(1,&block);
}
static int receive_frame(unsigned type,uint64_t total,uint64_t offset,uint32_t length,uint32_t crc){
    return !cancelled && exchange_block(0,&block) && verified() && block.magic==magic &&
        block.type==type && (type==HELLO || block.total==total) && block.offset==offset &&
        block.length==length && (type==DATA || block.crc==crc);
}
static uint32_t amount(uint64_t left){
    return left>sizeof block.payload?(uint32_t)sizeof block.payload:(uint32_t)left;
}
static int send_file(int fd,uint64_t total){
    if(!send_frame(HELLO,total,0,0,0) || !receive_frame(READY,total,0,0,0))return 0;
    uint32_t crc=0;
    advance(total,0);
    for(uint64_t off=0;off<total;){
        uint32_t n=amount(total-off);
        if(!exact(fd,0,block.payload,n))return 0;
        crc=(uint32_t)crc32(crc,block.payload,n);
        if(!send_frame(DATA,total,off,n,crc))return 0;
        off+=n;
        advance(total,off);
    }
    struct stat info;
    return !fstat(fd,&info) && info.st_size==(off_t)total &&
        send_frame(COMMIT,total,total,0,crc) && receive_frame(RECEIPT,total,total,0,crc);
}
// GUI opt-in only. These are local names, never paths from the peer.
// Match a small set of common headers after validating the first record.
// A suffix is a convenience for Finder, not file type validation.
static const char *local_suffix(const uint8_t *p,size_t len){
    if(len>=16 && !memcmp(p+4,"ftyp",4)){
        const uint32_t atom=((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];
        if(atom<16 || atom>len || (atom&3))return NULL;
        if(!memcmp(p+8,"qt  ",4))return "mov";
        if(!memcmp(p+8,"mp42",4) || !memcmp(p+8,"mp41",4) || !memcmp(p+8,"isom",4) ||
           !memcmp(p+8,"iso2",4) || !memcmp(p+8,"avc1",4))return "mp4";
    }
    if(len>=8 && !memcmp(p,"\x89PNG\r\n\x1a\n",8))return "png";
    if(len>=4 && p[0]==255 && p[1]==216 && p[2]==255 && p[3]!=0)return "jpg";
    if(len>=8 && !memcmp(p,"%PDF-",5))return "pdf";
    // Other ZIP-based formats (office documents, for example) are
    // ambiguous. Only use ZIP when the user explicitly selects it.
    return NULL;
}
static int infer_type(const char *dest){
    const char *opt=getenv("HES_USB_AUTOTYPE");
    const char *base=strrchr(dest,'/');
    return progress && opt && !strcmp(opt,"1") && !strchr(base?base+1:dest,'.');
}
static int receive_file(const char *dest,uint64_t *size){
    if(!receive_frame(HELLO,0,0,0,0))return 0;
    uint64_t total=block.total;
    if(total>INT64_MAX)return 0;
    char draft[PATH_MAX],named[PATH_MAX];
    const char *suffix=NULL;
    const int infer=infer_type(dest);
    int len=snprintf(draft,sizeof draft,"%s.hes.XXXXXX",dest);
    if(len<=0 || len>=(int)sizeof draft)return 0;
    int fd=mkstemp(draft);
    if(fd<0){perror(dest);return 0;}
    uint32_t crc=0;
    struct statfs fs;
    int ok=!fstatfs(fd,&fs) && fs.f_bsize && total/fs.f_bsize<fs.f_bavail &&
           send_frame(READY,total,0,0,0);
    if(ok)advance(total,0);
    for(uint64_t off=0;ok && off<total;){
        uint32_t n=amount(total-off);
        ok=receive_frame(DATA,total,off,n,0);
        if(ok){
            crc=(uint32_t)crc32(crc,block.payload,n);
            ok=crc==block.crc && exact(fd,1,block.payload,n);
            if(ok && !off && infer)suffix=local_suffix(block.payload,n);
        }
        off+=n;
        if(ok)advance(total,off);
    }
    if(ok)ok=receive_frame(COMMIT,total,total,0,crc) && !fsync(fd);
    if(close(fd))ok=0;
    if(ok && suffix){
        const int length=snprintf(named,sizeof named,"%s.%s",dest,suffix);
        if(length<=0 || length>=(int)sizeof named)ok=0;
        else dest=named;
    }
    if(!ok || cancelled || renamex_np(draft,dest,RENAME_EXCL)){
        if(ok && !cancelled)perror(dest);
        unlink(draft);return 0;
    }
    if(suffix){printf("HES_TYPE %s\n",suffix);fflush(stdout);}
    *size=total;
    if(!send_frame(RECEIPT,total,total,0,crc))
        fprintf(stderr,"文件已保存，发送端可能没有收到确认。\n");
    return 1;
}
int main(int argc,char **argv){
#ifdef HES_USB_WINDOW
    if(argc==2 && !strcmp(argv[1],"--window"))return hes_usb_window();
#endif
    const char *notify=getenv("HES_USB_PROGRESS");
    progress=notify && !strcmp(notify,"1");
    if(argc!=3 || (strcmp(argv[1],"send") && strcmp(argv[1],"receive")) || !argv[2][0]){
        fprintf(stderr,"用法  hes-usb send 本地文件  或  hes-usb receive 本地新文件\n");return 2;
    }
    umask(077);
    struct sigaction action={.sa_handler=stop_signal};
    sigaction(SIGINT,&action,NULL);sigaction(SIGTERM,&action,NULL);
    sigaction(SIGHUP,&action,NULL);signal(SIGPIPE,SIG_IGN);
    int sending=!strcmp(argv[1],"send"),fd=-1;
    struct stat info;
    uint64_t total=0;
    if(sending){
        fd=open(argv[2],O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
        if(fd<0 || fstat(fd,&info) || !S_ISREG(info.st_mode) || info.st_size<0){
            fprintf(stderr,"只能发送可读的普通文件。\n");if(fd>=0)close(fd);return 2;
        }
        total=(uint64_t)info.st_size;
    }else if(!lstat(argv[2],&info) || errno!=ENOENT){
        fprintf(stderr,"请选择尚不存在的本地文件。\n");return 2;
    }
    fprintf(stderr,"请在另一台设备执行对应的%s命令。\n",sending?"接收":"发送");
    int ok=connect_link();
    if(ok && !(ok=authenticate(sending)))fprintf(stderr,"USB 文件传输配对验证失败，请确认两端来自同一套构建。\n");
    if(ok)ok=sending?send_file(fd,total):receive_file(argv[2],&total);
    memset_s(session,sizeof session,0,sizeof session);
    disconnect_link();
    if(fd>=0)close(fd);
    if(!ok){fprintf(stderr,"传输未确认，请检查数据线及两端命令。\n");return 1;}
    if(!progress)printf("%s完成，%" PRIu64 " 字节，设备认证和 CRC32 校验通过。\n",sending?"发送":"接收",total);
    return 0;
}
