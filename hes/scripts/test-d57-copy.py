"""Run the D57 wrapper with simulated thread switches and full slots."""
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
unsigned hes_xpc_status(void) { return 25; }
struct bridge { void *(*OSEntitlements_asdict)(void *); struct {unsigned version;} TrustCache; struct {unsigned version; void *adjustContext;} OSEntitlements; };
static struct bridge *amfi;
''' + s[a:b] + r'''
static int calls;
static void *convert(void *obj) {
 calls++;
 assert(!strcmp(hes_copy_label(),calls==1?"D57 CD B9DC6A1C8A21 TC 0 OE 0 ADJ 0 EVT 19 RC 0":"D57 NO ACTIVE COPY"));
 thread=2;
 assert(!strcmp(hes_copy_label(),"D57 NO ACTIVE COPY"));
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
 assert(!strcmp(hes_copy_label(),"D57 NO ACTIVE COPY"));
 for(int i=0;i<16;i++)hes_copies[i].owner=i+3;
 assert(csblob_entitlements_dictionary_copy(&cs)==&cs && calls==2);
}
'''
with tempfile.TemporaryDirectory() as d:
 subprocess.run(['clang','-x','c','-Wall','-Werror','-o',d+'/test','-'],input=code,text=True,check=True)
 subprocess.run([d+'/test'],check=True)
print('D57 owner isolation, slot exhaustion, return value OK')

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
print('D57 xpcproxy event filtering and accumulation OK')
