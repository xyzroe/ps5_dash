/* SPDX-License-Identifier: GPL-3.0-or-later */
/* host test helper (tests/instance.sh): a parent process carrying a peer name (ps5-dash-probe) that runs the real
   copy as its child and waits, like a loader/wrapper. The child must never signal it. */
#include <sys/wait.h>
#include <unistd.h>
int main(int argc, char **argv) {
    if (argc < 2) return 2;
    pid_t c = fork();
    if (c == 0) { execv(argv[1], argv + 1); _exit(127); }
    int st = 0;
    while (waitpid(c, &st, 0) < 0) {}
    pause();   /* stay alive after the child: the test checks we were not signalled */
    return 0;
}
