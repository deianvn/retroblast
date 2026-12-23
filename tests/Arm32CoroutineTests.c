#include "libco.h"

#include <stdio.h>
#include <stdlib.h>

static cothread_t caller;
static cothread_t worker;
static unsigned switches;
static volatile double caller_low = 123.25;
static volatile double caller_high = -42.5;
static volatile double worker_low = 7.5;
static volatile double worker_high = -19.25;

static void run_worker(void) {
    register double low __asm__("d8") = 7.5;
    register double high __asm__("d15") = -19.25;
    for (;;) {
        __asm__ volatile("" : "+w"(low), "+w"(high));
        ++switches;
        co_switch(caller);
        __asm__ volatile("" : "+w"(low), "+w"(high));
        if (low != worker_low || high != worker_high) {
            fputs("Coroutine floating-point registers were corrupted\n", stderr);
            exit(EXIT_FAILURE);
        }
    }
}

int main(void) {
    caller = co_active();
    worker = co_create(256 * 1024, run_worker);
    if (!worker) {
        fputs("Could not allocate coroutine\n", stderr);
        return EXIT_FAILURE;
    }
    for (unsigned i = 1; i <= 1000; ++i) {
        register double low __asm__("d8") = 123.25;
        register double high __asm__("d15") = -42.5;
        __asm__ volatile("" : "+w"(low), "+w"(high));
        co_switch(worker);
        __asm__ volatile("" : "+w"(low), "+w"(high));
        if (low != caller_low || high != caller_high) {
            fputs("Caller floating-point registers were corrupted\n", stderr);
            return EXIT_FAILURE;
        }
        if (switches != i) {
            fputs("Coroutine did not return to its caller\n", stderr);
            return EXIT_FAILURE;
        }
    }
    co_delete(worker);
    puts("ARM32 coroutine switches passed");
    return EXIT_SUCCESS;
}
