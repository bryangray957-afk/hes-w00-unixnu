// v28. All parts come from one render server, in order. Discard partial
// and stale records. A single recorder slot contains time and breakdown.
#ifdef HES_CA_POOL
constexpr unsigned caFirst=0x400,caCount=27;
// 0x6800..0x71ff follows WK31. Last word is inter-update CPU time. Keep all legacy event and error codes.
const bool poolSuffix=value>=0x6800 && value<0x7200;
#elif defined(HES_CA_READY)
constexpr unsigned caFirst=0x400,caCount=22;
#elif defined(HES_CA_TRAFFIC)
constexpr unsigned caFirst=0x800,caCount=20;
#else
constexpr unsigned caFirst=0x1000,caCount=16;
#endif
#ifdef HES_CA_POOL
if((value>=caFirst && value<0x3000) || poolSuffix){
#else
if(value>=caFirst && value<0x3000){
#endif
    char name[17]={};
    proc_selfname(name,sizeof name);
    if(!isRenderServer(name,sizeof name))return kIOReturnUnsupported;
    static unsigned lock,owner,next=caCount,rows;
    static uint16_t words[caCount];
    if(__atomic_exchange_n(&lock,1u,__ATOMIC_ACQUIRE))return kIOReturnUnsupported;
#ifdef HES_CA_POOL
    const unsigned i=poolSuffix?22+((value-0x6800)>>9):(value-caFirst)>>9;
#else
    const unsigned i=(value-caFirst)>>9;
#endif
    const unsigned pid=unsigned(proc_selfpid());
    if(!i){next=0;owner=pid;}
    bool ready=false;
    unsigned v[caCount]{};
    if(next==i && owner==pid){
        words[i]=uint16_t(value&511u);
        if(++next==caCount && rows<4096){
            ++rows;
            for(unsigned j=0;j<caCount;j++)v[j]=words[j];
            ready=true;
        }
    }else next=caCount;
    __atomic_store_n(&lock,0u,__ATOMIC_RELEASE);
    if(ready){
        uint64_t ns=0;
        absolutetime_to_nanoseconds(mach_absolute_time(),&ns);
        const uint64_t now=ns/125000;
        const auto age=(now-((v[5]<<9)|v[4]))&0x3ffffu;
        if(age<16000 && age<=now){
            char line[96];
#ifdef HES_CA_POOL
            // 24x9 bits in four 54-bit groups. Keep the entire packet
            // within one kernel event, even at saturation.
            const unsigned order[]={3,2,1,0,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25};
            uint64_t chunks[4]{};
            for(unsigned j=0;j<24;++j)
                chunks[j/6]|=uint64_t(v[order[j]])<<(9*(j%6));
            snprintf(line,sizeof line,"MARK DPU CA %llx p%llx.%llx.%llx.%llx g%x",
                (unsigned long long)(now-age),(unsigned long long)chunks[0],
                (unsigned long long)chunks[1],(unsigned long long)chunks[2],
                (unsigned long long)chunks[3],v[26]);
#else
            snprintf(line,sizeof line,"MARK DPU CA %llx %x %x %x %x %x %x %x %x %x %x %x %x %x %x",
                     (unsigned long long)(now-age),v[3],v[2],v[1],v[0],v[6],
                     v[7],v[8],v[9],v[10],v[11],v[12],v[13],v[14],v[15]);
#ifdef HES_CA_TRAFFIC
            auto extra=(uint64_t(v[19])<<27)|(v[18]<<18)|(v[17]<<9)|v[16];
            const unsigned offset=unsigned(strlen(line));
#ifdef HES_CA_READY
            extra|=(uint64_t(v[21])<<45)|(uint64_t(v[20])<<36);
            if(offset+17<=sizeof line)
                snprintf(line+offset,sizeof line-offset," t%llx",(unsigned long long)extra);
#else
            if(offset+12<=sizeof line)
                snprintf(line+offset,sizeof line-offset," w%llx",(unsigned long long)extra);
#endif
#endif
#endif
            hes_record(line);
        }
    }
    return kIOReturnUnsupported;
}
