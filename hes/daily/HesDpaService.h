// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "HesDpaAbi.h"
extern "C" bool hes_dpa_client(HesDpaRing *,unsigned);

// Only the entitled guest CoreAudio driver host can bind an output ring.
// The descriptor belongs to this connection. Close detaches the worker
// under its own gate before the descriptor can be released or replaced.
struct HesDpaEndpoint {
    IOLock *lock=nullptr;
    IOBufferMemoryDescriptor *mem=nullptr;
    HesDpaRing *ring=nullptr;
    bool bound=false;
    bool open(){
        lock=IOLockAlloc();
        if(!lock)return false;
        const auto flags=IOOptionBits(kIODirectionInOut)|IOOptionBits(kIOMemoryKernelUserShared);
        mem=IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task,flags,HesDpaBytes,HesDpaBlock);
        if(!mem || !(ring=static_cast<HesDpaRing *>(mem->getBytesNoCopy())))return false;
        memset(ring,0,HesDpaBytes);
        ring->magic=HesDpaMagic;
        bound=hes_dpa_client(ring,0);
        return bound;
    }
    IOReturn map(UInt32 type,IOOptionBits *opts,IOMemoryDescriptor **buffer){
        if(!lock || !opts || !buffer || type!=ShengAudioMemoryOutput)return kIOReturnBadArgument;
        IOLockLock(lock);
        const bool ok=bound;
        if(ok){
            mem->retain();
            *opts=0;
            *buffer=mem;
        }
        IOLockUnlock(lock);
        return ok?kIOReturnSuccess:kIOReturnNotOpen;
    }
    IOReturn request(UInt32 selector){
        if(!lock || (selector!=ShengAudioStartOutput && selector!=ShengAudioStopOutput))
            return kIOReturnUnsupported;
        IOLockLock(lock);
        const bool ok=bound && hes_dpa_client(ring,selector==ShengAudioStartOutput?2:1);
        IOLockUnlock(lock);
        return ok?kIOReturnSuccess:kIOReturnNotReady;
    }
    void close(){
        if(!lock)return;
        IOLockLock(lock);
        if(bound){
            hes_dpa_client(ring,3);
            bound=false;
        }
        IOLockUnlock(lock);
    }
    void release(){
        close();
        if(mem){mem->release();mem=nullptr;}
        if(lock){IOLockFree(lock);lock=nullptr;}
    }
};
