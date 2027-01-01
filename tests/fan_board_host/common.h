// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <cassert>
#include <cstdint>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <atomic>
#include <mutex>
#include <thread>
#include <vector>
using IOOptionBits=unsigned long;
constexpr IOOptionBits kIOMapInhibitCache=1,kIOMapAnywhere=2,kIOMapReadOnly=4,kIOMapWriteCombineCache=8;
struct IOMemoryMap {
    uint64_t length;uintptr_t address;
    uint64_t getLength(){return length;}
    uintptr_t getVirtualAddress(){return address;}
};
struct IODeviceMemory {
    static IODeviceMemory *withRange(uint64_t,uint64_t);
    IOMemoryMap *map(IOOptionBits);
};
#define OSSafeReleaseNULL(x) do {(x)=nullptr;} while(0)
using IOLock=std::mutex;
inline IOLock *IOLockAlloc(){return new IOLock;}
inline void IOLockFree(IOLock *p){delete p;}
inline void IOLockLock(IOLock *p){assert(p);p->lock();}
inline void IOLockUnlock(IOLock *p){p->unlock();}
using wait_result_t=int;
using thread_t=void *;
constexpr thread_t THREAD_NULL=nullptr;
constexpr int KERN_SUCCESS=0;
uint64_t mach_absolute_time();
inline void absolutetime_to_nanoseconds(uint64_t t,uint64_t *out){*out=t;}
void IOSleep(unsigned);
void IODelay(unsigned);
bool PE_parse_boot_argn(const char *,void *,int);
int kernel_thread_start(void (*)(void *,wait_result_t),void *,thread_t *);
inline void thread_deallocate(thread_t){}
inline thread_t current_thread(){return nullptr;}
inline int thread_terminate(thread_t){return 0;}
