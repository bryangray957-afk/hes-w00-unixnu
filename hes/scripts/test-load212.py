"""Run the device load sequence for every starting state and failure mask."""
from pathlib import Path
import tempfile,subprocess
s=Path('hes/display/reason212.inc').read_text()
body=s[s.index("    unsigned loads212="):s.index("    nubStage212=hes_publish_dwc3();")-len("#ifndef HES212_HOST\n")]
code="""
#include <cassert>
#include <cstring>
#define IOLog(...) ((void)0)
unsigned loaded,fail,calls;
unsigned bit(const char *id){
 if(!strcmp(id,"com.apple.iokit.IOUSBDeviceFamily"))return 1;
 if(!strcmp(id,"com.apple.driver.AppleUSBXDCI"))return 2;
 assert(!strcmp(id,"com.apple.iokit.IOUSBHostFamily"));return 4;
}
unsigned OSKextGetLoadTagForIdentifier(const char *id){return loaded&bit(id)?1:~0u;}
int OSKextLoadKextWithIdentifier(const char *id){
 unsigned b=bit(id);
 assert(!(loaded&b) && !(calls&b));calls|=b;
 if(fail&b)return 1;
 loaded|=b;return 0;
}
int main(){
 for(unsigned start=0;start<8;start++)for(fail=0;fail<8;fail++){
 loaded=start;calls=0;
""" + body + """
 assert(calls==(7^start));
 assert(loads212==(0xa00|start|((fail&~start)<<3)|((start|(7^fail))<<6)));
 }}
"""
with tempfile.TemporaryDirectory() as d:
    exe=d+"/load"
    subprocess.run(["xcrun","clang++","-std=c++17","-Wall","-Werror","-x","c++","-","-o",exe],input=code,text=True,check=True)
    subprocess.run([exe],check=True)
print("D212 64 load scenarios passed")
