// SPDX-License-Identifier: BSD-2-Clause-Patent
// Local owner only. Fixed-size validated requests. No raw QMI passthrough.
#include "HesRgbAbi.h"
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/conf.h>
#include <sys/errno.h>
#include <sys/fcntl.h>
#include <sys/kauth.h>
#include <sys/uio.h>
#include <miscfs/devfs/devfs.h>
static int allow(dev_t dev){
    return !minor(dev) && kauth_cred_getuid(kauth_cred_get())==501;
}
static int rgb_open(dev_t dev,int flags,int type,struct proc *p){
    return allow(dev)?0:EPERM;
}
static int rgb_close(dev_t dev,int flags,int type,struct proc *p){return 0;}
static int rgb_write(dev_t dev,struct uio *u,int flags){
    if(!allow(dev))return EPERM;
    if(uio_resid(u)==sizeof(HesFanControl)){
        HesFanControl fc={0};
        int rc=uiomove((caddr_t)&fc,sizeof fc,u);
        if(rc)return rc;
        if(!hes_fan_control_valid(&fc))return EINVAL;
        return hes_fan_set(fc.mode,fc.pct)?0:EBUSY;
    }
    HesRgbRequest r={0};
    if(uio_resid(u)!=sizeof r)return EINVAL;
    int rc=uiomove((caddr_t)&r,sizeof r,u);
    if(rc)return rc;
    if(!hes_rgb_valid(&r))return EINVAL;
    return hes_rgb_request(&r)?0:EBUSY;
}
static int rgb_read(dev_t dev,struct uio *u,int flags){
    HesRgbInfo status;
    if(!allow(dev))return EPERM;
    const unsigned legacy=__builtin_offsetof(HesRgbInfo,configReads);
    if(uio_resid(u)!=sizeof status && uio_resid(u)!=legacy)return EINVAL;
    const unsigned size=(unsigned)uio_resid(u);
    hes_rgb_get(&status);
    return uiomove((caddr_t)&status,size,u);
}
static const struct cdevsw rgb_ops={
    .d_open=rgb_open,.d_close=rgb_close,.d_read=rgb_read,.d_write=rgb_write,
    .d_ioctl=eno_ioctl,.d_stop=eno_stop,.d_reset=eno_reset,.d_ttys=NULL,.d_select=eno_select,
    .d_mmap=eno_mmap,.d_strategy=eno_strat,.d_reserved_1=eno_getc,.d_reserved_2=eno_putc,
    .d_type=0
};
int hes_rgb_register(void){
    static void *node;
    static int id=-1;
    if(node)return 1;
    if(id<0)id=cdevsw_add(-1,&rgb_ops);
    if(id>=0)node=devfs_make_node(makedev(id,0),DEVFS_CHAR,501,20,0600,"hesrgb");
    return node!=NULL;
}
