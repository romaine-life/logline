// A try of genesis's builder, never handed in: a file that another thread makes and takes away as it is looked at.
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <sys/stat.h>
#include <unistd.h>
static atomic_bool done;
static void *makes(void *x) {
    while (!done) {
        int f = open("race.tmp", O_CREAT | O_WRONLY, 0600);
        close(f);
        unlink("race.tmp");
    }
    return x;
}
int main(void) {
    pthread_t t;
    struct stat s;
    int seen = 0;
    if (pthread_create(&t, nullptr, makes, nullptr) != 0) { return 1; }
    for (int i = 0; i < 20000; i++) { seen += stat("race.tmp", &s) == 0; }
    done = true;
    pthread_join(t, nullptr);
    return seen < 0;
}
