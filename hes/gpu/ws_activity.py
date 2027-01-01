"""Instrument the HES copy of NativeAdrenoPublish, leaving the shared driver intact."""

def observe(src):
    def replace(old,new):
        nonlocal src
        if src.count(old)!=1:
            raise ValueError('HES compositor observation site changed: '+old.splitlines()[0])
        src=src.replace(old,new)

    # Classify once at open. Report only the connection owner's PID, so a
    # truncated client name is never mistaken for a particular wallpaper job.
    member='    char name_[20]{};'
    replace(member,member+'''
    bool hesGui_=false;
    unsigned hesSeen_=0;
    unsigned hesGuiCount_=0;''')
    owner='    pid_=proc_selfpid();'
    replace(owner,owner+'''
    hesGui_=!kernel && (!strncmp(name_,"Wallpaper",9) || !strcmp(name_,"Finder") ||
        !strcmp(name_,"Dock") || !strcmp(name_,"loginwindow") ||
        !strcmp(name_,"System Settings") || !strcmp(name_,"Calculator") ||
        !strcmp(name_,"Safari") || !strcmp(name_,"TextEdit") ||
        !strncmp(name_,"com.apple.WebKit",16) ||
        !strcmp(name_,"Notes") || !strcmp(name_,"Preview") || !strncmp(name_,"VTDecoderXPC",12));''')
    # Only the fixed init/error markers, never text, shader IDs or addresses.
    marker='        const uint32_t value=type&0xffff,slot=native_adreno_metal_diag.marks_total&15;'
    replace(marker,marker+'''
        if(value==0x6a00 || value==0x6a06 || value==0x6a09){
            // Per-process milestones from the ordinary drawable FIFO. Keep
            // the kernel log bounded even if clients open the service in a loop.
            static unsigned reported[3];
            auto *count=reported+(value==0x6a00?0:value==0x6a06?1:2);
            if(__atomic_load_n(count,__ATOMIC_RELAXED)<24 &&
               __atomic_fetch_add(count,1u,__ATOMIC_RELAXED)<24){
                char line[56];
                snprintf(line,sizeof line,"MARK DPU DRAWABLE %d %u",proc_selfpid(),1u<<(value&15));
                hes_record(line);
            }
            return kIOReturnUnsupported;
        }
        if(value==1 || value==2 || value==3 || value==5 || value==0x101 ||
           (value & 0xff00)==0x200 || (value & 0xff00)==0x6800 ||
           value==0x6900 || value==0x6906 || value==0x6909 || value==0x690b ||
           value==0x6b00 || value==0x6b01){
            char who[20]={};proc_selfname(who,sizeof who);
            if(isRenderServer(who,sizeof who)){
                hes_health_event(18,0,0,unsigned(value));
                char line[72];
                snprintf(line,sizeof line,"MARK WS METAL pid=%d step=%x",proc_selfpid(),unsigned(value));
                hes_record(line);
            }
        }''')
    # Mark discovery separately. A lookup is not proof the plugin loaded.
    lookup='        native_adreno_metal_diag.name_reads=native_adreno_metal_diag.name_reads+1;'
    replace(lookup,lookup+'''
        if(isRenderServer(native_adreno_metal_diag.name_reader,17))
            hes_health_event(23,0,0,unsigned(proc_selfpid()));''')
    # Snapshot the per-open result while serialized. Never re-use the shared
    # mount_fail array after unlocking; another application's open can race.
    open_end='    IOLockUnlock(g.lock);\n    if(core)delete core;\n    return ok;'
    replace(open_end,'''    const unsigned phase=ok?0:native_adreno_mount_fail[0];
    const unsigned rc=ok?0:native_adreno_mount_fail[1];
    const unsigned row=row_;
    IOLockUnlock(g.lock);
    if(server){
        hes_health_event(16,0,phase,rc);
        char line[88];
        snprintf(line,sizeof line,"MARK WS OPEN pid=%d step=%u rc=%x row=%u",pid_,phase,rc,row);
        hes_record(line);
    }else if(!kernel && !ok)hes_health_event(21,hes_health_image(name_),phase,rc);
    if(core)delete core;
    return ok;''')
    close_end='    if(mailbox)mailbox->release();\n    if(!status)terminate();'
    replace(close_end,'''    if(!kernel_ && isRenderServer(name_,sizeof name_)){
        hes_health_event(17,0,0,unsigned(status));
        char line[72];
        snprintf(line,sizeof line,"MARK WS CLOSE pid=%d rc=%x",pid_,unsigned(status));
        hes_record(line);
    }else if(!kernel_ && status)hes_health_event(22,hes_health_image(name_),0,unsigned(status));
'''+close_end)
    # Both mailbox and ordinary IOConnect submissions enter runCore.
    entry='    native_adreno_metal_diag.inflight=method+1;\n    native_adreno_metal_diag.inflight_since_calls=native_adreno_metal_diag.calls;'
    submit='const bool is_submit=(method==NativeAdrenoMethodSubmit || method==NativeAdrenoMethodSubmitManifest || method==NativeAdrenoMethodSubmitManifestFlex);'
    replace('        '+submit+'\n','')
    replace(entry,'    '+submit+'''
    const bool hesWS=!connection->kernel_ && isRenderServer(connection->name_,sizeof(connection->name_));
    if(hesWS){
        unsigned &hesSeen=connection->hesSeen_;
        if(__atomic_load_n(&hesSeen,__ATOMIC_RELAXED)!=3){
            unsigned old=__atomic_fetch_or(&hesSeen,is_submit?3u:1u,__ATOMIC_RELAXED);
            if(!(old&1))hes_record("MARK WS FIRST METHOD");
            if(is_submit && !(old&2))hes_record("MARK WS SUBMIT BEGIN");
        }
        if(is_submit)hesWSCount(0);
        if(method==NativeAdrenoMethodWaitFence)hesWSCount(3);
    }
'''+entry)
    locked='        const bool freeing=method==NativeAdrenoMethodBoFree;\n        lockTimed(lockWait);'
    replace(locked,locked+'\n        if(hesWS && is_submit)hesWSCount(1);')
    anchor='        unlockTimed(lockWait);\n        if(is_submit &&'
    replace(anchor,'''        unlockTimed(lockWait);
        if(hesWS && is_submit)hes_ws_submit_observed(unsigned(status));
        if(is_submit && !status && connection->hesGui_){
            unsigned n=__atomic_add_fetch(&connection->hesGuiCount_,1u,__ATOMIC_RELAXED);
            if(n==1 || n==128 || n==1024){
                uint64_t ns=0;
                absolutetime_to_nanoseconds(dispatched,&ns);
                char line[80];
                snprintf(line,sizeof(line),"MARK GUI gpu ms=%u pid=%d n=%u",
                         unsigned(ns/1000000),connection->pid_,n);
                hes_record(line);
            }
        }
        if(is_submit &&''')
    end='    native_adreno_metal_diag.last_status=uint32_t(status);\n    return status;'
    replace(end,'''    if(hesWS && is_submit)hesWSCount(2);
    if(hesWS && method==NativeAdrenoMethodWaitFence)hesWSCount(4);
'''+end)
    # Handoff bypasses runCore. Count the original call regardless of status.
    handoff='        return native_gop_handoff_call(method-NativeAdrenoHandoffBase,current_task(),input,input_size,output,output_size);'
    replace(handoff,'''    {
        const bool hesWS=!kernel_ && isRenderServer(name_,sizeof(name_));
        if(hesWS)hesWSCount(5);
        const IOReturn result=native_gop_handoff_call(method-NativeAdrenoHandoffBase,current_task(),input,input_size,output,output_size);
        if(hesWS)hesWSCount(6);
        return result;
    }''')
    # Aggregate occupancy, not a last-method code. A concurrent call cannot
    # clear another thread's activity. Imports have their own dispatch path.
    resource='    native_adreno_metal_diag.inflight=method+1;\n    native_adreno_metal_diag.inflight_since_calls=native_adreno_metal_diag.calls;'
    replace(resource,'''    HesWsResource hesResource(hesWS,method==NativeAdrenoMethodBoAlloc ? 0u :
        method==NativeAdrenoMethodBoFree ? 1u : method==NativeAdrenoMethodBoMap ? 2u : 4u);
'''+resource)
    imported='        NativeAdrenoAbiBoImport request{};'
    replace(imported,'''        HesWsResource hesImport(!kernel_ && isRenderServer(name_,sizeof(name_)),3u);
'''+imported)
    return '''extern "C" void hes_record(const char *);
extern "C" { unsigned hes_ws_resources[4]; }
extern "C" unsigned hes_health_image(const char *);
extern "C" void hes_health_event(unsigned,unsigned,unsigned,unsigned);
struct HesWsResource {
    unsigned index;
    HesWsResource(bool server,unsigned slot):index(server?slot:4u){
        if(index<4)__atomic_add_fetch(hes_ws_resources+index,1u,__ATOMIC_RELAXED);
    }
    ~HesWsResource(){
        if(index<4)__atomic_sub_fetch(hes_ws_resources+index,1u,__ATOMIC_RELAXED);
    }
};
extern "C" void hes_ws_submit_observed(unsigned);
extern "C" unsigned hes_ws_activity[7];
static inline void hesWSCount(unsigned i){
    __atomic_fetch_add(hes_ws_activity+i,1u,__ATOMIC_RELAXED);
}
'''+src
