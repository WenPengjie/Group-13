#ifndef __KERN_SCHEDULE_SCHED_RR_H__
#define __KERN_SCHEDULE_SCHED_RR_H__

#include <sched.h>

extern struct sched_class default_sched_class;
extern struct sched_class stride_sched_class;
extern struct sched_class fifo_sched_class, sjf_sched_class, cfs_sched_class;

/* RR and Stride use the same time-slice rules. */
void sched_slice_tick(struct run_queue *rq, struct proc_struct *proc);
void sched_refill_slice(struct run_queue *rq, struct proc_struct *proc);

#endif /* !__KERN_SCHEDULE_SCHED_RR_H__ */

