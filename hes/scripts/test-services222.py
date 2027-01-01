"""Compile the actual scan against a controllable IORegistry iterator."""
from pathlib import Path
import tempfile,subprocess
src=Path("hes/display/reason222.inc").read_text()
a=src.index("    unsigned driver222=")
b=src.index("    const char *classes[]")
body=src[a:src.index("    Reason146 r;",a)]+src[b:src.index("#endif",b)]
code="""
#include <cassert>
#include <cstring>
unsigned mode,attempts,released,position;
constexpr int gIOServicePlane=1,kIORegistryIterateRecursively=2;
#define OSDynamicCast(type,obj) (obj)
constexpr int kIOServiceMatchedState=4,kIOServiceInactiveState=1;
unsigned refs;
struct OSSymbol {
    const char *name;
    static OSSymbol *withCString(const char *s){
        static OSSymbol symbol;
        if(mode==0)return nullptr;
        symbol.name=s;refs++;return &symbol;
    }
    void release()const{refs--;}
};
struct OSMetaClass {
    static bool getMetaClassWithName(const OSSymbol *s){
        return !strcmp(s->name,"IOResources") || !strcmp(s->name,"IOMapper");
    }
};
struct Entry {
    unsigned getState(){return mode==5?5:4;}
    bool metaCast(const char *name){
        return !strcmp(name,mode==2 && attempts==1?"IOMapper":"IOResources");
    }
} node;
struct IORegistryIterator {
    static IORegistryIterator *iterateOver(int plane,int flags){
        assert(plane==1 && flags==2);
        static IORegistryIterator it;
        attempts++;position=0;
        return mode==0?nullptr:&it;
    }
    Entry *getNextObject(){
        unsigned count=mode==3?4097:mode==4?0:mode==5?128:1;
        return position++<count?&node:nullptr;
    }
    bool isValid(){return mode!=1 && (mode!=2 || attempts>1);}
    void release(){released++;}
};
int main(){
    for(mode=0;mode<6;mode++){
        attempts=released=0;
""" + body + """
        unsigned expected[]={0x4000,0x4000,0x60c0,0x4000,0x6000,0x7fc0};
        assert(services222==expected[mode]);
        assert(!refs);
        assert(driver222==(mode==0?0x8000u:mode==2?0xe041u:0xc041u));
        assert(attempts==(mode==1?3u:mode==2?2u:1u));
        assert(released==(mode?attempts:0));
    }
}
"""
with tempfile.TemporaryDirectory() as d:
    exe=d+"/services"
    subprocess.run(["xcrun","clang++","-std=c++17","-Wall","-Werror","-x","c++","-","-o",exe],input=code,text=True,check=True)
    subprocess.run([exe],check=True)
print("D222 registry retry, partial discard, limit and release checks passed")
