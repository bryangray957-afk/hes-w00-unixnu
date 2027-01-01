#include <assert.h>
#include "../scripts/hes-localtime.h"

int main(int argc, char **argv) {
    assert(argc == 2 && !chdir(argv[1]));
    const uid_t owner = getuid();
    const char *seed = "/var/db/timezone/zoneinfo/US/Pacific";
    const char *zone = "/var/db/timezone/zoneinfo/Asia/Shanghai";
    assert(!hes_localtime(".", owner));
    assert(!symlink(seed, "localtime"));
    assert(!hes_localtime(".", owner+1));
    assert(!symlink(".", "alias") && !hes_localtime("alias", owner));
    assert(!chmod(".", 0777) && !hes_localtime(".", owner) && !chmod(".", 0700));
    assert(!symlink("keep", ".hes-localtime.tmp") && !hes_localtime(".", owner));
    assert(hes_zone_matches(AT_FDCWD, ".hes-localtime.tmp", owner, "keep"));
    assert(!unlink(".hes-localtime.tmp"));
    assert(hes_zone_matches(AT_FDCWD, "localtime", owner, seed));
    assert(hes_localtime(".", owner) && hes_localtime(".", owner));
    assert(hes_zone_matches(AT_FDCWD, "localtime", owner, zone));
    assert(!unlink("localtime") && !symlink("/var/db/timezone/zoneinfo/Asia/Tokyo", "localtime"));
    assert(!hes_localtime(".", owner));
    assert(!unlink("localtime") && !symlink("/var/db/timezone/zoneinfo/US/Pacific-extra", "localtime"));
    assert(!hes_localtime(".", owner));
    assert(!unlink("localtime"));
    int fd = open("localtime", O_CREAT | O_EXCL | O_RDWR, 0600);
    assert(fd >= 0 && !close(fd) && !hes_localtime(".", owner));
    puts("HES M6 RAM time zone, permissions, links, conflicts and repeat OK");
}
