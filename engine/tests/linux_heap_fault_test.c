// From engine on x86-64 Linux:
// cc -O2 -ffunction-sections -fdata-sections -Iruntime tests/linux_heap_fault_test.c
//    runtime/platform/linux.c -Wl,--gc-sections -pthread -ldl -o /tmp/heap-test
#include "platform/platform.h"
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

static volatile unsigned char *page;
static volatile sig_atomic_t mode, hits;
enum { READ_FIRST, WRITE_FIRST, THAW, UNMAPPED, FETCH, RAISED, DECLINE };

static int resolve(uint64_t addr, int write) {
    if (addr != (uintptr_t)page || hits++ || (mode >= UNMAPPED && mode != DECLINE)) _exit(10);
    if (write != (mode == WRITE_FIRST || mode == THAW)) _exit(11);
    if (mode == DECLINE) return 0;
    if (mprotect((void *)page, 4096, PROT_READ | PROT_WRITE)) _exit(12);
    errno = EIO;
    return 1;
}

static void crash(const PlatCrash *c) {
    (void)c;
    _exit(mode >= UNMAPPED && hits == (mode == DECLINE) ? 0 : 13);
}

static void run(int test) {
    mode = test;
    alarm(3);
    plat_mem_fault_hook(resolve);
    plat_crash_hook(crash);
    page = mmap(NULL, 4096, test == THAW ? PROT_READ : PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (page == MAP_FAILED) _exit(14);
    if (test == UNMAPPED && munmap((void *)page, 4096)) _exit(15);
    errno = EAGAIN;
    if (test == FETCH) ((void (*)(void))page)();
    else if (test == RAISED) raise(SIGSEGV);
    else if (test == WRITE_FIRST || test == THAW) *page = 42;
    else if (*page != 0) _exit(16);
    if (errno != EAGAIN) _exit(18);
    _exit(test <= THAW && hits == 1 && *page == (test == READ_FIRST ? 0 : 42) ? 0 : 17);
}

int main(void) {
    int failed = 0;
    for (int i = READ_FIRST; i <= DECLINE; ++i) {
        pid_t pid = fork();
        if (!pid) run(i);
        int status;
        if (pid < 0 || waitpid(pid, &status, 0) != pid) return 2;
        if (!WIFEXITED(status) || WEXITSTATUS(status)) {
            fprintf(stderr, "fault case %d failed, status %#x\n", i, status);
            failed = 1;
        }
    }
    return failed;
}
