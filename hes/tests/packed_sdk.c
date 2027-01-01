// Decode the HES release with the board's firmware SDK and scratch limit.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "LzmaDec.h"
typedef uint8_t UINT8;
typedef uint32_t UINT32;
static UINT32 ReadUnaligned32(const UINT32 *p) {
    UINT32 v;
    memcpy(&v,p,sizeof(v));
    return v;
}
static void WriteUnaligned32(UINT32 *p,UINT32 v) {
    memcpy(p,&v,sizeof(v));
}
#include "../scripts/hes-bcj.h"
static size_t used;
static void *reserve(ISzAllocPtr p, size_t n) {
    (void)p;
    assert(n<=65536-used);
    used+=n;
    return malloc(n);
}
static void discard(ISzAllocPtr p,void *data) {(void)p; free(data);}
static Byte input[5<<20], actual[4<<20], expected[4<<20];
int main(int argc,char **argv) {
    assert(argc==3);
    FILE *img=fopen(argv[1],"rb"),*fat=fopen(argv[2],"rb");
    const long start=0x102000;
    assert(img && fat && !fseek(img,start,SEEK_SET));
    assert(fread(input,1,24,img)==24);
    int bcj=!memcmp(input,"HESBCJA1",8);
    assert(bcj || !memcmp(input,"HESLZMA1",8));
    uint64_t logical;
    UInt32 chunk,count;
    memcpy(&logical,input+8,sizeof(logical));
    memcpy(&chunk,input+16,sizeof(chunk));
    memcpy(&count,input+20,sizeof(count));
    assert(sizeof(UInt32)==4 && (count==48 || count==56));
    assert(chunk==sizeof(actual) && logical==(uint64_t)count*chunk);
    UInt32 directory[112];
    assert(fread(directory,sizeof(UInt32),count*2,img)==count*2);
    UInt32 cursor=24+count*8;
    ISzAlloc allocator={reserve,discard};
    for(unsigned i=0;i<count*2;i+=2){
        UInt32 n=directory[i+1];
        int filtered=bcj && (n & 0x80000000u);
        if(filtered)n &= 0x7fffffffu;
        assert(directory[i]==cursor);
        assert(n>13 && n<=sizeof(input) && !fseek(img,start+directory[i],SEEK_SET));
        cursor=(cursor+n+7)&~7u;
        assert(fread(input,1,n,img)==n);
        SizeT len=sizeof(actual), encoded=n-13;
        ELzmaStatus status;
        used=0;
        assert(LzmaDecode(actual,&len,input+13,&encoded,input,5,LZMA_FINISH_END,&status,&allocator)==SZ_OK);
        assert(len==sizeof(actual));
        if(filtered)HesUndoArm64Bcj(actual,(UINT32)len);
        assert(fread(expected,1,len,fat)==len && !memcmp(actual,expected,len));
    }
    assert(fgetc(fat)==EOF && !ferror(fat));
    printf("Firmware SDK decoded all %u chunks with 64 KiB scratch, exact %u MiB payload match\n",
           (unsigned)count,(unsigned)(logical>>20));
    fclose(img);
    fclose(fat);
}
