"""Exercise the actual D185 profile predicate without device access."""
from pathlib import Path
import subprocess

source = (Path(__file__).parents[1]/"display/reason185.inc").read_text()
predicate = source[source.index("const bool inactivePair"):source.index("fw=arg(")]
test = """
#include <cassert>
bool blockedByProfile(unsigned retained, unsigned modes) {
    bool blocked=true;
""" + predicate + """
    return blocked;
}
int main() {
    constexpr unsigned r=0x52001001u, m=0x54849849u;
    assert(!blockedByProfile(r,m));
    for(unsigned i=0;i<32;i++) {
        assert(blockedByProfile(r^(1u<<i),m));
        assert(blockedByProfile(r,m^(1u<<i)));
    }
    assert(!blockedByProfile(0x52000000,0x54043043));
    assert(blockedByProfile(0x52000000,0x54041043));
    assert(blockedByProfile(0x52000000,0x54043041));
    assert(blockedByProfile(~0u,~0u));
}
"""
binary = Path("private/d185-work/test-profile")
subprocess.run(["xcrun","clang++","-std=c++17","-Wall","-Werror","-x","c++","-","-o",binary],input=test,text=True,check=True)
subprocess.run([binary],check=True)
print("D185 profile and 64 single-bit mutations passed")
