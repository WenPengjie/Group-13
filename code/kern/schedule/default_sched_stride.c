#include <defs.h>
#include <proc.h>
#include <assert.h>
#include <default_sched.h>

//lab6 function3 2511565
#define BIG_STRIDE 0x7FFFFFFFU

static int proc_stride_comp_f(void *a, void *b)
{
    struct proc_struct *p = le2proc(a, lab6_run_pool);
    struct proc_struct *q = le2proc(b, lab6_run_pool);
    int32_t delta = (int32_t)(p->lab6_stride - q->lab6_stride);
    if (delta != 0)
        return delta < 0 ? -1 : 1;
    return (p->pid > q->pid) - (p->pid < q->pid);
}

static void stride_init(struct run_queue *rq)
{
    rq->lab6_run_pool = NULL;
    rq->proc_num = 0;
    rq->max_time_slice = MAX_TIME_SLICE;
    rq->stride_floor = 0;
    rq->stride_started = 0;
}

static void stride_enqueue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(proc->rq == NULL);
    /* A new arrival or a sleeper rejoins at the current virtual time. */
    if (proc != current && rq->stride_started)
        proc->lab6_stride = rq->stride_floor;
    sched_refill_slice(rq, proc);
    rq->lab6_run_pool = skew_heap_insert(rq->lab6_run_pool, &proc->lab6_run_pool,
                                        proc_stride_comp_f);
    proc->rq = rq;
    rq->proc_num++;
}

static void stride_dequeue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(proc->rq == rq && rq->proc_num > 0);
    rq->lab6_run_pool = skew_heap_remove(rq->lab6_run_pool, &proc->lab6_run_pool,
                                        proc_stride_comp_f);
    skew_heap_init(&proc->lab6_run_pool);
    proc->rq = NULL;
    rq->proc_num--;
}

static struct proc_struct *stride_pick_next(struct run_queue *rq)
{
    if (rq->lab6_run_pool == NULL)
        return NULL;
    struct proc_struct *proc = le2proc(rq->lab6_run_pool, lab6_run_pool);
    rq->stride_floor = proc->lab6_stride;
    rq->stride_started = 1;
    uint32_t weight = proc->lab6_priority ? proc->lab6_priority : 1;
    uint32_t step = BIG_STRIDE / weight;
    proc->lab6_stride += step ? step : 1;
    /* schedule() removes this root before the next queue operation. */
    return proc;
}

static void stride_proc_tick(struct run_queue *rq, struct proc_struct *proc)
{
    sched_slice_tick(rq, proc);
}

struct sched_class stride_sched_class = {
    .name = "stride_scheduler", .init = stride_init, .enqueue = stride_enqueue,
    .dequeue = stride_dequeue, .pick_next = stride_pick_next, .proc_tick = stride_proc_tick,
};
