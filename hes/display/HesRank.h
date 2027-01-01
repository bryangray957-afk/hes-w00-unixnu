#pragma once
extern "C" unsigned hes_rank_scan(void *);
extern "C" unsigned hes_usb_state();
extern "C" unsigned hes_ws_activity[7];
extern "C" void hes_prime_stats(unsigned *);
struct HesRank {
    struct Entry { uint64_t id,ticks;char name[16]; };
    struct Buffer {unsigned used;Entry items[1024];} buf[2];
    static_assert(sizeof(Entry)==32 && sizeof(Buffer)==32776);
    struct Rows {char line[3][40];} rows[2];
    unsigned shown,reader,side;
    uint64_t last;
    void scan(){
        auto &old=buf[side];side^=1;
        auto &cur=buf[side];
        hes_rank_scan(&cur);
        uint64_t now=mach_absolute_time(),elapsed=now-last;
        bool ready=last && elapsed;last=now;
        unsigned next=1-__atomic_load_n(&shown,__ATOMIC_SEQ_CST);
        if(!ready || __atomic_load_n(&reader,__ATOMIC_SEQ_CST)==next+1)return;
        unsigned top[3]={},index[3]={};
        for(unsigned i=0;i<cur.used;i++){
            auto &e=cur.items[i];
            for(unsigned j=0;j<old.used;j++){
                auto &a=old.items[j];
                if(e.id!=a.id)continue;
                if(e.ticks<a.ticks || e.ticks-a.ticks>elapsed*12)break;
                unsigned pct=unsigned((e.ticks-a.ticks)*100/elapsed);
                for(unsigned k=0;k<3;k++)if(pct>top[k]){
                    for(unsigned m=2;m>k;m--){top[m]=top[m-1];index[m]=index[m-1];}
                    top[k]=pct;index[k]=i;break;
                }
                break;
            }
        }
        for(unsigned k=0;k<3;k++){
            char name[16]={};
            if(top[k])for(unsigned j=0;j<15;j++){
                char c=cur.items[index[k]].name[j];if(!c)break;
                if(c>='a' && c<='z')c-=32;
                name[j]=((c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='.')?c:'-';
            }
            snprintf(rows[next].line[k],40,"TOP %u  %4u %%  %s",k+1,top[k],name);
        }
        __atomic_store_n(&shown,next,__ATOMIC_SEQ_CST);
    }
    void copy(char (*out)[40]){
        unsigned slot=__atomic_load_n(&shown,__ATOMIC_SEQ_CST);
        __atomic_store_n(&reader,slot+1,__ATOMIC_SEQ_CST);
        if(slot==__atomic_load_n(&shown,__ATOMIC_SEQ_CST))memcpy(out,rows[slot].line,sizeof(Rows));
        __atomic_store_n(&reader,0u,__ATOMIC_SEQ_CST);
    }
};
static HesRank ranking;
static void rankWorker(void *,wait_result_t){
    for(;;){IOSleep(3000);ranking.scan();}
}
