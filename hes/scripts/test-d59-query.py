"""Check signed single-key lookup and legacy fallback using the built source."""
from pathlib import Path
import subprocess,tempfile
src=next(Path('upstream/out/hes').glob('*/*/tree/.cache/xnu-work/iokit/Kernel/IOUserClient.cpp')).read_text()
start=src.index('OSObject *\nIOUserClient::copyClientEntitlementVnode(')
fn=src[start:src.index('\nbool\nIOUserClient::init()',start)].replace('IOUserClient::','')
assert 'D59:' in fn
code=r'''
#include <cassert>
#include <cstring>
#include <sys/types.h>
using kern_return_t=int;
enum {KERN_SUCCESS=0,KERN_NOT_FOUND=56};
struct vnode {} node;
struct cs_blob {} signature;
struct OSObject { int refs=1; void retain(){refs++;} } yes, no;
static int calls, legacy, status;
static OSObject *answer;
struct OSDictionary {
 OSObject *getObject(const char *) {return &no;}
 void release() {}
} dict;
static OSDictionary *copyClientEntitlementsVnode(vnode*,off_t){legacy++;return &dict;}
static cs_blob *csvnode_get_blob(vnode *v,off_t offset){assert(v==&node);return offset==42?&signature:nullptr;}
static void *csblob_os_entitlements_get(cs_blob *b){return b;}
static int query(const void *b,const char *key,void **obj){
 assert(b==&signature&&!strcmp(key,"key")); calls++; *obj=answer;return status;
}
struct API { struct {int version; decltype(&query) copyEntitlementAsOSObject;} OSEntitlements; } api={{2,query}}, *amfi=&api;
''' + fn + r'''
int main(){
 auto lookup=[](){return copyClientEntitlementVnode(&node,42,"key");};
 answer=&yes; assert(lookup()==&yes && yes.refs==1);
 answer=&no; assert(lookup()==&no && no.refs==1);
 status=KERN_NOT_FOUND;answer=nullptr;assert(!lookup()&&!legacy);
 status=5;assert(lookup()==&no && legacy==1);
 status=0;assert(lookup()==&no && legacy==2);
 api.OSEntitlements.version=1;assert(lookup()==&no && legacy==3);
 api.OSEntitlements.version=2;assert(copyClientEntitlementVnode(&node,43,"key")==&no);
 api.OSEntitlements.copyEntitlementAsOSObject=nullptr;assert(lookup()==&no);
 assert(calls==5 && legacy==5 && no.refs==6);
}
'''
with tempfile.TemporaryDirectory() as d:
 subprocess.run(['clang++','-std=c++17','-x','c++','-Wall','-Werror','-o',d+'/check','-'],input=code,text=True,check=True)
 subprocess.run([d+'/check'],check=True)
print('D59 signed values, missing key, references and fallback OK')
