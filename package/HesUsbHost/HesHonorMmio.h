// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
#include <stddef.h>
namespace heshonor {
// Pinned USB policy uses pointer-shaped pages. Preserve its ordering while
// forcing every actual access through a single non-writeback instruction.
template<bool Writable> class Page {
    template<bool> friend class Page;
    volatile const uint32_t *address=nullptr;
    size_t count=0;
public:
    class Word {
        volatile const uint32_t *address;
    public:
        explicit Word(volatile const uint32_t *p):address(p){}
        operator uint32_t()const {
            if(!address)return ~0u;
            uint32_t v;
#if defined(__aarch64__)
            __asm__ volatile("ldr %w0, [%1]" : "=r"(v) : "r"(address) : "memory");
            __asm__ volatile("dsb ld" ::: "memory");
#else
            v=*address;
#endif
            return v;
        }
        Word &operator=(uint32_t v){
            static_assert(Writable,"read-only MMIO page");
            if(address){
#if defined(__aarch64__)
                __asm__ volatile("dsb sy" ::: "memory");
                __asm__ volatile("str %w0, [%1]" :: "r"(v),"r"(address):"memory");
                __asm__ volatile("dsb sy" ::: "memory");
#else
                *const_cast<volatile uint32_t *>(address)=v;
#endif
            }
            return *this;
        }
        Word &operator=(const Word &v){return *this=uint32_t(v);}
        Word &operator|=(uint32_t v){return *this=uint32_t(*this)|v;}
        Word &operator&=(uint32_t v){return *this=uint32_t(*this)&v;}
    };
    Page()=default;
    Page(decltype(nullptr)):Page(){}
    Page(volatile uint32_t *p,size_t words=~size_t(0)):address(p),count(words){}
    template<bool Other> Page(const Page<Other> &p):address(p.address),count(p.count){
        static_assert(!Writable || Other,"cannot promote read-only page");
    }
    Word operator[](size_t i)const{return Word(address && i<count?address+i:nullptr);}
    Word operator*()const{return (*this)[0];}
    Page operator+(size_t i)const{
        Page next;
        if(address && i<count){next.address=address+i;next.count=count-i;}
        return next;
    }
    explicit operator bool()const{return address!=nullptr;}
    template<bool Other> bool operator==(const Page<Other> &p)const{return address==p.address;}
    template<bool Other> bool operator!=(const Page<Other> &p)const{return !(*this==p);}
    bool operator==(decltype(nullptr))const{return address==nullptr;}
    bool operator!=(decltype(nullptr))const{return address!=nullptr;}
};
}
