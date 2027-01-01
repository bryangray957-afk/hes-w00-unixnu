// Six ordered 9-bit values from a slow hardware CA update. These progress
// messages are sent asynchronously and cannot change display or GPU state.
if(value>=0x1000 && value<0x1c00){
    char name[17]={};
    proc_selfname(name,sizeof name);
    if(!isRenderServer(name,sizeof name))return kIOReturnUnsupported;
    static unsigned lock,owner,next=6,rows;
    static uint64_t bits;
    if(__atomic_exchange_n(&lock,1u,__ATOMIC_ACQUIRE))return kIOReturnUnsupported;
    const unsigned i=(value-0x1000)>>9,pid=unsigned(proc_selfpid());
    if(!i){next=0;owner=pid;bits=0;}
    bool ready=false;
    if(next==i && owner==pid){
        bits|=uint64_t(value&511u)<<(9*i);
        if(++next==6 && rows<4096){++rows;ready=true;}
    }else next=6;
    const uint64_t sample=bits;
    __atomic_store_n(&lock,0u,__ATOMIC_RELEASE);
    if(ready){
        uint64_t ns=0;
        absolutetime_to_nanoseconds(mach_absolute_time(),&ns);
        const uint64_t now=ns/125000;
        const auto age=(now-(sample>>36))&0x3ffffu;
        if(age<16000 && age<=now){
            char line[80];
            snprintf(line,sizeof line,"MARK DPU CA %llx %x %x %x %x",
                     (unsigned long long)(now-age),unsigned(sample>>27)&511,
                     unsigned(sample>>18)&511,unsigned(sample>>9)&511,unsigned(sample)&511);
            hes_record(line);
        }
    }
    return kIOReturnUnsupported;
}
