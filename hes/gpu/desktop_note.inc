// The WK31 pool build sends one complete note on the existing connection.
// No addresses, pointer chasing, dynamic storage or per-word service opens.
if(note.kind==0x48455331u){
    static_assert(NativeAdrenoNoteWords==30);
    char caller[20]={};
    proc_selfname(caller,sizeof caller);
    if(kernel_ || !isRenderServer(name_,sizeof name_) ||
       !isRenderServer(caller,sizeof caller))return kIOReturnUnsupported;
    const bool views=note.count==30;
    const bool timed=note.count==29 || views;
    if(!timed && (note.count<20 || note.count>22))return kIOReturnBadArgument;
    unsigned values[60]{};
    for(unsigned i=0;i<note.count;++i){
        const unsigned v=note.words[i];
        if(v&0xfe00fe00u)return kIOReturnBadArgument;
        values[i*2]=v&511;
        values[i*2+1]=v>>16;
    }
    // Four or six 32-bit counters in otherwise unused CA slots. Accept only on
    // full-length work-only packets. Reject noncanonical high digits.
    const bool rebind=views && values[39]==45;
    const bool ubwc=rebind || (views && values[39]==29);
    if(ubwc){
        const unsigned digits=rebind?24u:16u;
        for(unsigned i=3;i<digits;i+=4)if(values[i]>31)return kIOReturnBadArgument;
        for(unsigned i=digits;i<29;++i)if(values[i])return kIOReturnBadArgument;
    }
    const unsigned flags=ubwc?13:values[39];
    const bool routed=views && (flags==13 || flags==15);
    const bool compact=routed || (views && (flags==5 || flags==7));
    if(compact && !(flags&2)){
        for(unsigned i=44;i<59;++i)if(values[i])return kIOReturnBadArgument;
    }
    if(!compact && (!flags || flags>3 || (timed ? (!(flags&2) || values[views?59:57]) :
       (note.count>20 && !(flags&1)))))return kIOReturnBadArgument;
    static unsigned rows;
    if(__atomic_load_n(&rows,__ATOMIC_RELAXED)>=8192 ||
       __atomic_fetch_add(&rows,1u,__ATOMIC_RELAXED)>=8192)return kIOReturnSuccess;
    uint64_t ns=0;
    absolutetime_to_nanoseconds(mach_absolute_time(),&ns);
    char line[96];
    if(flags&1){
        auto *v=values+29;
        const int n=snprintf(line,sizeof line,"MARK DPU WK31 %x %x/%x %x/%x %x/%x %x/%x %x/%x",
                 unsigned(ns/1000000),v[0],v[1],v[2],v[3],v[4],v[5],v[6],v[7],v[8],v[9]);
        if(note.count>=21 && n>0 && unsigned(n)<sizeof(line)){
            if(compact)
                snprintf(line+n,sizeof(line)-unsigned(n)," l%x/%x %c%x/%x c%x",
                    values[40],values[41],routed?'r':'j',values[42],values[43],values[59]);
            else if(note.count>=22)
                snprintf(line+n,sizeof(line)-unsigned(n)," l%x/%x j%x/%x",
                    values[40],values[41],values[42],values[43]);
            else
                snprintf(line+n,sizeof(line)-unsigned(n)," l%x/%x",values[40],values[41]);
        }
        hes_record(line);
        if(ubwc){
            auto count=[&](unsigned i){
                const auto *p=values+4*i;
                return p[0]|(p[1]<<9)|(p[2]<<18)|(p[3]<<27);
            };
            if(rebind)
                snprintf(line,sizeof line,"MARK DPU UBWC %x %x/%x/%x/%x/%x/%x",
                         unsigned(ns/1000000),count(0),count(1),count(2),count(3),count(4),count(5));
            else snprintf(line,sizeof line,"MARK DPU UBWC %x %x/%x/%x/%x",
                     unsigned(ns/1000000),count(0),count(1),count(2),count(3));
            hes_record(line);
        }
    }
    if(flags&2){
        const uint64_t now=ns/125000;
        const auto *v=values;
        const auto age=(now-((v[5]<<9)|v[4]))&0x3ffffu;
        if(age<16000 && age<=now){
            if(timed){
                // Two 9-bit measurements per three characters. Even a full
                // 64-bit uptime and every field saturated fit in one marker.
                static constexpr char alphabet[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
                const unsigned fields[]={3,2,1,0,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,
                                         22,23,24,25,26,27,28,44,45,46,47,48,49,50,51,52,53,54,55,56,57,58};
                const int n=snprintf(line,sizeof line,"MARK DPU CA %llx %c",(unsigned long long)(now-age),views?'r':'q');
                const unsigned pairs=views?21:20;
                if(n>0 && unsigned(n)+3*pairs<sizeof line){
                    for(unsigned j=0;j<pairs;++j){
                        const auto pair=v[fields[j*2]]|(v[fields[j*2+1]]<<9);
                        for(unsigned k=0;k<3;++k)line[n+j*3+k]=alphabet[(pair>>(k*6))&63];
                    }
                    line[n+3*pairs]=0;
                    hes_record(line);
                }
                return kIOReturnSuccess;
            }
            const unsigned order[]={3,2,1,0,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25};
            uint64_t chunks[4]{};
            for(unsigned j=0;j<24;++j)
                chunks[j/6]|=uint64_t(v[order[j]])<<(9*(j%6));
            const unsigned extra=v[26]|(v[27]<<9)|(v[28]<<18);
            const int len=snprintf(line,sizeof line,"MARK DPU CA %llx p%llx.%llx.%llx.%llx a%x",
                (unsigned long long)(now-age),(unsigned long long)chunks[0],
                (unsigned long long)chunks[1],(unsigned long long)chunks[2],
                (unsigned long long)chunks[3],extra);
            if(len>0 && unsigned(len)<sizeof line)hes_record(line);
        }
    }
    return kIOReturnSuccess;
}
