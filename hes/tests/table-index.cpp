#include "../system/HesTableIndex.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <vector>

int main(){
    // Compare with a slow MRU list. A miss is deliberately not filled on
    // some passes, just as a failed table read must stay unpublished.
    uint32_t r=1;
    for(unsigned cap:{1u,2u,8u,26u,64u,256u,1024u}){
        HesTableIndex cache{};
        unsigned tags[1024]{};
        std::vector<unsigned> recent;
        assert(cache.find(8192,tags,cap)==cap && cache.insert(8192,tags,cap)==cap);
        for(unsigned i=0;i<40000;i++){
            r=r*1664525u+1013904223u;
            const unsigned group=(i%3 ? (r>>16)%(cap+4) : (r>>16)%8192);
            auto it=std::find(recent.begin(),recent.end(),group);
            auto s=cache.find(group,tags,cap);
            assert((s<cap)==(it!=recent.end()));
            if(s==cap){
                if(i%11==0)continue;
                s=cache.insert(group,tags,cap);
                assert(s<cap);
                if(recent.size()==cap){
                    assert(tags[s]==recent.back()+1);
                    recent.pop_back();
                }else assert(!tags[s]);
                tags[s]=group+1;
            }else{
                assert(tags[s]==group+1);
                recent.erase(it);
            }
            recent.insert(recent.begin(),group);
            assert(cache.used==recent.size() && cache.newest==s+1);
            assert(tags[cache.oldest-1]==recent.back()+1);
            assert(!cache.newer[s] && !cache.older[cache.oldest-1]);
        }
        for(auto g:recent)assert(cache.find(g,tags,cap)<cap);
        // A stale reverse entry can only cause a miss.
        cache.where[8191]=1;tags[0]=2;
        assert(cache.find(8191,tags,cap)==cap);
    }
    puts("HES verified table reverse index, LRU eviction and stale tags OK");
}
