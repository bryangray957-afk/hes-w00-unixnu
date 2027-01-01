#pragma once
#include <stdint.h>

// Baldur GOP's 64 non-evicting validation slots. A published mask limits
// the normal case to the one or two live requests. Reservation owns the
// pointer until withdrawal. Publication includes the *same* generation and
// validation timestamp, even when two readers first see a request together.
// Stored inline in a zeroed IOKit instance, no constructor or allocation.
template<class Request> struct HesValidated {
    static constexpr unsigned Capacity=64;
    struct Entry { const Request *request; uint64_t id,at; };
    struct Snapshot { uint64_t id,at; };
    Entry entries[Capacity];
    uint64_t next,live,generation;

    uint64_t mask() const {return __atomic_load_n(&live,__ATOMIC_ACQUIRE);}
    unsigned count() const {
        unsigned result=0;
        for(uint64_t bits=mask();bits;bits&=bits-1)++result;
        return result;
    }
    Snapshot find(const Request *r) const {
        if(!r)return {};
        for(uint64_t bits=mask();bits;bits&=bits-1){
            const auto &e=entries[__builtin_ctzll(bits)];
            const uint64_t id=__atomic_load_n(&e.id,__ATOMIC_ACQUIRE);
            if(!id || __atomic_load_n(&e.request,__ATOMIC_ACQUIRE)!=r)continue;
            const uint64_t at=__atomic_load_n(&e.at,__ATOMIC_RELAXED);
            if(id==__atomic_load_n(&e.id,__ATOMIC_ACQUIRE))return {id,at};
        }
        return {};
    }
    void withdraw(unsigned i,uint64_t id){
        auto &e=entries[i];
        if(!id || !__atomic_compare_exchange_n(&e.id,&id,0,false,__ATOMIC_ACQ_REL,__ATOMIC_RELAXED))return;
        __atomic_fetch_and(&live,~(1ull<<i),__ATOMIC_ACQ_REL);
        __atomic_store_n(&e.request,nullptr,__ATOMIC_RELEASE);
    }
    void remove(const Request *r){
        if(!r)return;
        for(uint64_t bits=mask();bits;bits&=bits-1){
            const unsigned i=__builtin_ctzll(bits);
            auto &e=entries[i];
            const uint64_t id=__atomic_load_n(&e.id,__ATOMIC_ACQUIRE);
            if(__atomic_load_n(&e.request,__ATOMIC_ACQUIRE)==r)withdraw(i,id);
        }
    }
    bool add(const Request *r,uint64_t at){
        if(!r)return false;
        const auto epoch=__atomic_load_n(&generation,__ATOMIC_ACQUIRE);
        const uint64_t free=~mask();
        if(find(r).id)return true;
        for(uint64_t bits=free;bits;bits&=bits-1){
            const unsigned i=__builtin_ctzll(bits);
            auto &e=entries[i];
            const Request *empty=nullptr;
            if(!__atomic_compare_exchange_n(&e.request,&empty,r,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)){
                if(empty==r)return find(r).id!=0;
                continue;
            }
            const uint64_t id=__atomic_add_fetch(&next,1ull,__ATOMIC_RELAXED);
            __atomic_store_n(&e.at,at,__ATOMIC_RELAXED);
            __atomic_store_n(&e.id,id,__ATOMIC_RELEASE);
            __atomic_fetch_or(&live,1ull<<i,__ATOMIC_ACQ_REL);
            if(epoch==__atomic_load_n(&generation,__ATOMIC_ACQUIRE))return true;
            withdraw(i,id);
            return false;
        }
        return false;
    }
    __attribute__((noinline)) void reset(){
        __atomic_add_fetch(&generation,1ull,__ATOMIC_ACQ_REL);
        for(uint64_t bits=mask();bits;bits&=bits-1){
            const unsigned i=__builtin_ctzll(bits);
            withdraw(i,__atomic_load_n(&entries[i].id,__ATOMIC_ACQUIRE));
        }
    }
};
