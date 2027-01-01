// Pass only the private scratch copy made by test-daily.sh.
#include <assert.h>
#include <stdio.h>
#include "../scripts/retire-controls.h"
int main(int argc,char **argv){
    assert(argc==2 && !chdir(argv[1]));
    const char *app="平板控制.app";
    assert(!rename(app,"saved") && !symlink("saved",app));
    assert(!hes_retire_controls(".",getuid()) && !unlink(app) && !rename("saved",app));
    assert(!symlink("not-a-bundle","平板控制.app/extra"));
    assert(!hes_retire_controls(".",getuid()) && !unlink("平板控制.app/extra"));
    const char *bin="平板控制.app/Contents/MacOS/HesControls";
    assert(!link(bin,"hard") && !hes_retire_controls(".",getuid()) && !unlink("hard"));
    assert(!rename(bin,"original") && !symlink("../../../original",bin));
    assert(!hes_retire_controls(".",getuid()) && !unlink(bin) && !rename("original",bin));
    int fd=open(bin,O_RDWR);unsigned char v=0,b;
    assert(fd>=0 && pread(fd,&v,1,42)==1);
    b=v^1;
    assert(pwrite(fd,&b,1,42)==1 && !hes_retire_controls(".",getuid()));
    assert(pwrite(fd,&v,1,42)==1 && !close(fd));
    assert(!hes_retire_controls(".",getuid()+1));
    assert(hes_retire_controls(".",getuid()) && access(app,F_OK));
    assert(!hes_retire_controls(".",getuid()));
    puts("HES M6 RAM-only panel retirement, identity, ownership, links, extra files and repeat OK");
}
