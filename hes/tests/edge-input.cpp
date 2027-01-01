#define HES_BALANCED_DVFS 1
#include "../ufs/canoe_perf.h"
#include <cassert>
#include <initializer_list>
#include <cstdio>
#include <cstdint>

enum : unsigned {TH_BUCKET_FIXPRI, TH_BUCKET_SHARE_FG, TH_BUCKET_SHARE_IN, TH_BUCKET_SHARE_DF,
                 TH_BUCKET_SHARE_UT, TH_BUCKET_SHARE_BG, BUCKETS};
enum : unsigned {THREAD_GROUP_SYSTEM, THREAD_GROUP_BACKGROUND, THREAD_GROUP_VM=3,
                 THREAD_GROUP_IO_STORAGE, THREAD_GROUP_PERF_CONTROLLER, THREAD_GROUP_CELLULAR};
constexpr uint64_t THREAD_GROUP_INVALID=UINT64_MAX;
enum : unsigned {THREAD_GROUP_FLAGS_EFFICIENT=1, THREAD_GROUP_FLAGS_APPLICATION=2,
                 THREAD_GROUP_FLAGS_CRITICAL=4, THREAD_GROUP_FLAGS_BEST_EFFORT=8,
                 THREAD_GROUP_FLAGS_UI_APP=256, THREAD_GROUP_FLAGS_GAME_MODE=2048};
struct thread_group {uint64_t id;uint32_t flags;};
uint64_t thread_group_get_id(thread_group *tg){return tg->id;}
uint32_t thread_group_get_flags(thread_group *tg){return tg->flags;}
using pset_id_t=unsigned;
using sched_bucket_t=unsigned;
enum {PSET_AMP_E,PSET_AMP_P};
using pset_type_t=int;
struct sched_clutch_edge {unsigned sce_migration_weight,sce_migration_allowed,sce_steal_allowed;};
struct Pset {unsigned pset_id;int pset_type;bool ready;int cpus;unsigned pset_runnable_depth[BUCKETS];};
using processor_set_t=Pset *;
constexpr processor_set_t PROCESSOR_SET_NULL=nullptr;
Pset slow{0,PSET_AMP_E,true,6,{}},fast{1,PSET_AMP_P,true,2,{}};
processor_set_t sched_boot_pset=&slow,pset_array[]={&slow,&fast};
constexpr unsigned sched_num_psets=2;
int pset_available_cpu_count(Pset *p){return p->cpus;}
bool pset_is_recommended(Pset *p){return p->ready;}
struct Clutch;
struct Group {Clutch *scbg_clutch; unsigned scbg_bucket,scbg_preferred_pset;};
struct Clutch {thread_group *sc_tg;Group sc_clutch_groups[BUCKETS];};
struct Bucket {Group *scb_group;};
struct Thread {Clutch *clutch;unsigned th_sched_bucket,sched_flags,base_pri;int task,bound;};
using sched_clutch_bucket_group_t=Group *;
using sched_clutch_t=Clutch *;
using sched_clutch_bucket_t=Bucket *;
using thread_t=Thread *;
constexpr int kernel_task=0,TH_SFLAG_DEPRESSED_MASK=1;
int get_threadtask(Thread *t){return t->task;}
#define SCHED_CLUTCH_THREAD_PSET_BOUND(t) ((t)->bound>=0)
unsigned sched_edge_thread_bound_pset_id(Thread *t){return t->bound;}
Clutch *sched_clutch_for_thread(Thread *t){return t->clutch;}
unsigned sched_clutch_thread_bucket_map(Thread *,unsigned base){return base;}
#define os_atomic_load(p,order) __atomic_load_n(p,__ATOMIC_RELAXED)
#define os_atomic_or(p,b,order) (void)__atomic_fetch_or(p,b,__ATOMIC_RELAXED)
uint64_t now;
uint64_t mach_absolute_time(){return now;}
#include "edge.inc"
int main(){
    for(unsigned b=0;b<BUCKETS;b++){
        auto up=hes_edge_balanced(PSET_AMP_E,PSET_AMP_P,b,{});
        auto down=hes_edge_balanced(PSET_AMP_P,PSET_AMP_E,b,{});
        auto same=hes_edge_balanced(PSET_AMP_P,PSET_AMP_P,b,{71,1,0});
        assert(up.sce_migration_allowed==(b<=TH_BUCKET_SHARE_DF) && up.sce_steal_allowed==up.sce_migration_allowed);
        assert(down.sce_migration_allowed && down.sce_steal_allowed);
        constexpr unsigned weights[]={1024,512,512,64,0,0};
        assert(up.sce_migration_weight==(b==TH_BUCKET_SHARE_DF?64u:0u) && down.sce_migration_weight==weights[b]);
        assert(same.sce_migration_weight==71 && same.sce_migration_allowed && !same.sce_steal_allowed);
    }
    hesufs::DesktopBudget budget{};
    auto gate=[&](uint64_t ts,int temp=600,bool allow=true,bool boot=false,bool dark=false){
        return budget.edgeUntil(now,ts,96,temp,allow,boot,dark);
    };
    now=101;assert(!gate(100));
    budget.desktop=true;
    assert(gate(100)==196 && gate(101)==197);
    assert(!gate(0) && !gate(102) && !gate(100,-1) && !gate(100,650));
    assert(!gate(100,600,false) && !gate(100,600,true,true) && !gate(100,600,true,false,true));
    budget.cooling=true;assert(!gate(100));budget.cooling=false;
    now=UINT64_MAX-8;assert(!gate(now-1));
    now=196;assert(!gate(100));
    thread_group app{42,THREAD_GROUP_FLAGS_UI_APP};
    Clutch c{&app,{}};
    for(unsigned i=0;i<BUCKETS;++i)c.sc_clutch_groups[i]={&c,i,i<TH_BUCKET_SHARE_DF?1u:0u};
    Thread t{&c,TH_BUCKET_SHARE_DF,0,TH_BUCKET_SHARE_DF,1,-1};
    auto prefer=[&](){return sched_edge_thread_preferred_pset(&t);};
    auto spill=[&](){return normal_spill(&t,&fast,&slow,false);};
    Bucket df{&c.sc_clutch_groups[TH_BUCKET_SHARE_DF]};
    assert(!prefer() && spill());
    now=101;hes_edge_input_until=gate(100);assert(prefer()==1 && !spill());
    assert(sched_clutch_bucket_preferred_pset(&df)==1);
    assert(sched_edge_clutch_bucket_group_preferred_pset(df.scb_group)==0);
    for(auto gid:{0u,1u,3u,4u,5u,6u}){app.id=gid;assert(!prefer() && spill());}
    app.id=UINT64_MAX;assert(!prefer());app.id=42;
    c.sc_tg=nullptr;assert(!prefer());c.sc_tg=&app;
    // A temporarily elevated priority must not by itself turn background
    // or best-effort work into a preferred Prime task.
    for(unsigned b:{TH_BUCKET_FIXPRI,TH_BUCKET_SHARE_FG,TH_BUCKET_SHARE_IN}){
        t.th_sched_bucket=b;
        for(auto gid:{0u,1u,3u,4u,5u,6u}){app.id=gid;assert(!prefer() && spill());}
        app.id=UINT64_MAX;assert(!prefer());app.id=42;
        for(auto flag:{THREAD_GROUP_FLAGS_BEST_EFFORT,THREAD_GROUP_FLAGS_EFFICIENT}){
            app.flags=flag | THREAD_GROUP_FLAGS_APPLICATION;
            assert(!prefer() && spill());
        }
        app.flags=THREAD_GROUP_FLAGS_UI_APP;assert(prefer());
    }
    t.th_sched_bucket=TH_BUCKET_SHARE_DF;
    for(unsigned flags=0;flags<=15;flags++){
        app.flags=flags;
        assert(prefer()==unsigned(!(flags&9) && (flags&6)));
    }
    app.flags=THREAD_GROUP_FLAGS_GAME_MODE;
    for(unsigned bucket=0;bucket<BUCKETS;++bucket){
        t.th_sched_bucket=bucket;
        for(int cap=-1;cap<=2;++cap)for(unsigned depth=0;depth<7;++depth){
            fast.cpus=cap;fast.pset_runnable_depth[bucket]=depth;
            bool room=int(depth)<cap;
            assert(prefer()==unsigned(bucket<TH_BUCKET_SHARE_DF || (bucket==TH_BUCKET_SHARE_DF && room)));
            assert(spill()==!(bucket>=TH_BUCKET_SHARE_FG && bucket<=TH_BUCKET_SHARE_DF && room));
        }
        fast.pset_runnable_depth[bucket]=0;
    }
    assert(hes_edge_input_seen==7);
    t.th_sched_bucket=TH_BUCKET_SHARE_DF;
    assert(normal_spill(&t,&fast,&slow,true));
    t.bound=0;assert(!prefer() && spill());t.bound=1;assert(prefer()==1 && spill());t.bound=-1;
    t.task=kernel_task;assert(!prefer() && spill());t.task=1;
    t.sched_flags=1;assert(!prefer() && spill());t.sched_flags=0;
    fast.ready=false;assert(!prefer() && spill());fast.ready=true;
    pset_array[1]=nullptr;assert(!prefer());pset_array[1]=&fast;
    c.sc_clutch_groups[TH_BUCKET_SHARE_FG].scbg_preferred_pset=100;assert(!prefer());
    c.sc_clutch_groups[TH_BUCKET_SHARE_FG].scbg_preferred_pset=1;
    now=195;assert(prefer());now=196;assert(!prefer() && spill());
    assert(!sched_clutch_bucket_preferred_pset(&df));
    puts("HES Edge input TTL, boot, heat, sleep, group exclusions and 168 capacity/priority combinations OK");
}
