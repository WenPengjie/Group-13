#include <defs.h>
#include <list.h>
#include <proc.h>
#include <assert.h>
#include <default_sched.h>

//lab6 function2 2511955
static void RR_init(struct run_queue *rq)
{
    list_init(&rq->run_list);
    rq->proc_num = 0;
    rq->max_time_slice = MAX_TIME_SLICE;
    rq->min_vruntime = 0;
}

void sched_refill_slice(struct run_queue *rq, struct proc_struct *proc)
{
    if (proc->time_slice <= 0 || proc->time_slice > rq->max_time_slice)
        proc->time_slice = rq->max_time_slice;
}

static void insert_before(struct run_queue *rq, list_entry_t *pos,
                          struct proc_struct *proc)
{
    assert(proc->rq == NULL && list_empty(&proc->run_link));
    list_add_before(pos, &proc->run_link);
    proc->rq = rq;
    rq->proc_num++;
}

static void RR_enqueue(struct run_queue *rq, struct proc_struct *proc)
{
    sched_refill_slice(rq, proc);
    insert_before(rq, &rq->run_list, proc);
}

static void RR_dequeue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(proc->rq == rq && rq->proc_num > 0 && !list_empty(&proc->run_link));
    list_del_init(&proc->run_link);
    proc->rq = NULL;
    rq->proc_num--;
}

static struct proc_struct *RR_pick_next(struct run_queue *rq)
{
    if (list_empty(&rq->run_list))
        return NULL;
    return le2proc(list_next(&rq->run_list), run_link);
}

void sched_slice_tick(struct run_queue *rq, struct proc_struct *proc)
{
    if (proc->time_slice > 0)
        proc->time_slice--;
    if (proc->time_slice == 0)
        proc->need_resched = 1;
}

static void RR_proc_tick(struct run_queue *rq, struct proc_struct *proc)
{
    sched_slice_tick(rq, proc);
}

struct sched_class default_sched_class = {
    .name = "RR_scheduler", .init = RR_init, .enqueue = RR_enqueue,
    .dequeue = RR_dequeue, .pick_next = RR_pick_next, .proc_tick = RR_proc_tick,
};

// Challenge 1: FIFO and non-preemptive SJF yield only on a voluntary switch.
static void batch_tick(struct run_queue *rq, struct proc_struct *proc)
{
}

static void sjf_enqueue(struct run_queue *rq, struct proc_struct *proc)
{
    list_entry_t *head = &rq->run_list;
    list_entry_t *pos = list_next(head);
    if (proc->burst_hint == 0)
        pos = head;
    while (pos != head) {
        unsigned int hint = le2proc(pos, run_link)->burst_hint;
        if (hint == 0 || proc->burst_hint < hint)
            break;
        pos = list_next(pos);
    }
    insert_before(rq, pos, proc);
}

struct sched_class fifo_sched_class = {
    .name = "FIFO", .init = RR_init, .enqueue = RR_enqueue,
    .dequeue = RR_dequeue, .pick_next = RR_pick_next, .proc_tick = batch_tick,
};

struct sched_class sjf_sched_class = {
    .name = "SJF", .init = RR_init, .enqueue = sjf_enqueue,
    .dequeue = RR_dequeue, .pick_next = RR_pick_next, .proc_tick = batch_tick,
};

// Challenge 2: ordered list of virtual runtimes for this small single-core lab.
static void cfs_enqueue(struct run_queue *rq, struct proc_struct *proc)
{
    if (proc->vruntime < rq->min_vruntime)
        proc->vruntime = rq->min_vruntime;
    list_entry_t *head = &rq->run_list;
    list_entry_t *pos = list_next(head);
    while (pos != head && le2proc(pos, run_link)->vruntime <= proc->vruntime)
        pos = list_next(pos);
    insert_before(rq, pos, proc);
}

static struct proc_struct *cfs_pick_next(struct run_queue *rq)
{
    struct proc_struct *next = RR_pick_next(rq);
    if (next != NULL)
        rq->min_vruntime = next->vruntime;
    return next;
}

static void cfs_tick(struct run_queue *rq, struct proc_struct *proc)
{
    uint32_t weight = proc->lab6_priority ? proc->lab6_priority : 1;
    /* 32 fractional bits keep every uint32_t weight distinguishable from zero. */
    proc->vruntime += (1ULL << 32) / weight;
    struct proc_struct *first = RR_pick_next(rq);
    if (first != NULL && first->vruntime < proc->vruntime) {
        rq->min_vruntime = first->vruntime;
        proc->need_resched = 1;
    } else {
        rq->min_vruntime = proc->vruntime;
    }
}

struct sched_class cfs_sched_class = {
    .name = "CFS_lab", .init = RR_init, .enqueue = cfs_enqueue,
    .dequeue = RR_dequeue, .pick_next = cfs_pick_next, .proc_tick = cfs_tick,
};
