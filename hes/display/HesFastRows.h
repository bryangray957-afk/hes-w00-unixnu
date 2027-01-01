// Integer-only conversion for the presenter's private, cached BGRA slot.
// Never write a GOP aperture with these stores. Source and slot are distinct.
static inline uint32_t hesPackedColor(uint64_t p,const uint8_t *table){
    const uint32_t r=table[p&65535],g=table[(p>>16)&65535],b=table[(p>>32)&65535];
    return 0xff000000u|(r<<16)|(g<<8)|b;
}
__attribute__((noinline,target("no-neon"))) static void hesPackedRow(const uint64_t *__restrict in,uint32_t *__restrict out,
                                const uint8_t *__restrict table){
    static_assert(1440%8==0);
    for(unsigned x=0;x<1440;x+=8){
        uint64_t group[8];
        __builtin_memcpy(group,in+x,sizeof(group));
        const uint64_t first=group[0];
        uint64_t diff=0;
        for(unsigned i=1;i<8;i++)diff|=group[i]^first;
        if(!diff){
            const uint32_t color=hesPackedColor(first,table);
            for(unsigned i=0;i<8;i++)out[x+i]=color;
        }else{
            for(unsigned i=0;i<8;i++)out[x+i]=hesPackedColor(group[i],table);
        }
    }
}
