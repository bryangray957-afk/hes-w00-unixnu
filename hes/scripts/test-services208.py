"""Compile the actual scan against a controllable IORegistry iterator."""
from pathlib import Path
import tempfile,subprocess
src=Path("hes/display/reason208.inc").read_text()
body=src[src.index("    unsigned services208="):src.index("    Reason146 r;")]
code="""
#include <cassert>
#include <cstring>
unsigned mode,attempts,released,position;
constexpr int gIOServicePlane=1,kIORegistryIterateRecursively=2;
struct Entry {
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
        assert(services208==expected[mode]);
        assert(attempts==(mode==1?3u:mode==2?2u:1u));
        assert(released==(mode?attempts:0));
    }
}
"""
with tempfile.TemporaryDirectory() as d:
    exe=d+"/services"
    subprocess.run(["xcrun","clang++","-std=c++17","-Wall","-Werror","-x","c++","-","-o",exe],input=code,text=True,check=True)
    subprocess.run([exe],check=True)
print("D208 registry retry, partial discard, limit and release checks passed")
