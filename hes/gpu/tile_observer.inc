// Bounded statistics from the HES A840 packet emitter. No resource IDs,
// addresses or payload bytes. A broken sequence drops the entire sample.
if (value >= 0x5400 && value < 0x6800) {
    char name[17]={};
    proc_selfname(name,sizeof name);
    if (!isRenderServer(name,sizeof name)) return kIOReturnUnsupported;
    static unsigned lock, next, owner, rows, work[10];
    if (__atomic_exchange_n(&lock,1u,__ATOMIC_ACQUIRE)) return kIOReturnUnsupported;
    const unsigned i=(value-0x5400)>>9, pid=unsigned(proc_selfpid());
    if (!i) { next=0;owner=pid; }
    bool ready=false;
    unsigned sample[10];
    if (next==i && owner==pid) {
        work[next++]=value&511;
        if (next==10 && rows<4096) {
            ++rows;
            for (unsigned k=0;k<10;++k) sample[k]=work[k];
            ready=true;
        }
    } else next=10;
    __atomic_store_n(&lock,0u,__ATOMIC_RELEASE);
    if (ready) {
        uint64_t ns=0;
        absolutetime_to_nanoseconds(mach_absolute_time(),&ns);
        char line[96];
        snprintf(line,sizeof line,"MARK DPU WORK %x %x/%x %x/%x %x/%x %x/%x %x/%x",
                 unsigned(ns/1000000),sample[0],sample[1],sample[2],sample[3],sample[4],
                 sample[5],sample[6],sample[7],sample[8],sample[9]);
        hes_record(line);
    }
    return kIOReturnUnsupported;
}
