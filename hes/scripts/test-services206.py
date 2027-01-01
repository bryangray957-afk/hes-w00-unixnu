"""Exercise the kernel scan with failed, invalid, empty and populated iterators."""
from pathlib import Path
import tempfile,subprocess
src=Path("hes/display/reason206.inc").read_text()
body=src[src.index("    unsigned services206="):src.index("    Reason146 r;")]
code="""
#include <cassert>
unsigned slot, dictionaries, iterators, mode;
struct OSDictionary { void release(){--dictionaries;} } dictionary;
struct OSIterator {
    bool isValid(){return mode!=2;}
    void *getNextObject(){return mode==3?nullptr:this;}
    void release(){--iterators;}
} iterator;
struct IOService {
    static OSDictionary *serviceMatching(const char *){
        slot++;
        if(mode==0)return nullptr;
        dictionaries++;return &dictionary;
    }
    static OSIterator *getMatchingServices(OSDictionary *){
        if(mode==1)return nullptr;
        iterators++;return &iterator;
    }
};
int main(){
    for(mode=0;mode<5;mode++){
        slot=0;
""" + body + """
        assert(slot==7 && !dictionaries && !iterators);
        assert(services206==(mode<3?0x4000u:mode==3?0x7f80u:0x7fffu));
    }
}
"""
with tempfile.TemporaryDirectory() as d:
    exe=d+"/services"
    subprocess.run(["xcrun","clang++","-std=c++17","-Wall","-Werror","-x","c++","-","-o",exe],input=code,text=True,check=True)
    subprocess.run([exe],check=True)
print("D206 IOKit iterator and release checks passed")
