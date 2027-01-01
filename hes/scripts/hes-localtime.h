// M6 ships the Pacific default on the temporary Data volume. Only replace
// that exact root-owned link, before login. Keep the system zoneinfo tree.
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <stdio.h>

static int hes_zone_matches(int dir, const char *name, uid_t owner, const char *target) {
    struct stat st;
    char link[96];
    if (fstatat(dir, name, &st, AT_SYMLINK_NOFOLLOW) || !S_ISLNK(st.st_mode) ||
        st.st_uid != owner || st.st_nlink != 1) return 0;
    ssize_t n = readlinkat(dir, name, link, sizeof link);
    return n == (ssize_t)strlen(target) && !memcmp(link, target, (size_t)n);
}

static int hes_localtime(const char *directory, uid_t owner) {
    const char *seed = "/var/db/timezone/zoneinfo/US/Pacific";
    const char *zone = "/var/db/timezone/zoneinfo/Asia/Shanghai";
    const char *stage = ".hes-localtime.tmp";
    int dir = open(directory, O_RDONLY | O_DIRECTORY | O_NOFOLLOW_ANY | O_CLOEXEC);
    if (dir < 0) return 0;
    struct stat st;
    int ok = 0;
    if (fstat(dir, &st) || st.st_uid != owner || (st.st_mode & 0022)) goto done;
    if (hes_zone_matches(dir, "localtime", owner, zone)) {
        ok = 1;
        goto done;
    }
    if (!hes_zone_matches(dir, "localtime", owner, seed) || symlinkat(zone, dir, stage))
        goto done;
    ok = hes_zone_matches(dir, stage, owner, zone) &&
         hes_zone_matches(dir, "localtime", owner, seed) &&
         !renameat(dir, stage, dir, "localtime");
    if (!ok) unlinkat(dir, stage, 0);
done:
    close(dir);
    return ok;
}
