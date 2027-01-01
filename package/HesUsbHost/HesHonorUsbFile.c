/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/proc.h>
#include <sys/vnode.h>
#include <sys/uio.h>
#include <sys/fcntl.h>
#include <sys/errno.h>
/* Fixed read-only addon input, never a path supplied by a caller. */
int hes_honor_usb_read_tuning(void *out,unsigned bytes)
{
    if(!out || bytes!=672U)return EINVAL;
    vfs_context_t ctx=vfs_context_current();
    vnode_t node=NULL;
    int error=vnode_open("/private/var/ngpu/firmware/usb-qmp.bin",FREAD|O_NOFOLLOW,0,0,&node,ctx);
    if(error)return error;
    struct vnode_attr va;
    VATTR_INIT(&va);VATTR_WANTED(&va,va_data_size);
    error=vnode_getattr(node,&va,ctx);
    if(!error && (!vnode_isreg(node) || va.va_data_size!=bytes))error=EINVAL;
    if(!error){
        int resid=0;
        error=vn_rdwr(UIO_READ,node,out,(int)bytes,0,UIO_SYSSPACE,0,
                      vfs_context_ucred(ctx),&resid,vfs_context_proc(ctx));
        if(!error && resid)error=EIO;
    }
    const int closed=vnode_close(node,FREAD,ctx);
    return error?error:closed;
}
