"""Inject allocation failures in the patched XNU UPL constructor and its callers."""
import os
from pathlib import Path
import shutil,subprocess,tempfile

root=Path(__file__).resolve().parents[2]
patches=root/'hes/patches/xnu'
files=('osfmk/vm/vm_pageout.c','bsd/vfs/vfs_cluster.c')
with tempfile.TemporaryDirectory() as tmp:
    tmp=Path(tmp)
    for file in files:
        (tmp/file).parent.mkdir(parents=True,exist_ok=True)
        shutil.copyfile(root/'xnu'/file,tmp/file)
    for name in ('hes-upl-counts','hes-pageout-diag','hes-upl-alloc'):
        patch=(patches/(name+'.patch')).read_text()
        # The counts patch also changes kalloc.c, which is stubbed here.
        patch=patch.split('--- a/osfmk/kern/kalloc.c')[0]
        subprocess.run(['patch','-s','-p1'],cwd=tmp,text=True,input=patch,check=True)
    source,cluster=[(tmp/file).read_text() for file in files]

def block(start,end,offset=0):
    a=source.index(start,offset)
    return source[a:source.index(end,a)]

code=r"""
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#define UPL_CREATE_INTERNAL 1
#define UPL_CREATE_LITE 2
#define UPL_CREATE_IO_TRACKING 4
#define UPL_CREATE_EXPEDITE_SUP 8
#define UPL_CREATE_EXTERNAL 0
#define UPL_SET_INTERNAL 1
#define UPL_SET_LITE 2
#define UPL_IO_WIRE 4
#define UPL_INTERNAL 8
#define UPL_LITE 16
#define UPL_EXPEDITE_SUPPORTED 32
#define UPL_TRACKED_BY_OBJECT 64
#define UPL_VECTOR 128
#define UPL_DEBUG 0
#define KERN_RESOURCE_SHORTAGE 3
#define atop(x) ((x)>>12)
#define round_page_32(x) (x)
#define page_aligned(x) (((x)&4095)==0)
typedef uint32_t upl_size_t;
typedef uintptr_t vm_offset_t;
struct upl_page_info { uint64_t bits; };
struct thread { void *decmp_upl; } thread;
typedef struct thread *thread_t;
#define current_thread() (&thread)
#define proc_get_effective_thread_policy(a,b) 0
#define upl_set_decmp_info(a,b) assert(0)
int upl_debug_enabled,vm_page_free_count=55;
typedef struct _vector_upl {
    vm_offset_t offset;
    unsigned max_upls;
    void *upls[];
} *vector_upl_t;
typedef struct upl {
    unsigned flags,ref_count,upl_priority;
    int locked;
    void *lite_list,*upl_reprio_info;
    thread_t upl_creator;
    vm_offset_t u_offset;
    vector_upl_t vector_upl;
    struct upl_page_info page_list[];
} *upl_t;
unsigned fail,live[5],locks,created,finished,tracked,messages;
void *allocate(unsigned site,size_t size){
    if(fail==site || !size)return NULL;
    ++live[site];void *buf=calloc(1,size);assert(buf);return buf;
}
void release(unsigned site,void *ptr){
    assert(ptr && live[site]);--live[site];free(ptr);
}
#define siteof(t) _Generic((t *)0, upl_t:1, vector_upl_t:4)
#define kalloc_type(t,e,n,f) allocate(siteof(t),sizeof(t)+(n)*sizeof(e))
#define kfree_type(t,e,n,p) release(siteof(t),p)
#define bitmap_alloc(n) allocate(2,((n)+7)/8)
#define bitmap_free(p,n) release(2,p)
#define kalloc_data(n,f) allocate(3,n)
void upl_lock_init(upl_t u){assert(!u->locked);u->locked=1;++locks;}
void upl_lock_destroy(upl_t u){assert(locks && u->locked);u->locked=0;--locks;}
void hes_count_upl_4k(int flags,unsigned pages,int freeit){
    (void)flags;(void)pages;assert(!freeit);++created;
}
void hes_record(const char *s){
    assert(!strncmp(s,"MARK UPLMEM n=",14) && strstr(s," free=55") && strlen(s)<95);
    ++messages;
}
void vm_page_delayed_work_finish_ctx(void *p){assert(p==&finished);++finished;}
void _vm_track_iopl_request(int n,int tag,int ret){
    assert(n==0 && tag==1 && ret==KERN_RESOURCE_SHORTAGE);++tracked;
}
void _vm_track_upl_request(int n,int tag,int flags){
    (void)flags;assert(n==0 && tag==1);++tracked;
}
""" + block('static void\nhes_upl_shortage(', 'static void\nupl_destroy(') + block(
    '#define VECTOR_UPL_ELEMENTS_UPPER_LIMIT','upl_size_t\nvector_upl_get_size(')
for iopl in (False,True):
    name='vm_object_iopl_request' if iopl else 'vm_object_upl_request'
    frag=block('\tif (cntrl_flags & UPL_SET_INTERNAL) {\n\t\t','\tif (user_page_list) {',
               source.index('\n'+name+'(\n'))
    code+='int request'+str(int(iopl))+'(unsigned cntrl_flags,unsigned ctx,unsigned *page_list_count,upl_t *upl_ptr){'+r"""
    int tag=1,io_tracking_flag=UPL_CREATE_IO_TRACKING|UPL_CREATE_EXPEDITE_SUP;
    upl_size_t size=64u<<20,psize=size;(void)psize;
    upl_t upl=NULL;
    struct upl_page_info *user_page_list=NULL;
    unsigned stack;
    void *dwp_start=ctx==1?&finished:ctx==2?&stack:NULL;
    bool dwp_finish_ctx=ctx!=2;
""" + frag + r"""
    assert(upl && (!(cntrl_flags&UPL_SET_INTERNAL) || user_page_list==upl->page_list));
    *upl_ptr=upl;
    return 0;
}
"""
for kind in ('dreads','dwrites'):
    pos=cluster.index('goto wait_for_'+kind+';',cluster.index('vector_upl = vector_upl_create(',cluster.index('wait_for_dwrites:') if kind=='dreads' else 0))
    frag=cluster[cluster.rindex('if (!vector_upl)',0,pos):pos]
    assert 'ubc_upl_abort(upl, 0);' in frag and 'retval = ENOMEM;' in frag
code+=r"""
void clean(void){
    for(unsigned i=0;i<5;i++)assert(!live[i]);
    assert(!locks);
}
void dispose(upl_t u){
    if(u->upl_reprio_info)release(3,u->upl_reprio_info);
    if(u->lite_list)release(2,u->lite_list);
    if(u->vector_upl)release(4,u->vector_upl);
    upl_lock_destroy(u);release(1,u);
}
int main(void){
    for(unsigned io=0;io<=1;io++)
    for(unsigned cfg=0;cfg<=3;cfg++)
    for(unsigned ctx=0;ctx<=2;ctx++)
    for(unsigned output=0;output<2;output++)
    for(fail=0;fail<4;++fail){
        unsigned count=123;
        upl_t u=NULL;
        created=finished=tracked=0;
        int ret=(io?request1:request0)(cfg,ctx,output?&count:NULL,&u);
        bool shortage=fail==1 || (fail==2 && (io || (cfg&2))) ||
                      (fail==3 && CONFIG_IOSCHED && (cfg&1));
        if(shortage){
            assert(ret==KERN_RESOURCE_SHORTAGE && !u && !created && tracked==1);
            assert(finished==(ctx==1) && count==(output?0:123));
        }else{
            assert(ret==0 && u && u->ref_count==1 && created==1 && !tracked);
            dispose(u);
        }
        clean();
    }
    fail=1;assert(!vector_upl_create(12,4));clean();
    fail=0;upl_t v=vector_upl_create(12,100);
    assert(v && v->vector_upl->max_upls==64 && v->u_offset==12);
    dispose(v);clean();
    upl_t empty=upl_create(UPL_CREATE_INTERNAL|UPL_CREATE_LITE,0,0);
    assert(empty && !empty->lite_list);dispose(empty);clean();
    assert(messages>0 && messages<=8);
    printf("UPL CONFIG_IOSCHED=%d: 192 allocation, cleanup and propagation cases plus vectors OK\n",CONFIG_IOSCHED);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe=Path(tmp)/'upl'
    for iosched in (0,1):
        subprocess.run([os.environ.get('CC','clang'),'-std=gnu11',f'-DCONFIG_IOSCHED={iosched}',
                        '-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                        '-fno-sanitize-recover=all','-x','c','-','-o',exe],
                       text=True,input=code,check=True)
        subprocess.run([exe],check=True)
