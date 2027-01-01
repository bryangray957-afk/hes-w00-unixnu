// NativeRamBlock::start, before reading the seed index. Keep the bootloader's
// range untouched. Its original length is used when releasing loader pages.
  if (!packedInput) return false;
  auto ticks=[](){
      uint64_t t;
      __asm__ volatile("isb\n\tmrs %0, cntvct_el0" : "=r"(t) :: "memory");
      return t;
  };
  const uint64_t extBegin=ticks();
  const uint64_t loaderBytes=bytes;
  bytes=hesext::length(memory,loaderBytes);
  if (!bytes) return false;
  struct Scratch {
    size_t size;
    uint8_t *data;
    ~Scratch(){if(data)IOFree(data,size);}
  } scratch{size_t((bytes+4095)&~4095ULL),nullptr};
  scratch.data=static_cast<uint8_t *>(IOMalloc(scratch.size));
  const uint64_t extRead=ticks();
  uint64_t extHash=extRead,extFirst=0;
  const unsigned extPages=hesReadLimit();
  unsigned extCommands=0;
  if (!hesext::load(memory,loaderBytes,scratch.data,scratch.size,
       [&](uint64_t block,unsigned count,uint8_t *dst){
          bool ok=hesReadExternal(block,count,dst);
          ++extCommands;
          if(block==hesext::start)extFirst=ticks()-extRead;
          return ok;
       },
       [&](const uint8_t *p,uint64_t n,uint8_t *digest){
          extHash=ticks();
          SHA256_CTX c; SHA256_Init(&c); SHA256_Update(&c,p,n); SHA256_Final(digest,&c);
       },extPages)) {
    hes_record("MARK EXT seed unavailable");
    return false;
  }
  char timing[112];
  snprintf(timing,sizeof timing,"MARK EXT pages=%u commands=%u",extPages,extCommands);
  hes_record(timing);
  snprintf(timing,sizeof timing,"MARK EXT ms alloc=%u read=%u hash=%u first_us=%u",
      unsigned((extRead-extBegin)/19200),unsigned((extHash-extRead)/19200),
      unsigned((ticks()-extHash)/19200),unsigned(extFirst*10/192));
  hes_record(timing);
  hes_record("MARK EXT seed verified");
#ifdef HES_M6_WIFI
  // An absent or invalid extension never blocks the original M6 volume.
  const uint8_t *profile=memory+hesext::profileAt;
  if(!memcmp(profile,"HES1",4) && !__atomic_load_n(&hesext::profileReady,__ATOMIC_ACQUIRE)){
      SHA256_CTX ctx;
      uint8_t digest[32];
      SHA256_Init(&ctx);
      SHA256_Update(&ctx,profile,hesext::profileSize);
      SHA256_Final(digest,&ctx);
      if(!memcmp(digest,profile+hesext::profileSize,sizeof digest)){
          memcpy(hesext::bootProfile,profile,hesext::profileSize);
          __atomic_store_n(&hesext::profileReady,true,__ATOMIC_RELEASE);
      }
  }
#endif
  memory=scratch.data;
