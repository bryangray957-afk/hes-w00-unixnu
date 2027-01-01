// Exact 5:4 box coverage. Each five-pixel strip becomes four pixels with
// weights 4:1, 3:2, 2:3, 1:4. Three 16-bit lanes never exceed 25*255.
template<bool Half>
static inline uint64_t hesColor54(const uint8_t *p,const uint8_t *lut){
    if(Half){
        uint64_t v;
        __builtin_memcpy(&v,p,8);
        unsigned r=v&65535,g=(v>>16)&65535,b=(v>>32)&65535;
        return (uint64_t(r<32768?lut[r]:0)<<32) |
               (uint64_t(g<32768?lut[g]:0)<<16) | (b<32768?lut[b]:0);
    }
    return (uint64_t(p[2])<<32)|(uint64_t(p[1])<<16)|p[0];
}
static inline uint32_t hesPack54(uint64_t v){
    return 0xff000000u | ((unsigned((v>>32)&65535)+12)/25<<16) |
           ((unsigned((v>>16)&65535)+12)/25<<8) | ((unsigned(v&65535)+12)/25);
}
template<bool Half>
static void hesRows54(volatile uint32_t *out,const uint8_t *src,uint64_t stride,const uint8_t *lut){
    constexpr unsigned bytes=Half?8:4;
    for(unsigned y=0;y<2304;++y){
        const unsigned k=(y&3)+1;
        const auto *row=src+stride*(y+y/4);
        for(unsigned x=0;x<1440;x+=4,row+=5*bytes){
            uint64_t prev=hesColor54<Half>(row,lut)*(5-k)+hesColor54<Half>(row+stride,lut)*k;
            for(unsigned i=1;i<=4;++i){
                const auto *p=row+i*bytes;
                uint64_t next=hesColor54<Half>(p,lut)*(5-k)+hesColor54<Half>(p+stride,lut)*k;
                *out++=hesPack54(prev*(5-i)+next*i);
                prev=next;
            }
        }
    }
}
static int hesArea54(volatile void *dst,uint64_t size,uint64_t pitch,uint32_t w,uint32_t h,
                     const void *src,uint64_t length,uint64_t stride,const uint32_t from[4],
                     const uint32_t to[4],int half,const uint8_t *lut,uint32_t bg){
    if(w!=1440 || h!=2304 || pitch!=5760 || !native_legacy_is_full_rect(from,1800,2880) ||
       !native_legacy_is_full_rect(to,1440,2304))
        return native_legacy_blit_scaled(dst,size,pitch,w,h,src,length,stride,from,to,half,lut,bg);
    if((half && !lut) || !native_legacy_scaled_layout(dst,size,pitch,w,h,src,length,stride,half?8:4,from,to))return 0;
    if(half)hesRows54<true>((volatile uint32_t *)dst,(const uint8_t *)src,stride,lut);
    else hesRows54<false>((volatile uint32_t *)dst,(const uint8_t *)src,stride,lut);
    return 1;
}
