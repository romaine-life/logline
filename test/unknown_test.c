// A try of genesis's builder, never handed in: a flag that no one knows.
#define _GNU_SOURCE
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
int main(void) {
    struct statx sx;
    return syscall(SYS_statx, AT_FDCWD, "testdata", 0x8000, 0, &sx) == 0;
}
