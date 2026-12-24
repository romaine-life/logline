// A try of genesis's builder, never handed in: flags that change which file a call means.
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdio.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
#define DO(x) if (!(x)) { printf("line %d\n", __LINE__); bad = 1; }
int main(void) {
    int bad = 0, i = inotify_init1(0), f;
    struct statx sx;
    char b = 0, proc[64];
    DO(symlink("testdata/golden.json", "s") == 0);
    DO(inotify_add_watch(i, "s", IN_OPEN | IN_DONT_FOLLOW) >= 0); // the link alone
    DO(statx(AT_FDCWD, "s", AT_SYMLINK_NOFOLLOW | AT_STATX_DONT_SYNC | AT_NO_AUTOMOUNT, STATX_SIZE, &sx) == 0);
    DO(open("s", O_RDWR | O_CREAT | O_EXCL, 0600) < 0); // not followed
    DO(symlink("nowhere", "t") == 0);
    DO(open("t", O_RDWR | O_CREAT | O_EXCL, 0600) < 0); // nothing about nowhere
    DO(open("absent", O_PATH | O_CREAT, 0600) < 0);     // n absent, and no w
    DO((f = open(".", O_TMPFILE | O_RDWR, 0600)) >= 0);
    (void)snprintf(proc, sizeof proc, "/proc/self/fd/%d", f);
    DO(linkat(AT_FDCWD, proc, AT_FDCWD, "tmpfile", AT_SYMLINK_FOLLOW) == 0);
    DO(mkdir("dir", 0700) == 0 && unlinkat(AT_FDCWD, "dir", AT_REMOVEDIR) == 0);
    DO(syscall(SYS_renameat2, AT_FDCWD, "tmpfile", AT_FDCWD, "moved", 1) == 0); // RENAME_NOREPLACE
    DO((f = open("testdata/redact.json", O_RDONLY)) >= 0);
    (void)snprintf(proc, sizeof proc, "/proc/self/fd/%d", f);
    DO(linkat(AT_FDCWD, proc, AT_FDCWD, "h", AT_SYMLINK_FOLLOW) == 0); // r redact.json stays
    DO((f = open("h", O_RDONLY)) >= 0 && read(f, &b, 1) == 1);
    unlink("h"); unlink("moved"); unlink("s"); unlink("t");
    return bad;
}
