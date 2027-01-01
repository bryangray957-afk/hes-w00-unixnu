"""Run the D58 wrapper with simulated thread switches and full slots."""
from pathlib import Path
import subprocess, tempfile
s=next(Path('upstream/out/hes').glob('*/*/tree/.cache/xnu-work/bsd/kern/kern_cs.c')).read_text()
a=s.index('struct hes_copy_slot {')
b=s.index('OS_NORETURN',a)
code=r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <arpa/inet.h>
#include <stdlib.h>
#define panic(x) abort()
static uintptr_t thread = 1;
#define current_thread() thread
typedef struct blob { uint32_t magic, length; } CS_GenericBlob;
struct cs_blob {  unsigned char csb_cdhash[6]; void *csb_entitlements; struct blob *csb_entitlements_blob, *csb_der_entitlements_blob; unsigned csb_reconstituted; };
unsigned hes_object_event(const struct cs_blob *b, unsigned e, unsigned *c) { if(c)*c=0; return 11; }
unsigned hes_xpc_status(void) { return 25; }
struct bridge { void *(*OSEntitlements_asdict)(void *); struct {unsigned version;} TrustCache; struct {unsigned version; void *adjustContext;} OSEntitlements; };
static struct bridge *amfi;
''' + s[a:b] + r'''
static int calls;
static void *convert(void *obj) {
 static const char *const labels[]={
    "D58 CD B9DC6A1C8A21 BLOB EVT 19 OBJ 0B OK 0",
    "D58 CD B9DC6A1C8A21 VNODE EVT 19 OBJ 0B OK 0",
    "D58 CD B9DC6A1C8A21 PROC EVT 19 OBJ 0B OK 0",
    "D58 NO ACTIVE COPY",
 };
 assert(calls<4 && !strcmp(hes_copy_label(),labels[calls]));
 calls++;
 thread=2;
 assert(!strcmp(hes_copy_label(),"D58 NO ACTIVE COPY"));
 thread=1;
 return obj;
}
int main(void) {
 struct bridge api={convert};
 amfi=&api;
 struct blob x={0,htonl(8)}, d={0,htonl(4097)};
 struct cs_blob cs={{0xb9,0xdc,0x6a,0x1c,0x8a,0x21},NULL,&x,&d};
 assert(!csblob_entitlements_dictionary_copy(&cs) && !calls);
 cs.csb_entitlements=&cs;
 assert(csblob_entitlements_dictionary_copy(&cs)==&cs);
 assert(hes_copy_dictionary(&cs,"VNODE")==&cs);
 assert(hes_copy_dictionary(&cs,"PROC")==&cs);
 assert(!strcmp(hes_copy_label(),"D58 NO ACTIVE COPY"));
 for(int i=0;i<16;i++)hes_copies[i].owner=i+3;
 assert(csblob_entitlements_dictionary_copy(&cs)==&cs && calls==4);
}
'''
with tempfile.TemporaryDirectory() as d:
 subprocess.run(['clang','-x','c','-Wall','-Werror','-o',d+'/test','-'],input=code,text=True,check=True)
 subprocess.run([d+'/test'],check=True)
print('D58 owner isolation, slot exhaustion, return value OK')

source = next(Path('upstream/out/hes').glob('*/*/tree/.cache/xnu-work/bsd/kern/ubc_subr.c')).read_text()
events = source[source.index('static unsigned hes_xpc_events;'):source.index('/**\n * Accelerate entitlements for a code signature')]
code = '''
#include <assert.h>
#include <string.h>
struct cs_blob { unsigned char csb_cdhash[20]; };
''' + events + '''
int main(void) {
    struct cs_blob xpc = {{0xb9,0xdc,0x6a,0x1c,0x8a,0x21}};
    struct cs_blob other = {{0}};
    hes_xpc_note(&other, 32);
    assert(0 == hes_xpc_status());
    hes_xpc_note(&xpc, 1);
    hes_xpc_note(&xpc, 8);
    hes_xpc_note(&xpc, 16);
    hes_xpc_note(&xpc, 16);
    assert(0x19 == hes_xpc_status());
}
'''
with tempfile.TemporaryDirectory() as d:
    subprocess.run(['clang','-x','c','-Wall','-Werror','-o',d+'/test','-'],input=code,text=True,check=True)
    subprocess.run([d+'/test'],check=True)
print('D58 xpcproxy event filtering and accumulation OK')

tracking = source[source.index('struct hes_lifecycle {'):source.index('/* D57: cumulative')]
code = '''
#include <assert.h>
#include <stdint.h>
#include <string.h>
struct cs_blob { unsigned char csb_cdhash[20]; void *csb_entitlements; };
''' + tracking + '''
int main(void) {
    int objects[17];
    unsigned count = 99;
    struct cs_blob a = {{0xb9,0xdc,0x6a,0x1c,0x8a,0x21},objects};
    struct cs_blob b = a;
    b.csb_entitlements = objects+1;
    hes_object_event(&a,1,NULL);
    hes_object_event(&a,2,NULL);
    hes_object_event(&a,8,NULL);
    assert(11 == hes_object_event(&a,0,&count) && !count);
    hes_object_event(&a,16,NULL);
    assert(27 == hes_object_event(&a,0,&count) && count==1);
    hes_object_event(&b,8,NULL);
    assert(8 == hes_object_event(&b,0,&count) && !count);
    for (int i=2;i<=16;i++) {
        b.csb_entitlements = objects+i;
        hes_object_event(&b,1,NULL);
    }
    assert(!hes_object_event(&b,0,&count) && !count);
    assert(27 == hes_object_event(&a,0,&count) && count==1);
}
'''
with tempfile.TemporaryDirectory() as d:
    subprocess.run(['clang','-x','c','-Wall','-Werror','-o',d+'/test','-'],input=code,text=True,check=True)
    subprocess.run([d+'/test'],check=True)
print('D58 object correlation, independent counters, full table OK')
