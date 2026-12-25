#include <proc.h>
#include <kmalloc.h>
#include <string.h>
#include <sync.h>
#include <pmm.h>
#include <error.h>
#include <sched.h>
#include <elf.h>
#include <vmm.h>
#include <trap.h>
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <unistd.h>
#include <kmonitor.h>

/* ------------- process/thread mechanism design&implementation -------------
(an simplified Linux process/thread mechanism )
introduction:
  ucore implements a simple process/thread mechanism. process contains the independent memory sapce, at least one threads
for execution, the kernel data(for management), processor state (for context switch), files(in lab6), etc. ucore needs to
manage all these details efficiently. In ucore, a thread is just a special kind of process(share process's memory).
------------------------------
process state       :     meaning               -- reason
    PROC_UNINIT     :   uninitialized           -- alloc_proc
    PROC_SLEEPING   :   sleeping                -- try_free_pages, do_wait, do_sleep
    PROC_RUNNABLE   :   runnable(maybe running) -- proc_init, wakeup_proc,
    PROC_ZOMBIE     :   almost dead             -- do_exit

-----------------------------
process state changing:

  alloc_proc                                 RUNNING
      +                                   +--<----<--+
      +                                   + proc_run +
      V                                   +-->---->--+
PROC_UNINIT -- proc_init/wakeup_proc --> PROC_RUNNABLE -- try_free_pages/do_wait/do_sleep --> PROC_SLEEPING --
                                           A      +                                                           +
                                           |      +--- do_exit --> PROC_ZOMBIE                                +
                                           +                                                                  +
                                           -----------------------wakeup_proc----------------------------------
-----------------------------
process relations
parent:           proc->parent  (proc is children)
children:         proc->cptr    (proc is parent)
older sibling:    proc->optr    (proc is younger sibling)
younger sibling:  proc->yptr    (proc is older sibling)
-----------------------------
related syscall for process:
SYS_exit        : process exit,                           -->do_exit
SYS_fork        : create child process, dup mm            -->do_fork-->wakeup_proc
SYS_wait        : wait process                            -->do_wait
SYS_exec        : after fork, process execute a program   -->load a program and refresh the mm
SYS_clone       : create child thread                     -->do_fork-->wakeup_proc
SYS_yield       : process flag itself need resecheduling, -- proc->need_sched=1, then scheduler will rescheule this process
SYS_sleep       : process sleep                           -->do_sleep
SYS_kill        : kill process                            -->do_kill-->proc->flags |= PF_EXITING
                                                                 -->wakeup_proc-->do_wait-->do_exit
SYS_getpid      : get the process's pid

*/

// the process set's list
list_entry_t proc_list;

#define HASH_SHIFT 10
#define HASH_LIST_SIZE (1 << HASH_SHIFT)
#define pid_hashfn(x) (hash32(x, HASH_SHIFT))

// has list for process set based on pid
static list_entry_t hash_list[HASH_LIST_SIZE];

// idle proc
struct proc_struct *idleproc = NULL;
// init proc
struct proc_struct *initproc = NULL;
// current proc
struct proc_struct *current = NULL;

static int nr_process = 0;

void kernel_thread_entry(void);
void forkrets(struct trapframe *tf);
void switch_to(struct context *from, struct context *to);
void enter_user(struct trapframe *stack_frame, const struct trapframe *frame)
    __attribute__((noreturn));

//lab4 function2 2511955
//lab5 function2 2511955 update alloc_proc
static struct proc_struct *alloc_proc(void)
{
    struct proc_struct *proc = kmalloc(sizeof(*proc));
    if (proc != NULL)
    {
        // Also clears wait_state, exit_code and all three process-tree links.
        memset(proc, 0, sizeof(*proc));
        proc->state = PROC_UNINIT;
        proc->pid = -1;
        proc->pgdir = boot_pgdir_pa;
        list_init(&proc->list_link);
        list_init(&proc->hash_link);
        //lab6 function1-1 2511057 update alloc_proc
        // memset above clears rq, time_slice, lab6_stride and CPU accounting.
        list_init(&proc->run_link);
        skew_heap_init(&proc->lab6_run_pool);
        proc->lab6_priority = 1;
    }
    return proc;
}


// set_proc_name - set the name of proc
char *
set_proc_name(struct proc_struct *proc, const char *name)
{
    memset(proc->name, 0, sizeof(proc->name));
    return memcpy(proc->name, name, strnlen(name, PROC_NAME_LEN));
}

// get_proc_name - get the name of proc
char *
get_proc_name(struct proc_struct *proc)
{
    static char name[PROC_NAME_LEN + 1];
    memset(name, 0, sizeof(name));
    return memcpy(name, proc->name, PROC_NAME_LEN);
}

// set_links - set the relation links of process
static void
set_links(struct proc_struct *proc)
{
    list_add(&proc_list, &(proc->list_link));
    proc->yptr = NULL;
    if ((proc->optr = proc->parent->cptr) != NULL)
    {
        proc->optr->yptr = proc;
    }
    proc->parent->cptr = proc;
    nr_process++;
}

// remove_links - clean the relation links of process
static void
remove_links(struct proc_struct *proc)
{
    list_del(&(proc->list_link));
    if (proc->optr != NULL)
    {
        proc->optr->yptr = proc->yptr;
    }
    if (proc->yptr != NULL)
    {
        proc->yptr->optr = proc->optr;
    }
    else
    {
        proc->parent->cptr = proc->optr;
    }
    nr_process--;
}

// get_pid - alloc a unique pid for process
static int
get_pid(void)
{
    static_assert(MAX_PID > MAX_PROCESS);
    struct proc_struct *proc;
    list_entry_t *list = &proc_list, *le;
    static int next_safe = MAX_PID, last_pid = MAX_PID;
    if (++last_pid >= MAX_PID)
    {
        last_pid = 1;
        goto inside;
    }
    if (last_pid >= next_safe)
    {
    inside:
        next_safe = MAX_PID;
    repeat:
        le = list;
        while ((le = list_next(le)) != list)
        {
            proc = le2proc(le, list_link);
            if (proc->pid == last_pid)
            {
                if (++last_pid >= next_safe)
                {
                    if (last_pid >= MAX_PID)
                    {
                        last_pid = 1;
                    }
                    next_safe = MAX_PID;
                    goto repeat;
                }
            }
            else if (proc->pid > last_pid && next_safe > proc->pid)
            {
                next_safe = proc->pid;
            }
        }
    }
    return last_pid;
}






// forkret -- the first kernel entry point of a new thread/process
// NOTE: the addr of forkret is setted in copy_thread function
//       after switch_to, the current proc will execute here.
static void
forkret(void)
{
    forkrets(current->tf);
}

// hash_proc - add proc into proc hash_list
static void
hash_proc(struct proc_struct *proc)
{
    list_add(hash_list + pid_hashfn(proc->pid), &(proc->hash_link));
}

// unhash_proc - delete proc from proc hash_list
static void
unhash_proc(struct proc_struct *proc)
{
    list_del(&(proc->hash_link));
}

// find_proc - find proc frome proc hash_list according to pid
struct proc_struct *
find_proc(int pid)
{
    if (0 < pid && pid < MAX_PID)
    {
        list_entry_t *list = hash_list + pid_hashfn(pid), *le = list;
        while ((le = list_next(le)) != list)
        {
            struct proc_struct *proc = le2proc(le, hash_link);
            if (proc->pid == pid)
            {
                return proc;
            }
        }
    }
    return NULL;
}

//lab5 function2 2511955 update kernel_thread
int kernel_thread(int (*fn)(void *), void *arg, uint32_t clone_flags)
{
    struct trapframe tf;
    memset(&tf, 0, sizeof(tf));
    tf.gpr.s0 = (uintptr_t)fn;
    tf.gpr.s1 = (uintptr_t)arg;
    asm volatile("mv %0, gp" : "=r"(tf.gpr.gp));
    asm volatile("mv %0, tp" : "=r"(tf.gpr.tp));
    tf.status = (read_csr(sstatus) | SSTATUS_SPP | SSTATUS_SPIE) & ~SSTATUS_SIE;
    tf.epc = (uintptr_t)kernel_thread_entry;
    return do_fork(clone_flags | CLONE_VM, 0, &tf);
}


// setup_kstack - alloc pages with size KSTACKPAGE as process kernel stack
static int
setup_kstack(struct proc_struct *proc)
{
    struct Page *page = alloc_pages(KSTACKPAGE);
    if (page != NULL)
    {
        proc->kstack = (uintptr_t)page2kva(page);
        return 0;
    }
    return -E_NO_MEM;
}

// put_kstack - free the memory space of process kernel stack
static void
put_kstack(struct proc_struct *proc)
{
    free_pages(kva2page((void *)(proc->kstack)), KSTACKPAGE);
}

// setup_pgdir - alloc one page as PDT
static int
setup_pgdir(struct mm_struct *mm)
{
    struct Page *page;
    if ((page = alloc_page()) == NULL)
    {
        return -E_NO_MEM;
    }
    pde_t *pgdir = page2kva(page);
    memcpy(pgdir, boot_pgdir_va, PGSIZE);

    mm->pgdir = pgdir;
    return 0;
}

// put_pgdir - free the memory space of PDT
static void
put_pgdir(struct mm_struct *mm)
{
    free_page(kva2page(mm->pgdir));
}

static void free_mm(struct mm_struct *mm)
{
    if (mm->pgdir != NULL)
    {
        exit_mmap(mm);
        put_pgdir(mm);
    }
    mm_destroy(mm);
}

static void switch_pgdir(uintptr_t pgdir)
{
    uintptr_t satp_value = ((uintptr_t)SATP_MODE_SV39 << 60) | (pgdir >> PGSHIFT);
    write_csr(satp, satp_value);
    flush_tlb();
}

//lab5 function3 2511565 update copy_mm
static int copy_mm(uint32_t clone_flags, struct proc_struct *proc)
{
    struct mm_struct *old = current->mm;
    if (old == NULL)
        return 0;
    struct mm_struct *mm = old;
    if (!(clone_flags & CLONE_VM))
    {
        mm = mm_create();
        if (mm == NULL)
            return -E_NO_MEM;
        int ret = setup_pgdir(mm);
        if (ret == 0)
        {
            lock_mm(old);
            ret = dup_mmap(mm, old);
            unlock_mm(old);
        }
        if (ret != 0)
        {
            free_mm(mm);
            return ret;
        }
    }
    mm_count_inc(mm);
    proc->mm = mm;
    proc->pgdir = PADDR(mm->pgdir);
    return 0;
}

//lab5 function2 2511955
static int load_segment(struct mm_struct *mm, const unsigned char *binary,
                        const struct proghdr *ph)
{
    uint32_t flags = 0, perm = PTE_U;
    if (ph->p_flags & (ELF_PF_R | ELF_PF_W))
    {
        flags |= VM_READ;
        perm |= PTE_R;  // Sv39 writable PTEs also require R.
    }
    if (ph->p_flags & ELF_PF_W)
    {
        flags |= VM_WRITE;
        perm |= PTE_W;
    }
    if (ph->p_flags & ELF_PF_X)
    {
        flags |= VM_EXEC;
        perm |= PTE_X;
    }
    if (flags == 0)
        return -E_INVAL_ELF;
    int ret = mm_map(mm, ph->p_va, ph->p_memsz, flags, NULL);
    if (ret != 0)
        return ret == -E_NO_MEM ? ret : -E_INVAL_ELF;

    uintptr_t file_end = ph->p_va + ph->p_filesz;
    for (uintptr_t va = ROUNDDOWN(ph->p_va, PGSIZE);
         va < ph->p_va + ph->p_memsz; va += PGSIZE)
    {
        struct Page *page = pgdir_alloc_page(mm->pgdir, va, perm);
        if (page == NULL)
            return -E_NO_MEM;

        uintptr_t start = va < ph->p_va ? ph->p_va : va;
        uintptr_t end = va + PGSIZE < file_end ? va + PGSIZE : file_end;
        size_t bytes = end > start ? end - start : 0;
        unsigned char *dst = page2kva(page);
        if (bytes < PGSIZE)
            memset(dst, 0, PGSIZE);
        if (bytes != 0)
            memcpy(dst + (start - va), binary + ph->p_offset + (start - ph->p_va), bytes);
    }
    return 0;
}

static int load_icode(unsigned char *binary, size_t size)
{
    struct elfhdr elf;
    if (size < sizeof(elf))
        return -E_INVAL_ELF;
    memcpy(&elf, binary, sizeof(elf));
    if (elf.e_magic != ELF_MAGIC || elf.e_elf[0] != 2 || elf.e_elf[1] != 1 ||
        elf.e_type != 2 || elf.e_machine != 243 || elf.e_ehsize != sizeof(elf) ||
        elf.e_phentsize != sizeof(struct proghdr) || elf.e_phoff > size ||
        elf.e_phnum > (size - elf.e_phoff) / sizeof(struct proghdr) ||
        (elf.e_entry & 1))
        return -E_INVAL_ELF;

    struct mm_struct *mm = mm_create();
    if (mm == NULL)
        return -E_NO_MEM;
    int ret = setup_pgdir(mm);
    if (ret != 0)
        goto fail;

    bool entry_found = 0;
    const uintptr_t stack_base = USTACKTOP - USTACKSIZE;
    for (size_t i = 0; i < elf.e_phnum; i++)
    {
        struct proghdr ph;
        memcpy(&ph, binary + elf.e_phoff + i * sizeof(ph), sizeof(ph));
        if (ph.p_type != ELF_PT_LOAD)
            continue;
        if (ph.p_filesz > ph.p_memsz || ph.p_offset > size ||
            ph.p_filesz > size - ph.p_offset)
            goto bad_elf;
        if (ph.p_memsz == 0)
            continue;
        if (ph.p_va < USERBASE || ph.p_va >= stack_base ||
            ph.p_memsz > stack_base - ph.p_va)
            goto bad_elf;
        ret = load_segment(mm, binary, &ph);
        if (ret != 0)
            goto fail;
        if ((ph.p_flags & ELF_PF_X) && ph.p_va <= elf.e_entry &&
            elf.e_entry - ph.p_va < ph.p_filesz)
            entry_found = 1;
    }
    if (!entry_found)
        goto bad_elf;

    // Keep the bottom of the stack unmapped. Only the top four pages start present.
    ret = mm_map(mm, stack_base, USTACKSIZE, VM_READ | VM_WRITE | VM_STACK, NULL);
    if (ret != 0)
        goto fail;
    for (uintptr_t va = USTACKTOP - 4 * PGSIZE; va < USTACKTOP; va += PGSIZE)
    {
        struct Page *page = pgdir_alloc_page(mm->pgdir, va, PTE_U | PTE_R | PTE_W);
        if (page == NULL)
        {
            ret = -E_NO_MEM;
            goto fail;
        }
        memset(page2kva(page), 0, PGSIZE);
    }

    // Commit only after the whole image is ready. The source may be in the old mm.
    struct mm_struct *old = current->mm;
    mm_count_inc(mm);
    current->mm = mm;
    current->pgdir = PADDR(mm->pgdir);
    switch_pgdir(current->pgdir);
    if (old != NULL && mm_count_dec(old) == 0)
        free_mm(old);
    asm volatile("fence.i" ::: "memory");

    struct trapframe *tf = current->tf;
    memset(tf, 0, sizeof(*tf));
    tf->status = (read_csr(sstatus) | SSTATUS_SPIE | SSTATUS_SUM) &
                 ~(SSTATUS_SPP | SSTATUS_SIE);
    tf->epc = elf.e_entry;
    tf->gpr.sp = USTACKTOP;
    return 0;

bad_elf:
    ret = -E_INVAL_ELF;
fail:
    free_mm(mm);
    return ret;
}

int do_execve(const char *name, size_t len, unsigned char *binary, size_t size)
{
    struct mm_struct *mm = current->mm;
    char new_name[PROC_NAME_LEN + 1] = {0};
    if (len > PROC_NAME_LEN)
        len = PROC_NAME_LEN;
    if ((len != 0 && !copy_from_user(mm, new_name, name, len, 0)) ||
        !user_mem_check(mm, (uintptr_t)binary, size, 0))
        return -E_INVAL;

    int ret = load_icode(binary, size);
    if (ret == 0)
        set_proc_name(current, new_name);
    return ret;
}

int do_wait(int pid, int *code_store)
{
    if (code_store != NULL &&
        !user_mem_check(current->mm, (uintptr_t)code_store, sizeof(*code_store), 1))
        return -E_INVAL;

    for (;;)
    {
        bool intr_flag;
        local_intr_save(intr_flag);
        struct proc_struct *child = pid ? find_proc(pid) : current->cptr;
        bool has_child = 0;
        while (child != NULL && child->parent == current)
        {
            has_child = 1;
            if (child->state == PROC_ZOMBIE)
            {
                if (code_store != NULL &&
                    !copy_to_user(current->mm, code_store, &child->exit_code, sizeof(*code_store)))
                {
                    local_intr_restore(intr_flag);
                    return -E_INVAL;
                }
                unhash_proc(child);
                remove_links(child);
                local_intr_restore(intr_flag);
                put_kstack(child);
                kfree(child);
                return 0;
            }
            child = pid ? NULL : child->optr;
        }
        if (!has_child)
        {
            local_intr_restore(intr_flag);
            return -E_BAD_PROC;
        }
        current->state = PROC_SLEEPING;
        current->wait_state = WT_CHILD;
        local_intr_restore(intr_flag);
        schedule();
        if (current->flags & PF_EXITING)
            do_exit(-E_KILLED);
    }
}

//lab5 function3 2511565
static void copy_thread(struct proc_struct *proc, uintptr_t stack,
                        struct trapframe *tf)
{
    uintptr_t top = proc->kstack + KSTACKSIZE;
    proc->tf = (struct trapframe *)top - 1;
    *proc->tf = *tf;
    proc->tf->gpr.a0 = 0;
    proc->tf->gpr.sp = stack == 0 ? top : stack;
    proc->context.ra = (uintptr_t)forkret;
    proc->context.sp = (uintptr_t)proc->tf;
}

int do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf)
{
    if (nr_process >= MAX_PROCESS)
        return -E_NO_FREE_PROC;

    struct proc_struct *proc = alloc_proc();
    if (proc == NULL)
        return -E_NO_MEM;
    proc->parent = current;
    proc->burst_hint = current->burst_hint;
    memcpy(proc->name, current->name, sizeof(proc->name));
    int ret = setup_kstack(proc);
    if (ret != 0)
        goto free_proc;
    ret = copy_mm(clone_flags, proc);
    if (ret != 0)
        goto free_stack;
    copy_thread(proc, stack, tf);

    bool intr_flag;
    local_intr_save(intr_flag);
    proc->pid = get_pid();
    hash_proc(proc);
    set_links(proc);
    wakeup_proc(proc);
    local_intr_restore(intr_flag);
    return proc->pid;

free_stack:
    put_kstack(proc);
free_proc:
    kfree(proc);
    return ret;
}

//lab5 function4 2511057
int do_exit(int error_code)
{
    if (current == idleproc || current == initproc)
        panic("idle/init cannot exit");

    struct mm_struct *mm = current->mm;
    if (mm != NULL)
    {
        current->mm = NULL;
        current->pgdir = boot_pgdir_pa;
        switch_pgdir(boot_pgdir_pa);
        if (mm_count_dec(mm) == 0)
            free_mm(mm);
    }

    bool intr_flag;
    local_intr_save(intr_flag);
    current->exit_code = error_code;
    current->state = PROC_ZOMBIE;
    if (current->parent->wait_state == WT_CHILD)
        wakeup_proc(current->parent);

    while (current->cptr != NULL)
    {
        struct proc_struct *child = current->cptr;
        current->cptr = child->optr;
        if (current->cptr != NULL)
            current->cptr->yptr = NULL;

        child->parent = initproc;
        child->optr = initproc->cptr;
        child->yptr = NULL;
        if (child->optr != NULL)
            child->optr->yptr = child;
        initproc->cptr = child;
        if (child->state == PROC_ZOMBIE && initproc->wait_state == WT_CHILD)
            wakeup_proc(initproc);
    }
    local_intr_restore(intr_flag);
    schedule();
    panic("zombie process resumed");
}

int do_yield(void)
{
    current->need_resched = 1;
    return 0;
}

int do_kill(int pid)
{
    bool intr_flag;
    local_intr_save(intr_flag);
    struct proc_struct *proc = find_proc(pid);
    int ret = -E_INVAL;
    if (proc != NULL && proc != initproc && proc->state != PROC_ZOMBIE &&
        !(proc->flags & PF_EXITING))
    {
        proc->flags |= PF_EXITING;
        if (proc->wait_state & WT_INTERRUPTED)
            wakeup_proc(proc);
        ret = 0;
    }
    local_intr_restore(intr_flag);
    return ret;
}

#define __KERNEL_EXECVE(name, binary, size) ({           \
    cprintf("kernel_execve: pid = %d, name = \"%s\".\n", \
            current->pid, name);                         \
    kernel_execve(name, binary, (size_t)(size));         \
})

#define KERNEL_EXECVE(x) ({                                    \
    extern unsigned char _binary_obj___user_##x##_out_start[], \
        _binary_obj___user_##x##_out_size[];                   \
    __KERNEL_EXECVE(#x, _binary_obj___user_##x##_out_start,    \
                    _binary_obj___user_##x##_out_size);        \
})

#define __KERNEL_EXECVE2(x, xstart, xsize) ({   \
    extern unsigned char xstart[], xsize[];     \
    __KERNEL_EXECVE(#x, xstart, (size_t)xsize); \
})

#define KERNEL_EXECVE2(x, xstart, xsize) __KERNEL_EXECVE2(x, xstart, xsize)


//lab5 function2 2511955
static int kernel_execve(const char *name, unsigned char *binary, size_t size)
{
    struct trapframe frame;
    struct trapframe *saved = current->tf;
    current->tf = &frame;
    int ret = do_execve(name, strlen(name), binary, size);
    current->tf = saved;
    if (ret != 0)
        return ret;

    // enter_user replaces the stack-top frame without returning through C.
    intr_disable();
    enter_user(saved, &frame);
}

static int user_main(void *arg)
{
#ifdef TEST
    return KERNEL_EXECVE2(TEST, TESTSTART, TESTSIZE);
#else
    return KERNEL_EXECVE(priority);
#endif
}

static int init_main(void *arg)
{
    size_t page_budget = nr_free_pages() + slob_reserved_pages();
    size_t heap_before = kallocated();
    int pid = kernel_thread(user_main, NULL, 0);
    if (pid < 0)
        panic("cannot create user_main: %e", pid);

    int code;
    assert(do_wait(pid, &code) == 0);
    if (code != 0)
        cprintf("First user process exited with %d.\n", code);
    while (do_wait(0, NULL) == 0)
        ;

    cprintf("all user-mode processes have quit.\n");
    assert(initproc->cptr == NULL && nr_process == 2);
    // SLOB keeps arena pages for reuse, even after all objects in them are freed.
    assert(nr_free_pages() + slob_reserved_pages() == page_budget);
    assert(kallocated() == heap_before);
    cprintf("init check memory pass.\n");
    for (;;)
        kmonitor(NULL);
}

void proc_init(void)
{
    list_init(&proc_list);
    for (size_t i = 0; i < HASH_LIST_SIZE; i++)
        list_init(&hash_list[i]);

    idleproc = alloc_proc();
    if (idleproc == NULL)
        panic("cannot allocate idleproc");
    idleproc->pid = 0;
    idleproc->state = PROC_RUNNABLE;
    idleproc->kstack = (uintptr_t)bootstack;
    idleproc->need_resched = 1;
    set_proc_name(idleproc, "idle");
    nr_process++;
    current = idleproc;

    int pid = kernel_thread(init_main, NULL, 0);
    if (pid < 0)
        panic("cannot create initproc: %e", pid);
    initproc = find_proc(pid);
    assert(initproc != NULL && pid == 1);
    set_proc_name(initproc, "init");
}

//lab4 function3 2511565
void proc_run(struct proc_struct *proc)
{
    if (proc == current)
        return;

    bool intr_flag;
    local_intr_save(intr_flag);
    struct proc_struct *prev = current;
    current = proc;
    if (prev->pgdir != proc->pgdir)
        switch_pgdir(proc->pgdir);
    switch_to(&prev->context, &proc->context);
    local_intr_restore(intr_flag);
}

void cpu_idle(void)
{
    while (1)
    {
        if (current->need_resched)
            schedule();
    }
}

// For lab6, set the process's priority (bigger value will get more CPU time)
void lab6_set_priority(uint32_t priority)
{
    cprintf("set priority to %d\n", priority);
    if (priority == 0)
        current->lab6_priority = 1;
    else
        current->lab6_priority = priority;
}
