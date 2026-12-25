#include <ulib.h>
#include <stdio.h>

#define JOBS 3

/* A tick is 10 ms. Child exit status carries two timestamps to the parent,
 * so console output cannot change another job's completion measurements. */
static void batch(const char *name, const unsigned int work[JOBS])
{
    int pid[JOBS];
    unsigned int arrival[JOBS];
    for (int i = 0; i < JOBS; i++) {
        set_burst_hint(work[i]);
        arrival[i] = gettime_msec();
        pid[i] = fork();
        assert(pid[i] >= 0);
        if (pid[i] == 0) {
            unsigned int response = gettime_msec() - arrival[i];
            while (cpu_ticks() < work[i])
                asm volatile("nop");
            unsigned int turnaround = gettime_msec() - arrival[i];
            assert(response < 32768 && turnaround < 65536);
            exit((response << 16) | turnaround);
        }
    }
    unsigned int sum_r = 0, sum_t = 0, max_r = 0;
    for (int i = 0; i < JOBS; i++) {
        int result;
        assert(waitpid(pid[i], &result) == 0 && result >= 0);
        unsigned int response = (unsigned int)result >> 16;
        unsigned int turnaround = result & 0xffff;
        sum_r += response;
        sum_t += turnaround;
        if (response > max_r)
            max_r = response;
        cprintf("%s job=%d cpu_ticks=%d response_ms=%d turnaround_ms=%d\n",
                name, i, work[i], response, turnaround);
    }
    cprintf("%s sum_response_ms=%d sum_turnaround_ms=%d max_response_ms=%d n=%d\n",
            name, sum_r, sum_t, max_r, JOBS);
}

int main(void)
{
    const unsigned int mixed[JOBS] = {24, 4, 12};
    const unsigned int equal[JOBS] = {10, 10, 10};
    batch("mixed", mixed);
    batch("equal", equal);
    return 0;
}
