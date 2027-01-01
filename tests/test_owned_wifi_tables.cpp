// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "HesOwnedWifiTables.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <vector>

static uint64_t get64(const uint8_t *p) {
    uint64_t v = 0;
    for (unsigned i=0; i<8; ++i) v |= uint64_t(p[i]) << (8*i);
    return v;
}
static uint64_t walk(const uint8_t *tables, const heswifi::OwnedTableMap &map, uint64_t va) {
    if (va >> 36) return 0;
    uint64_t offset = 0;
    const unsigned shifts[] = {30, 21, 12};
    for (unsigned level=0; level<3; ++level) {
        const uint64_t entry = get64(tables + offset + ((va >> shifts[level]) & 511)*8);
        if (!(entry & 1)) return 0;
        assert((entry & 3) == 3);
        if (level == 2) {
            const uint64_t attributes = UINT64_C(3) | (UINT64_C(1)<<6) |
                (UINT64_C(2)<<8) | (UINT64_C(1)<<10) | (UINT64_C(1)<<11) | (UINT64_C(3)<<53);
            assert((entry & ~UINT64_C(0x000000fffffff000)) == attributes);
            return (entry & UINT64_C(0x000000fffffff000)) | (va & 4095);
        }
        assert((entry & ~UINT64_C(0x000000fffffff000)) == 3);
        const uint64_t pa = entry & UINT64_C(0x000000fffffff000);
        assert(pa >= map.ttbr0 && pa-map.ttbr0 < map.tableBytes && !((pa-map.ttbr0)&4095));
        offset = pa-map.ttbr0;
    }
    abort();
}
int main() {
    using namespace heswifi;
    const size_t maxNeed = ownedTableBytes(kOwnedMaxBytes);
    assert(maxNeed == 66*4096);
    auto *data = static_cast<uint8_t *>(aligned_alloc(4096, maxNeed));
    assert(data);
    const uint64_t tablePa=UINT64_C(0x200000000), arenaPa=UINT64_C(0x400000000);
    for (size_t bytes : {size_t(8192), size_t((2u<<20)-4096), size_t(2u<<20),
                         size_t((2u<<20)+4096), size_t(kOwnedMaxBytes)}) {
        OwnedTableMap map{};
        assert(buildOwnedTables(data,maxNeed,tablePa,arenaPa,bytes,&map));
        assert(map.iova==kOwnedIova && map.physical==arenaPa && map.bytes==bytes);
        for (size_t off=0; off<bytes; off+=4096) {
            assert(walk(data,map,kOwnedIova+off)==arenaPa+off);
            assert(walk(data,map,kOwnedIova+off+4095)==arenaPa+off+4095);
        }
        assert(walk(data,map,kOwnedIova-1)==0);
        assert(walk(data,map,kOwnedIova+bytes)==0);
        assert(walk(data,map,0)==0 && walk(data,map,UINT64_C(1)<<36)==0);
        assert(walk(data,map,tablePa)==0); // Tables never map themselves.
    }
    memset(data,0xa5,maxNeed);
    const std::vector<uint8_t> before(data,data+maxNeed);
    OwnedTableMap out{1,2,3,4,5};
    const OwnedTableMap saved=out;
    auto reject=[&](uint8_t *p,size_t cap,uint64_t tp,uint64_t ap,size_t n,OwnedTableMap *o){
        assert(!buildOwnedTables(p,cap,tp,ap,n,o));
        assert(memcmp(data,before.data(),maxNeed)==0);
        assert(memcmp(&out,&saved,sizeof(out))==0);
    };
    for (size_t n : {size_t(0),size_t(4096),size_t(8193),size_t(kOwnedMaxBytes)+4096,SIZE_MAX})
        reject(data,maxNeed,tablePa,arenaPa,n,&out);
    reject(nullptr,maxNeed,tablePa,arenaPa,kOwnedMaxBytes,&out);
    reject(data+1,maxNeed,tablePa,arenaPa,kOwnedMaxBytes,&out);
    reject(data,maxNeed-1,tablePa,arenaPa,kOwnedMaxBytes,&out);
    reject(data,maxNeed,tablePa,arenaPa,kOwnedMaxBytes,nullptr);
    reject(data,maxNeed,tablePa,arenaPa,kOwnedMaxBytes,reinterpret_cast<OwnedTableMap *>(data+4096));
    for (uint64_t pa : {UINT64_C(0),tablePa+1,UINT64_C(1)<<40,(UINT64_C(1)<<40)-4096})
        reject(data,maxNeed,pa,arenaPa,kOwnedMaxBytes,&out);
    for (uint64_t pa : {UINT64_C(0),arenaPa+1,UINT64_C(1)<<40,(UINT64_C(1)<<40)-4096,
                        tablePa, tablePa+maxNeed-4096,tablePa-kOwnedMaxBytes+4096})
        reject(data,maxNeed,tablePa,pa,kOwnedMaxBytes,&out);
    free(data);
    puts("Owned Wi-Fi tables: full 128 MiB translation, sparse bounds, attributes and rejection atomicity passed.");
}
