#include <unistd.h>
#include <proc.h>
#include <syscall.h>
#include <trap.h>
#include <stdio.h>
#include <pmm.h>
#include <error.h>
#include <vmm.h>
#include <clock.h>


//lab5 function1 2511057
static int sys_exit(uint64_t arg[])
{
    return do_exit((int)arg[0]);
}

static int sys_fork(uint64_t arg[])
{
    struct trapframe *tf = current->tf;
    return do_fork(0, tf->gpr.sp, tf);
}

static int sys_wait(uint64_t arg[])
{
    return do_wait((int)arg[0], (int *)arg[1]);
}

static int sys_exec(uint64_t arg[])
{
    return do_execve((const char *)arg[0], arg[1], (unsigned char *)arg[2], arg[3]);
}

static int sys_yield(uint64_t arg[])
{
    return do_yield();
}

static int sys_kill(uint64_t arg[])
{
    return do_kill((int)arg[0]);
}

static int sys_getpid(uint64_t arg[])
{
    return current->pid;
}

static int sys_putc(uint64_t arg[])
{
    cputchar((int)arg[0]);
    return 0;
}

static int sys_pgdir(uint64_t arg[])
{
    if (current->mm == NULL)
        return -E_INVAL;
    print_pgdir(current->mm->pgdir);
    return 0;
}

static int sys_gettime(uint64_t arg[])
{
    return (int)(ticks * 10U);
}

static int sys_lab6_set_priority(uint64_t arg[])
{
    lab6_set_priority(arg[0]);
    return 0;
}

static int sys_set_burst(uint64_t arg[])
{
    current->burst_hint = arg[0];
    return 0;
}

static int sys_cpu_ticks(uint64_t arg[])
{
    return current->cpu_ticks;
}

static int (*syscalls[])(uint64_t arg[]) = {
    [SYS_gettime]           sys_gettime,
    [SYS_lab6_set_priority] sys_lab6_set_priority,
    [SYS_set_burst]         sys_set_burst,
    [SYS_cpu_ticks]         sys_cpu_ticks,
    [SYS_exit]              sys_exit,
    [SYS_fork]              sys_fork,
    [SYS_wait]              sys_wait,
    [SYS_exec]              sys_exec,
    [SYS_yield]             sys_yield,
    [SYS_kill]              sys_kill,
    [SYS_getpid]            sys_getpid,
    [SYS_putc]              sys_putc,
    [SYS_pgdir]             sys_pgdir,
};

#define NUM_SYSCALLS        ((sizeof(syscalls)) / (sizeof(syscalls[0])))

void syscall(void)
{
    struct pushregs *regs = &current->tf->gpr;
    uint64_t number = regs->a0;
    if (number >= NUM_SYSCALLS || syscalls[number] == NULL)
    {
        regs->a0 = -E_INVAL;
        return;
    }
    uint64_t args[] = {regs->a1, regs->a2, regs->a3, regs->a4, regs->a5};
    regs->a0 = syscalls[number](args);
}
