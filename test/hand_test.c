// A try of genesis, never handed in: a handler without SA_RESTART, and a test that fails.
#include <signal.h>
static void none(int s) { (void)s; }
int main(void) {
    struct sigaction a = {.sa_handler = none};
    return sigaction(SIGALRM, &a, nullptr) == 0 ? 1 : 0;
}
