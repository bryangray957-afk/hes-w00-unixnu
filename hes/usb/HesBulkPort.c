// SPDX-License-Identifier: BSD-2-Clause-Patent
// Fixed-length transactions only, initiated by the local desktop user.
// Never hold a lock or a pointer into a CB3 page across uiomove or sleep.
#include "HesBulkAbi.h"
#ifdef HES_BULK_REPLAY
#include "../tests/bulk-kernel.h"
#else
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/time.h>
#include <sys/conf.h>
#include <sys/errno.h>
#include <sys/fcntl.h>
#include <sys/kauth.h>
#include <sys/uio.h>
#include <sys/vnode.h>
#include <kern/locks.h>
#include <miscfs/devfs/devfs.h>
#include <string.h>
#endif

extern void hes_record(const char *);
static LCK_GRP_DECLARE(bulk_group, "hes.usb.pipe");
static LCK_MTX_DECLARE(bulk_lock, &bulk_group);
struct bulk_request {
    unsigned busy, ticket, claimed, done, complete, retiring;
    uint8_t data[HES_BULK_BLOCK];
};
static struct bulk_request slots[2];
static unsigned sequence, connection, handle, received, sent, errors;
static int opened;
uint64_t hes_bulk_now_ms(void){
    struct timespec ts;
    nanouptime(&ts);
    return (uint64_t)ts.tv_sec*1000+ts.tv_nsec/1000000;
}

// A stale handle remains stale even when a new host selects alt 1 before
// the sleeping reader wakes up. Neither cable changes nor stalls reopen it.
static unsigned serial(void){
    if(!++sequence)++sequence;
    return sequence;
}
static void report(unsigned stage,unsigned rx,unsigned tx,unsigned err){
    char line[96];
    snprintf(line,sizeof line,"MARK DAILY USBPIPE %u %u %u %u",stage,rx,tx,err);
    hes_record(line);
}
void hes_bulk_online(int on){
    lck_mtx_lock(&bulk_lock);
    unsigned rx=received,tx=sent,bad=errors;
    received=sent=errors=0;
    connection=on?serial():0;
    for(unsigned i=0;i<2;i++){
        // A new alternate setting is published only after the old
        // resources have ended, or a fresh controller session was armed.
        if(on)slots[i].retiring=0;
        if(slots[i].busy)wakeup(&slots[i]);
    }
    lck_mtx_unlock(&bulk_lock);
    report(on?1:2,rx,tx,bad);
}
static int pipe_open(dev_t dev,int flags,int type,struct proc *p){
    if(minor(dev) || kauth_cred_getuid(kauth_cred_get())!=501)return EPERM;
    lck_mtx_lock(&bulk_lock);
    int rc=opened || slots[0].busy || slots[1].busy ||
           slots[0].retiring || slots[1].retiring?EBUSY:!connection?ENXIO:0;
    if(!rc){opened=1;handle=connection;}
    lck_mtx_unlock(&bulk_lock);
    return rc;
}
static int pipe_close(dev_t dev,int flags,int type,struct proc *p){
    lck_mtx_lock(&bulk_lock);
    opened=0;handle=0;
    for(unsigned i=0;i<2;i++)if(slots[i].busy)wakeup(&slots[i]);
    lck_mtx_unlock(&bulk_lock);
    return 0;
}
static int valid(unsigned session){
    return session && opened && session==handle && session==connection;
}
static int pipe_io(struct uio *uio,int flags,unsigned dir){
    if(!uio_resid(uio))return 0;
    if(uio_resid(uio)!=HES_BULK_BLOCK)return EINVAL;
    if(flags&IO_NDELAY)return EWOULDBLOCK;
    struct bulk_request *r=&slots[dir];
    lck_mtx_lock(&bulk_lock);
    unsigned session=handle;
    if(!valid(session) || r->busy || r->retiring){
        int rc=valid(session)?EBUSY:ENXIO;
        lck_mtx_unlock(&bulk_lock);
        return rc;
    }
    r->busy=1;
    lck_mtx_unlock(&bulk_lock);

    int rc=dir?uiomove((caddr_t)r->data,HES_BULK_BLOCK,uio):0;
    lck_mtx_lock(&bulk_lock);
    if(!rc && !valid(session))rc=ENXIO;
    if(!rc){
        r->ticket=serial();
        wakeup(&connection);
        const uint64_t deadline=hes_bulk_now_ms()+30000;
        while(valid(session) && !r->done){
            const uint64_t now=hes_bulk_now_ms();
            if(now>=deadline){rc=EWOULDBLOCK;break;}
            const unsigned left=(unsigned)(deadline-now);
            struct timespec timeout={left/1000,(long)(left%1000)*1000000};
            rc=msleep(r,&bulk_lock,PZERO|PCATCH,"hesbulk",&timeout);
            if(rc)break;
        }
        // A completed DMA for this ticket remains valid if the host
        // returns to alt zero immediately after receiving the last ACK.
        if(r->done)rc=r->complete?0:EIO;
        else if(!valid(session))rc=ENXIO;
        else if(rc==EWOULDBLOCK)rc=ETIMEDOUT;
        // A write may already have copied user data. Never let BSD
        // silently turn a cancelled write into a successful short I/O.
        else if(dir && rc)rc=EIO;
    }
    // The devfs staging area and the TRB payload are separate. A caller
    // can leave immediately, but do not accept a replacement while the
    // role worker still has a live token for this connection.
    if(r->claimed && !r->done && session==connection)r->retiring=r->ticket;
    r->ticket=r->claimed=r->done=r->complete=0;
    if(rc)wakeup(&connection);
    lck_mtx_unlock(&bulk_lock);
    if(!rc && !dir)rc=uiomove((caddr_t)r->data,HES_BULK_BLOCK,uio);
    memset(r->data,0,sizeof r->data);
    lck_mtx_lock(&bulk_lock);
    r->busy=0;
    lck_mtx_unlock(&bulk_lock);
    return rc;
}
static int pipe_read(dev_t dev,struct uio *uio,int flags){return pipe_io(uio,flags,0);}
static int pipe_write(dev_t dev,struct uio *uio,int flags){return pipe_io(uio,flags,1);}

unsigned hes_bulk_claim(unsigned dir,uint8_t *bytes){
    if(dir>1 || !bytes)return 0;
    lck_mtx_lock(&bulk_lock);
    struct bulk_request *r=&slots[dir];
    unsigned id=valid(handle) && !r->claimed && !r->done?r->ticket:0;
    if(id){
        r->claimed=1;
        if(dir)memcpy(bytes,r->data,HES_BULK_BLOCK);
    }
    lck_mtx_unlock(&bulk_lock);
    return id;
}
// Sleep until a local read/write posts a new ticket, or the next
// controller check. The worker checks the queue under the same lock
// as the producer, so a new request cannot lose its first wakeup.
void hes_bulk_wait(unsigned fast){
    lck_mtx_lock(&bulk_lock);
    if(connection && !(valid(handle) &&
       ((slots[0].ticket && !slots[0].claimed) || (slots[1].ticket && !slots[1].claimed)))){
        struct timespec t={0,fast?80000:1000000};
        (void)msleep(&connection,&bulk_lock,PZERO,"hesbulkio",&t);
    }
    lck_mtx_unlock(&bulk_lock);
}
static int in_flight(struct bulk_request *r,unsigned token){
    return valid(handle) && token && r->ticket==token && r->claimed && !r->done;
}
int hes_bulk_current(unsigned dir,unsigned token){
    if(dir>1)return 0;
    lck_mtx_lock(&bulk_lock);
    int live=in_flight(&slots[dir],token);
    lck_mtx_unlock(&bulk_lock);
    return live;
}
void hes_bulk_finish(unsigned dir,unsigned token,const uint8_t *bytes,int ok){
    if(dir>1)return;
    lck_mtx_lock(&bulk_lock);
    struct bulk_request *r=&slots[dir];
    if(token && token==r->retiring)r->retiring=0;
    if(in_flight(r,token)){
        r->done=1;
        r->complete=ok && bytes;
        if(!r->complete)++errors;
        else if(dir)++sent;
        else{
            ++received;
            memcpy(r->data,bytes,HES_BULK_BLOCK);
        }
        wakeup(r);
    }else if(token && r->ticket==token && !r->done){
        // close() invalidated the handle, but the worker retired this
        // exact resource before its blocked caller reacquired bulk_lock.
        r->claimed=0;
    }
    lck_mtx_unlock(&bulk_lock);
}

#ifndef HES_BULK_REPLAY
static const struct cdevsw bulk_ops={
    .d_open=pipe_open,.d_close=pipe_close,.d_read=pipe_read,.d_write=pipe_write,
    .d_ioctl=eno_ioctl,.d_stop=eno_stop,.d_reset=eno_reset,.d_ttys=NULL,.d_select=eno_select,
    .d_mmap=eno_mmap,.d_strategy=eno_strat,.d_reserved_1=eno_getc,.d_reserved_2=eno_putc,
    .d_type=0
};
int hes_bulk_register(void){
    // Called by the sole device worker before RUN, never on a host cable.
    static int id=-1;
    static void *node;
    if(node)return 1;
    if(id<0)id=cdevsw_add(-1,&bulk_ops);
    if(id>=0)node=devfs_make_node(makedev(id,0),DEVFS_CHAR,501,20,0600,HES_BULK_NODE);
    report(node?0:3,0,0,0);
    return node!=NULL;
}
#endif
