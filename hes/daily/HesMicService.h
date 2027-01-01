// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <kern/task.h>
#include "HesMicAbi.h"
extern "C" bool hes_mic_available(void);
extern "C" bool hes_mic_request(IOBufferMemoryDescriptor *,bool);

// The guest Apple driver host has this signed entitlement. A matching
// process name, uid, or access to the playback connection is insufficient.
static bool hesInputHost(task_t task) {
    if(!task || task!=current_task() || task==kernel_task || !task_get_platform_binary(task))return false;
    OSObject *value=IOUserClient::copyClientEntitlement(task,"com.apple.private.audio.driver-host");
    const bool ok=value==kOSBooleanTrue;
    if(value)value->release();
    return ok;
}

struct HesInputEndpoint {
    IOLock *lock=nullptr;
    IOBufferMemoryDescriptor *mem=nullptr;
    bool closed=false;
    bool open() {
        if(!hes_mic_available() || !(lock=IOLockAlloc()))return false;
        const IOOptionBits opts=IOOptionBits(kIODirectionInOut)|IOOptionBits(kIOMemoryKernelUserShared);
        mem=IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task,opts,HesMicBytes,HesMicBlock);
        if(!mem || !mem->getBytesNoCopy())return false;
        auto *r=static_cast<HesMicRing *>(mem->getBytesNoCopy());
        memset(r,0,HesMicBytes);
        r->magic=HesMicMagic;
        return true;
    }
    IOReturn map(UInt32 type,IOOptionBits *opts,IOMemoryDescriptor **buffer) {
        if(!lock || type!=ShengAudioMemoryInput || !opts || !buffer)return kIOReturnBadArgument;
        IOLockLock(lock);
        const bool ok=!closed && mem;
        if(ok){
            mem->retain();
            *opts=kIOMapReadOnly;
            *buffer=mem;
        }
        IOLockUnlock(lock);
        return ok?kIOReturnSuccess:kIOReturnNotOpen;
    }
    IOReturn request(uint32_t selector) {
        if(!lock || (selector!=ShengAudioStartInput && selector!=ShengAudioStopInput))
            return kIOReturnUnsupported;
        IOLockLock(lock);
        bool ok=!closed && mem && hes_mic_request(mem,selector==ShengAudioStartInput);
        IOLockUnlock(lock);
        return ok?kIOReturnSuccess:kIOReturnNotReady;
    }
    void close() {
        if(!lock)return;
        IOLockLock(lock);
        if(!closed && mem)(void)hes_mic_request(mem,false);
        closed=true;
        IOLockUnlock(lock);
    }
    void release() {
        close();
        if(mem){mem->release();mem=nullptr;}
        if(lock){IOLockFree(lock);lock=nullptr;}
    }
};
