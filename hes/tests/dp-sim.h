// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <assert.h>
#include <errno.h>
#include <stdlib.h>
#include <stdio.h>
#include <strings.h>

typedef uintptr_t vm_offset_t,vm_size_t;
typedef unsigned lck_grp_t,lck_mtx_t;
static lck_grp_t dummy_group;
static lck_mtx_t lock;
#define MIN(a,b) ((a)<(b)?(a):(b))
#define MAX(a,b) ((a)>(b)?(a):(b))
#define VM_WIMG_IO 0
#define kalloc_data(n,flags) calloc(1,(n))
#define lck_grp_alloc_init(n,a) (&dummy_group)
#define lck_mtx_alloc_init(g,a) (&lock)
static void lck_mtx_lock(lck_mtx_t *l){ assert(!*l); *l=1; }
static void lck_mtx_unlock(lck_mtx_t *l){ assert(*l); *l=0; }
static uint64_t usec;
static void delay(unsigned us){ usec+=us; }
static uint64_t mach_absolute_time(void){ return usec*1000; }
static void absolutetime_to_nanoseconds(uint64_t n,uint64_t *out){*out=n;}
