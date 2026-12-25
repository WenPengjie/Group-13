/* Host-side scheduler checks. Use make check-sched on a 64-bit Linux host. */
#include <assert.h>
#include <default_sched.h>
#include <proc.h>

extern int puts(const char *);
extern int printf(const char *, ...);
extern void abort(void) __attribute__((noreturn));
struct proc_struct *current;

void __panic(const char *file, int line, const char *fmt, ...)
{
    puts(file);
    abort();
}

static void check_rr(void)
{
    struct sched_class *rr = &default_sched_class;
    struct run_queue rq = {0};
    struct proc_struct a = {0}, b = {0};
    list_init(&a.run_link);
    list_init(&b.run_link);
    rr->init(&rq);
    assert(rr->pick_next(&rq) == NULL);
    a.time_slice = 2;
    b.time_slice = MAX_TIME_SLICE + 1;
    rr->enqueue(&rq, &a);
    rr->enqueue(&rq, &b);
    assert(a.time_slice == 2 && b.time_slice == MAX_TIME_SLICE);
    assert(rr->pick_next(&rq) == &a);
    rr->dequeue(&rq, &a);
    rr->proc_tick(&rq, &a);
    assert(a.time_slice == 1 && !a.need_resched);
    rr->proc_tick(&rq, &a);
    rr->proc_tick(&rq, &a);
    assert(a.time_slice == 0 && a.need_resched);
    rr->enqueue(&rq, &a);
    assert(rr->pick_next(&rq) == &b && a.time_slice == MAX_TIME_SLICE);
    rr->dequeue(&rq, &b);
    rr->dequeue(&rq, &a);
    assert(rq.proc_num == 0 && a.rq == NULL && list_empty(&a.run_link));
    puts("RR: empty, FIFO order, leftover/refilled slice and zero tick PASS");
}

static void check_stride(void)
{
    struct sched_class *sc = &stride_sched_class;
    struct run_queue rq = {0};
    struct proc_struct a = {0}, b = {0};
    sc->init(&rq);
    assert(sc->pick_next(&rq) == NULL);
    a.lab6_stride = 0xfffffffeU;
    b.lab6_stride = 2;
    b.lab6_priority = 0xffffffffU;
    sc->enqueue(&rq, &b);
    sc->enqueue(&rq, &a);
    assert(sc->pick_next(&rq) == &a && a.lab6_stride == 0x7ffffffdU);
    sc->dequeue(&rq, &a);
    assert(sc->pick_next(&rq) == &b && b.lab6_stride == 3);
    sc->dequeue(&rq, &b);
    assert(rq.lab6_run_pool == NULL && rq.proc_num == 0 && a.rq == NULL);
    a.lab6_stride = 0;  /* a returns after sleeping through the wrap */
    sc->enqueue(&rq, &a);
    assert(a.lab6_stride == rq.stride_floor && a.lab6_stride == 2);
    sc->dequeue(&rq, &a);
    puts("Stride: wrap order, zero/maximum weight and returning sleeper PASS");
}

/* Model priority.c: the first dispatch precedes the child's setpriority. */
static void check_stride_shares(void)
{
    struct sched_class *sc = &stride_sched_class;
    struct run_queue rq = {0};
    struct proc_struct jobs[5] = {0};
    unsigned int count[5] = {0};
    sc->init(&rq);
    for (int i = 0; i < 5; i++) {
        jobs[i].pid = i + 3;
        jobs[i].lab6_priority = 1;
        sc->enqueue(&rq, &jobs[i]);
    }

    for (int round = 1; round <= 400; round++) {
        current = sc->pick_next(&rq);
        assert(current != NULL);
        sc->dequeue(&rq, current);
        int i = current->pid - 3;
        assert(i >= 0 && i < 5 && current == &jobs[i]);
        count[i]++;
        current->lab6_priority = i + 1;
        current->need_resched = 0;
        for (int t = 0; t < MAX_TIME_SLICE; t++)
            sc->proc_tick(&rq, current);
        assert(current->need_resched && current->time_slice == 0);
        sc->enqueue(&rq, current);
        assert(rq.proc_num == 5);
        if (round == 40 || round == 400)
            printf("Stride %d slices: %u %u %u %u %u\n", round,
                   count[0], count[1], count[2], count[3], count[4]);
    }
    /* Each job should be within two slices of its ideal long-run share. */
    for (int i = 0; i < 5; i++) {
        int error = (int)count[i] * 15 - 400 * (i + 1);
        assert(error >= -30 && error <= 30);
    }
    current = NULL;
}

int main(void)
{
    check_rr();
    check_stride();
    check_stride_shares();
    return 0;
}
