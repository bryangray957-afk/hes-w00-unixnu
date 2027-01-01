#pragma once
#include "data_layout.h"
#include "../../upstream/drivers/RamBlock/PersistOverlay.h"

namespace hesstore {
template<class Medium> class Window {
    Medium &medium;
    bool writable, failed = false;
    bool transfer(uint64_t rel, uint32_t n, uint8_t *dst, const uint8_t *src, bool cached=false) {
        if (failed || !n || rel >= blocks || n > blocks-rel || (src && !writable)) return false;
        while (n) {
            const uint32_t step = n > 8 ? 8 : n;
            bool ok;
            if (!src) ok=medium.read(first+rel,step,dst);
            else if (cached) ok=medium.writeCached(first+rel,step,src);
            else ok=medium.writeFua(first+rel,step,src);
            if (!ok) {
                failed = true;
                return false;
            }
            if (src) src += step*4096;
            else dst += step*4096;
            rel += step;
            n -= step;
        }
        return true;
    }
public:
    constexpr explicit Window(Medium &m, bool rw=false):medium(m),writable(rw) {}
    bool read(uint64_t b,uint32_t n,void *p) {
        return p && transfer(b,n,static_cast<uint8_t *>(p),nullptr);
    }
    bool write(uint64_t b,uint32_t n,const void *p) {
        return p && transfer(b,n,nullptr,static_cast<const uint8_t *>(p));
    }
    // IcelandSourceStorage semantics: only sync confirms durable cached writes.
    bool writeCached(uint64_t b,uint32_t n,const void *p) {
        return p && transfer(b,n,nullptr,static_cast<const uint8_t *>(p),true);
    }
    bool sync() {
        if (failed || !writable) return false;
        if (!medium.sync()) failed=true;
        return !failed;
    }
};
}
