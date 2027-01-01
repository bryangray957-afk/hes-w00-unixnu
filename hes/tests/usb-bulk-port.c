// SPDX-License-Identifier: BSD-2-Clause-Patent
#define HES_BULK_REPLAY 1
#include "../usb/HesBulkPort.c"
static unsigned logs;
void hes_record(const char *line){
    assert(strstr(line,"MARK DAILY USBPIPE ")==line && strlen(line)<72);
    ++logs;
}
struct task {int dir,rc;uint8_t packet[HES_BULK_BLOCK];};
static void *transaction(void *ctx){
    struct task *t=ctx;
    struct uio user={t->packet,HES_BULK_BLOCK,t->dir,0};
    t->rc=(t->dir?pipe_write:pipe_read)(0,&user,0);
    return NULL;
}
static unsigned claim(unsigned dir,uint8_t *block){
    for(unsigned i=0;i<10000;i++){
        unsigned k=hes_bulk_claim(dir,block);
        if(k)return k;
        usleep(50);
    }
    abort();
}
int main(void){
    uint8_t blocks[2][HES_BULK_BLOCK]={{0}};
    assert(pipe_open(0,0,0,NULL)==ENXIO);
    hes_bulk_online(1);caller=502;
    assert(pipe_open(0,0,0,NULL)==EPERM);caller=501;
    assert(pipe_open(0,0,0,NULL)==0);
    assert(pipe_open(0,0,0,NULL)==EBUSY);
    fakeMs=1;
    struct task test={0};
    transaction(&test);assert(test.rc==ETIMEDOUT && fakeMs==31109);
    fakeMs=0;
    struct uio u={blocks[0],500,1,0};
    assert(pipe_write(0,&u,0)==EINVAL);u.length=HES_BULK_BLOCK;
    assert(pipe_write(0,&u,IO_NDELAY)==EWOULDBLOCK);
    u.fail=1;assert(pipe_write(0,&u,0)==EFAULT);u.fail=0;
    assert(!hes_bulk_claim(1,blocks[1]));
    interrupt=EINTR;assert(pipe_read(0,&u,0)==EINTR);
    interrupt=EWOULDBLOCK;assert(pipe_read(0,&u,0)==ETIMEDOUT);
    interrupt=0;
    for(unsigned mode=0;mode<=3;mode++){
        pthread_t threads[2];
        struct task work[2]={0};
        unsigned tokens[2];
        for(unsigned i=0;i<2;i++){
            work[i].dir=i;
            memset(work[i].packet,71+mode+i,sizeof work[i].packet);
            assert(!pthread_create(&threads[i],NULL,transaction,&work[i]));
            tokens[i]=claim(i,blocks[i]);
            assert(hes_bulk_current(i,tokens[i]));
            assert(!hes_bulk_claim(i,blocks[i]));
            assert(pipe_read(0,&u,0)==EBUSY);
            hes_bulk_finish(i,tokens[i]+1,blocks[i],1);
            assert(hes_bulk_current(i,tokens[i]));
        }
        assert(!memcmp(work[1].packet,blocks[1],HES_BULK_BLOCK));
        memset(blocks[0],0x5a,HES_BULK_BLOCK);
        if(mode==2){hes_bulk_online(0);hes_bulk_online(1);}
        if(mode==3)assert(!pipe_close(0,0,0,NULL));
        for(unsigned i=0;i<2;i++){
            hes_bulk_finish(i,tokens[i],blocks[i],mode!=1);
            assert(!pthread_join(threads[i],NULL));
            assert(work[i].rc==(mode==0?0:mode==1?EIO:ENXIO));
            assert(!hes_bulk_current(i,tokens[i]));
            for(unsigned n=0;n<HES_BULK_BLOCK;n++)assert(!slots[i].data[n]);
        }
        if(mode==0)assert(!memcmp(work[0].packet,blocks[0],HES_BULK_BLOCK));
        else assert(work[0].packet[0]==71+mode);
        if(mode==2){
            assert(pipe_read(0,&u,0)==ENXIO);
            assert(!pipe_close(0,0,0,NULL) && !pipe_open(0,0,0,NULL));
        }
    }
    assert(!pipe_open(0,0,0,NULL));
    struct task closing={0};
    pthread_t worker;
    assert(!pthread_create(&worker,NULL,transaction,&closing));
    const unsigned oldToken=claim(0,blocks[0]);
    assert(!pipe_close(0,0,0,NULL));
    assert(!pthread_join(worker,NULL) && closing.rc==ENXIO);
    assert(pipe_open(0,0,0,NULL)==EBUSY && !hes_bulk_current(0,oldToken));
    hes_bulk_finish(0,oldToken+1,NULL,0);assert(pipe_open(0,0,0,NULL)==EBUSY);
    hes_bulk_finish(0,oldToken,NULL,0);assert(!pipe_open(0,0,0,NULL));
    assert(!pipe_close(0,0,0,NULL));
    hes_bulk_online(0);assert(logs==4);
    puts("HES USB devfs full duplex, permission, removal, stale handle, interrupted user I/O and zeroing OK");
}
