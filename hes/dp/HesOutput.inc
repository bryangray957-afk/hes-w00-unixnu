// SPDX-License-Identifier: BSD-2-Clause-Patent
    // One child per physical connector. The scanout worker calls this
    // outside the workloop gate, while previous swaps have been drained.
    // Reuse the child on a mode switch or replug, as in BaldurExternal.
    IOService *dpoChild=nullptr;
    uint64_t dpoPeriodNs=0;
    uint32_t dpoGeneration=0;
    bool publishDpContainer(const iceland_dp_link *l) {
        uint8_t e[512];
        const unsigned len=hes_dp_copy_edid(l->seq,e,sizeof(e));
        if(len<128 || len>sizeof(e) || len!=128*(unsigned(e[126])+1))return false;
        for(unsigned i=0;i<len;i+=128)if(!dpoEdidOk(e+i))return false;
        if(!setProperty("NativeDisplayEDID",e,len))return false;
        OSObject *created=nullptr;
        IOService *child=dpoChild;
        if(!child){
            OSReturn rc=OSKextLoadKextWithIdentifier("com.apple.iokit.IOGraphicsFamily");
            if(rc==kOSReturnSuccess || rc==kOSKextReturnStartStopError)
                created=OSMetaClass::allocClassWithName("IODisplay");
            child=OSDynamicCast(IOService,created);
            if(!child || !child->init()){
                OSSafeReleaseNULL(created);
                // The legacy framebuffer and its timing list work even
                // before the optional IOGraphics metadata child loads.
                hes_record("MARK DAILY DPHEAD 6 1 0 0");
                return true;
            }
            child->setName("HesExternalMonitor");
        }
        const bool ok=child->setProperty("IODisplayEDID",e,len) &&
            child->setProperty("DisplayVendorID",uint32_t(e[8]<<8|e[9]),32) &&
            child->setProperty("DisplayProductID",uint32_t(e[10]|e[11]<<8),32);
        if(created){
            if(ok && child->attach(this)){
                dpoChild=child; // keep our reference for the connector lifetime
                return true;
            }
            created->release();
            hes_record("MARK DAILY DPHEAD 6 1 1 0");
            return true;
        }
        return ok;
    }
    bool setDpRate(const iceland_dp_mode &m) {
        struct Period {uint64_t ns;unsigned Hz;} rate;
        const uint64_t ht=uint64_t(m.hdisplay)+m.hfp+m.hsync+m.hbp;
        const uint64_t vt=uint64_t(m.vdisplay)+m.vfp+m.vsync+m.vbp;
        if(!m.pclk_khz || !ht || !vt)return false;
        // Full timings avoid accumulating a 59.94/60 or 119.88/120 drift.
        rate.ns=(ht*vt*1000000ULL+m.pclk_khz/2u)/m.pclk_khz;
        rate.Hz=(m.vrefresh_mhz+500u)/1000u;
        auto act=[](OSObject *owner,void *arg,void *,void *,void *)->IOReturn {
            auto *self=static_cast<NativeLegacyDisplay *>(owner);
            const auto &r=*static_cast<Period *>(arg);
            self->vsyncHz=r.Hz;
            self->dpoPeriodNs=r.ns;
            nanoseconds_to_absolutetime(r.ns,&self->vsyncInterval);
            self->vsyncPllAnchor=0;
            self->vsyncNext=0;
            return kIOReturnSuccess;
        };
        IOWorkLoop *wl=getWorkLoop();
        return wl && wl->runAction(act,this,&rate)==kIOReturnSuccess;
    }
    IOReturn setDigitalOutMode(uint32_t colorID,uint32_t timingID) override {
        if(!dpPlugged || !dpoGeneration)return kIOReturnNotReady;
        if(colorID!=kDisplayColorID || timingID<kDpoTimingID ||
           timingID>=kDpoTimingID+dpoModes)return kIOReturnBadArgument;
        const uint32_t k=timingID-kDpoTimingID;
        // A request can be superseded before retraining. Only dpoPrep
        // publishes actual mode, dimensions and refresh to IOMFB.
        const int r=hes_dp_select_mode(dpoIndex[k],dpoGeneration);
        return r ? kIOReturnNotReady : kIOReturnSuccess;
    }
