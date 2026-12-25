#include <defs.h>
#include <unistd.h>
#include <syscall.h>

static inline int
syscall(uintptr_t number, uintptr_t arg1, uintptr_t arg2,
        uintptr_t arg3, uintptr_t arg4, uintptr_t arg5)
{
    register uintptr_t a0 asm("a0") = number;
    register uintptr_t a1 asm("a1") = arg1;
    register uintptr_t a2 asm("a2") = arg2;
    register uintptr_t a3 asm("a3") = arg3;
    register uintptr_t a4 asm("a4") = arg4;
    register uintptr_t a5 asm("a5") = arg5;
    asm volatile("ecall" : "+r"(a0) : "r"(a1), "r"(a2), "r"(a3),
                 "r"(a4), "r"(a5) : "memory");
    return (int)a0;
}

int sys_exit(int64_t error_code)
{
    return syscall(SYS_exit, error_code, 0, 0, 0, 0);
}

int sys_fork(void)
{
    return syscall(SYS_fork, 0, 0, 0, 0, 0);
}

int sys_wait(int64_t pid, int *store)
{
    return syscall(SYS_wait, pid, (uintptr_t)store, 0, 0, 0);
}

int sys_exec(const char *name, size_t len, const void *binary, size_t size)
{
    return syscall(SYS_exec, (uintptr_t)name, len, (uintptr_t)binary, size, 0);
}

int sys_yield(void)
{
    return syscall(SYS_yield, 0, 0, 0, 0, 0);
}

int sys_kill(int64_t pid)
{
    return syscall(SYS_kill, pid, 0, 0, 0, 0);
}

int sys_getpid(void)
{
    return syscall(SYS_getpid, 0, 0, 0, 0, 0);
}

int sys_putc(int64_t c)
{
    return syscall(SYS_putc, c, 0, 0, 0, 0);
}

int sys_pgdir(void)
{
    return syscall(SYS_pgdir, 0, 0, 0, 0, 0);
}

int sys_gettime(void)
{
    return syscall(SYS_gettime, 0, 0, 0, 0, 0);
}

void sys_lab6_set_priority(uint64_t priority)
{
    syscall(SYS_lab6_set_priority, priority, 0, 0, 0, 0);
}

void set_burst_hint(unsigned int ticks)
{
    syscall(SYS_set_burst, ticks, 0, 0, 0, 0);
}

unsigned int cpu_ticks(void)
{
    return syscall(SYS_cpu_ticks, 0, 0, 0, 0, 0);
}
