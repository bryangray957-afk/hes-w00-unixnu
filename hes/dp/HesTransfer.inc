// SPDX-License-Identifier: BSD-2-Clause-Patent
// Called on this output's work loop. The backing descriptor is dedicated
// to blank frames. A real frame goes from its IOSurface to DMA2/3.
    void kickOnce() {
        if(!dpPlugged || !logicalPM || !bootMapping || !latchTimer || !fenceTimer ||
           transferred || dpoLatchReq)return;
        const auto *request=pendingSwapRequest();
        if(!request || !isValidated(request) || presentNotDue(request))return;
        OSObject *surface=nullptr;
        memcpy(&surface,reinterpret_cast<const unsigned char *>(request)+kRequestSurfaces,sizeof(surface));
        int slot=-1;
        bool fp16=false;
        if(surface){
            if(!surface->metaCast("IOSurface")){finishTransfer(request,true);return;}
            IOMemoryDescriptor *memory=native_legacy_surface_descriptor(surface);
            uint32_t w=0,h=0;getDisplayDimensions(&w,&h);
            const uint64_t pitch=native_legacy_surface_stride(surface);
            const auto fmt=native_legacy_surface_format(surface);
            const auto planes=native_legacy_surface_planes(surface);
            fp16=nativeHalf(fmt,planes);
            if(!memory || !w || !h || (!fp16 && !nativeBgra(fmt,planes)) ||
               native_legacy_surface_width(surface)<w || native_legacy_surface_height(surface)<h ||
               pitch>65535 || pitch<w*(fp16?8u:4u) || (pitch&3) ||
               pitch*h>native_legacy_surface_allocation(surface) || pitch*h>memory->getLength()){
                finishTransfer(request,true);return;
            }
            slot=dpoDirectSlot(surface,memory,pitch*h,uint32_t(pitch));
            if(slot>=0){
                const auto &p=dpoSlots[slot].producer;
                DirectSlot input{};
                input.physical=p.first;input.midPhysical=p.middle;input.lastPhysical=p.last;
                if(!gpuWrote(request,p.valid()?&input:nullptr,&pendingE1)){
                    transferred=true;
                    return;
                }
            }
        }
        if(dpoWaits<2){
            const unsigned wait=hes_dp_schedule(false);
            if(wait){
                ++dpoWaits;
                transferred=true;
                fenceTimer->setTimeoutUS(wait);
                return;
            }
        }
        dpoWaits=0;
        if((surface && slot<0) ||
           !hes_dp_direct_flip(surface?dpoSlots[slot].iova:0u,surface?dpoSlots[slot].stride:0u,fp16)){
            if(!dpoRej++)hes_record("MARK DAILY DPHEAD 4 0 0 0");
            // An unexpected buffer must not be scanned with a stale page
            // table, nor should it hold up all subsequent valid frames.
            finishTransfer(request,true);
            return;
        }
        ++dpoSwaps;
        dpoDirectActive=surface!=nullptr;
        transferred=true;
        dpoPendingSlot=slot;
        dpoLatchReq=request;
        dpoLatchStart=mach_absolute_time();
        latchTimer->setTimeoutUS(hes_dp_schedule(true));
    }
