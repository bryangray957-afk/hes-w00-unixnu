// Times before the final display confirmation, in the serialized HES CPU presenter.
// No pixel, request, VM address or input event is stored.
struct HesFrameCost {
    uint64_t t[7];
    bool reused;
    void point(unsigned n){ t[n]=mach_absolute_time(); }
    void record(unsigned path,unsigned width,unsigned height,uint64_t stride) const {
        struct Window {
            uint64_t first,last,sum[7];
            unsigned path,w,h,stride,n,reused;
        };
        static Window w{};
        uint64_t end=mach_absolute_time(),now=0;
        if(!width || !height || width>16384 || height>16384 || !stride || stride>0xfffff)return;
        for(unsigned i=0;i<7;++i)if((i?t[i-1]:0)>t[i])return;
        if(end<t[6])return;
        absolutetime_to_nanoseconds(end,&now);
        if(now<w.last || now-w.last>500000000ull || path!=w.path ||
           width!=w.w || height!=w.h || stride!=w.stride || w.n>=4096){
            w={};
        }
        if(!w.n){
            w.first=now;w.w=width;w.h=height;w.stride=unsigned(stride);w.path=path;
        }
        w.last=now;
        for(unsigned i=0;i<7;++i)w.sum[i]+=(i==6?end:t[i+1])-t[i];
        ++w.n;
        if(reused)++w.reused;
        if(now-w.first<4000000000ull || w.n<8)return;
        unsigned us[7];
        for(unsigned i=0;i<7;++i){
            uint64_t ns=0;
            absolutetime_to_nanoseconds(w.sum[i],&ns);
            const uint64_t mean=ns/(uint64_t(w.n)*1000);
            if(mean>0xfffff){w={};return;}
            us[i]=unsigned(mean);
        }
        // Mapping, global GPU wait, source check, cache maintenance, private
        // slot acquisition, conversion, recheck and (async only) programming.
        char msg[96];
        const int len=snprintf(msg,sizeof(msg),"MARK DPU COST %x %x %x %x %x %x %x %x %x %x %x %x %x %x",
                 unsigned(w.first/1000000),unsigned(now/1000000),path,width,height,
                 w.stride,w.n,us[0],us[1],us[2],us[3],us[4],us[5],us[6]);
        // Preserve the old record if there isn't room for the optional
        // match count. At most 4096 matches fit in four hex digits.
        if(path==13 && len>0 && unsigned(len)+6<sizeof(msg))
            snprintf(msg+len,sizeof(msg)-unsigned(len)," v%x",w.reused);
        w={};
        if(len>0 && unsigned(len)<sizeof(msg))hes_record(msg);
    }
};
