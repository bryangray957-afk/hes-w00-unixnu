// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>
#define LCK_GRP_DECLARE(name,desc) const char *name __attribute__((unused))=desc
#define LCK_MTX_DECLARE(name,g) pthread_mutex_t name=PTHREAD_MUTEX_INITIALIZER
#define lck_mtx_lock(m) assert(!pthread_mutex_lock(m))
#define lck_mtx_unlock(m) assert(!pthread_mutex_unlock(m))
static pthread_cond_t channel=PTHREAD_COND_INITIALIZER;
static unsigned interrupt;
static unsigned fakeMs;
static void nanouptime(struct timespec *ts){
    if(fakeMs){
        ts->tv_sec=fakeMs/1000;
        ts->tv_nsec=(fakeMs%1000)*1000000;
    }else assert(!clock_gettime(CLOCK_MONOTONIC,ts));
}
static int msleep(void *event,pthread_mutex_t *m,int flags,const char *name,struct timespec *timeout){
    assert(event && flags==1 && name && timeout->tv_sec<=30);
    if(fakeMs){
        assert(timeout->tv_sec*1000+timeout->tv_nsec/1000000==30001-fakeMs);
        fakeMs+=7777;return 0;
    }
    if(interrupt)return interrupt;
    struct timespec t;
    clock_gettime(CLOCK_REALTIME,&t);t.tv_sec+=3;
    assert(!pthread_cond_timedwait(&channel,m,&t));
    return 0;
}
#define wakeup(r) assert(!pthread_cond_broadcast(&channel))
#define PZERO 0
#define PCATCH 1
#define IO_NDELAY 16
static uid_t caller=501;
#define kauth_cred_getuid(x) caller
struct proc;
struct uio {uint8_t *ptr;unsigned length;int dir,fail;};
#define uio_resid(u) ((u)->length)
static int uiomove(caddr_t p,int n,struct uio *u){
    assert(u->length==(unsigned)n);
    if(u->fail)return EFAULT;
    if(u->dir)memcpy(p,u->ptr,n);
    else memcpy(u->ptr,p,n);
    u->length-=n;
    return 0;
}
