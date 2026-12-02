# Lab5 提示词与调试记录

实验按内存与线程基础、系统调用、首个用户进程、进程复制、退出回收、COW 和双重 GDB 的顺序完成。下面结合实现与测试问题整理各模块的提示词、补充问题和验证结果。

提示词采用课程要求的四段式结构。[PROMPT] 写任务、操作和输出要求，[RELY] 给出项目中可依赖的信息，[GUARANTEE] 列接口清单，[SPECIFICATION] 分函数说明前置条件、后置条件与不同情况的行为。[提示词结构说明](http://oslab.mobisys.top/lab2026/_book/lab0.5/3_prompt_structure.html)

## 前置练习　接入内存、Trap 和调度

### 需求分析

先核对 DTB 页初始化、Best-Fit、页映射和线程切换使用的字段，再接入 Lab5 的接口。接入时出现过 free_area 的定义与头文件 extern 声明不一致，修改了定义的链接属性。

### 实现提示词

````markdown
[PROMPT]
任务
将已完成的物理页管理、页表操作、Trap 和线程调度接入 Lab5。涉及 kern/mm/pmm.c、kern/mm/default_pmm.c、kern/trap/trapentry.S、kern/process/switch.S 和 kern/schedule/sched.c。先核对 Lab5 的头文件与结构体，再接入对应实现。

操作要求
请在项目中修改实际文件，保留框架已有逻辑和实验标记。按下面的接口清单与行为规格完成本模块。

输出要求
先列出接口和数据结构的差异，再修改文件，最后检查内核启动自检。

[RELY]
Page.ref 为引用计数，property 表示空闲块长度，page_link 用于空闲链表。DTB 提供物理内存起点和大小，PGSIZE 为 4096。物理页描述符覆盖 [nbase, npage)。启动页表有内核高地址的 1 GiB 叶映射，用户映射采用 4 KiB 页。proc_struct 包含 context、tf、pgdir、wait_state 等字段，Lab5 的 wakeup_proc 会清除 wait_state。

[GUARANTEE]
必须实现或修改的接口如下。

```c
static void page_init(void);
static void best_fit_init(void);
static void best_fit_init_memmap(struct Page *base, size_t n);
static struct Page *best_fit_alloc_pages(size_t n);
static void best_fit_free_pages(struct Page *base, size_t n);
static size_t best_fit_nr_free_pages(void);
pte_t *get_pte(pde_t *pgdir, uintptr_t la, bool create);
int page_insert(pde_t *pgdir, struct Page *page, uintptr_t la, uint32_t perm);
void page_remove(pde_t *pgdir, uintptr_t la);
void schedule(void);
void switch_to(struct context *from, struct context *to);
```

模块内的辅助函数可以按需添加，并尽量声明为 static。公开接口与头文件保持一致。

[SPECIFICATION]
## page_init

Pre-Condition
设备树已完成初始化，内核末端符号可用。

Post-Condition
内核、固件和描述符占用的页保持保留，剩余完整页交给物理页分配器。

Case 1
内存范围有效时，检查描述符所需空间后建立 Page 数组并登记空闲页。

Case 2
范围无效、地址溢出或空间不足时，报告错误，避免越界写描述符。

## best_fit_init / best_fit_init_memmap / best_fit_alloc_pages / best_fit_free_pages / best_fit_nr_free_pages

Pre-Condition
初始化登记的页尚未参与分配，申请和释放的页数为正，释放对象属于已分配区域。

Post-Condition
空闲块按地址有序，空闲页计数与链表一致。

Case 1
申请成功时取最小的够用块，剩余部分继续作为空闲块。

Case 2
空间不足时返回 NULL。释放后合并相邻的连续块，并更新计数。

## get_pte

Pre-Condition
根页表有效，调用者要求查找普通 4 KiB 页映射。

Post-Condition
返回对应叶 PTE 的地址，或在无法取得时返回 NULL。

Case 1
create 为假时只查询。create 为真且目录缺失时分配并清零页表。

Case 2
分配中途失败时撤销本次新建的中间目录。遇到上层大页叶项时结束普通页查询。

## page_insert / page_remove

Pre-Condition
根页表和目标数据页有效。

Post-Condition
映射、物理页引用和 TLB 状态一致。

Case 1
插入相同物理页时只更新权限。替换其他物理页时更新引用，旧页引用归零才释放。

Case 2
删除不存在的映射可直接返回。

Requirements
先更新或清除 PTE，再失效 TLB，最后释放旧页。

## schedule / switch_to

Pre-Condition
进程链表及被切换的上下文已初始化。

Post-Condition
调度到可运行进程并保留后续恢复所需的现场。

Case 1
有可运行进程时按链表轮转选择。没有时运行 idle。

Requirements
修改调度状态及切换现场时使用本核中断保护。
````

### 检查与补充提问

````markdown
[PROMPT]
任务
请检查 default_pmm.h 中 free_area 的 extern 声明与 default_pmm.c 的定义是否一致，并解释应保留哪种链接属性。继续使用原有分配接口和自检函数。

操作要求
请在项目中修改实际文件，保留框架已有逻辑和实验标记。按下面的接口清单与行为规格完成本模块。

输出要求
给出问题原因、对应修改和再次验证的方法，保留已通过的接口行为。

[RELY]
当前模块的源码和上面列出的结构体、宏及接口。结合已有输出核对分配、映射或寄存器操作。

[GUARANTEE]
必须实现或修改的接口如下。

```c
extern free_area_t free_area;
extern const struct pmm_manager default_pmm_manager;
```

模块内的辅助函数可以按需添加，并尽量声明为 static。公开接口与头文件保持一致。

[SPECIFICATION]
## free_area 与 default_pmm_manager

Pre-Condition
前一阶段的实现已接入工程，需要检查上述问题对应的路径。

Post-Condition
相关接口满足前述完整规格，本次问题得到处理，修改位置和原因能够对应。

Requirements
对照已有实现逐项检查补充问题，并使用该模块的对应测试验证。
````

### 验证结果

启动输出中的 check_alloc_page、check_pgdir、check_boot_pgdir 和 check_vmm 均通过。[启动与自检](./logs/03-make-qemu.log)

## 功能模块一　用户态系统调用

### 需求分析

先确定寄存器约定，再检查异常帧与恢复路径。代码检查中发现用户库固定读取五项变参，并用 sd 写入 int 返回值，需要同时检查 C 类型和汇编宽度。

### 实现提示词

````markdown
[PROMPT]
任务
我正在完成 Lab5 的用户态系统调用。请修改 kern/trap/trap.c、kern/trap/trapentry.S 和 kern/syscall/syscall.c，并检查 user/libs/syscall.c 的寄存器约定，使用户请求能够进入内核并正确返回。

操作要求
请在项目中修改实际文件，保留框架已有逻辑和实验标记。按下面的接口清单与行为规格完成本模块。

输出要求
先说明 ecall、TrapFrame 和 sret 之间的关系，再完成实现。列出用于检查调用号、参数及返回值的测试。

[RELY]
以 libs/unistd.h 为调用号来源。pushregs 包含 a0 到 a5，trapframe 包含 gpr、status、epc、tval、cause。a0 传调用号，a1 到 a5 传参数，返回值放回 a0。current->tf 指向当前异常帧。sscratch 在内核执行时为 0，在用户执行时保存对应内核栈顶。可调用 do_exit、do_fork、do_wait、do_execve、do_yield、do_kill、cputchar 和 print_pgdir。

[GUARANTEE]
必须实现或修改的接口如下。

```c
void exception_handler(struct trapframe *tf);
void syscall(void);
static int sys_exit(uint64_t arg[]);
static int sys_fork(uint64_t arg[]);
static int sys_wait(uint64_t arg[]);
static int sys_exec(uint64_t arg[]);
static int sys_yield(uint64_t arg[]);
static int sys_kill(uint64_t arg[]);
static int sys_getpid(uint64_t arg[]);
static int sys_putc(uint64_t arg[]);
static int sys_pgdir(uint64_t arg[]);
```

模块内的辅助函数可以按需添加，并尽量声明为 static。公开接口与头文件保持一致。

[SPECIFICATION]
## exception_handler

Pre-Condition
tf 指向已保存的异常现场，cause 表示本次异常来源。

Post-Condition
系统调用进入分派，其他用户异常按异常类型处理。

Case 1
来自 U 态的 ecall 将 epc 前移 4 字节，再进入 syscall。

Case 2
合法 COW 写缺页交给对应处理入口，成功后重试原指令。其余非法用户异常结束当前进程，无法处理的内核异常报告错误。

## syscall

Pre-Condition
current 和 current->tf 有效，调用号及参数已保存在帧内。

Post-Condition
普通调用的结果写入返回寄存器，进程上下文与对应操作一致。

Case 1
编号有效且对应入口存在时读取参数并分派。

Case 2
编号越界或入口为空时返回 -E_INVAL。

Case 3
exit 离开当前执行流，成功的 exec 使用新程序的执行现场。

## sys_exit

Pre-Condition
参数数组包含退出码，current 为当前进程。

Post-Condition
退出码传入 do_exit，由进程退出路径处理。

## sys_fork

Pre-Condition
当前帧包含用户栈指针与已推进的返回地址。

Post-Condition
请求普通进程复制，父进程取得子 PID，子返回值由复制现场决定。

## sys_wait

Pre-Condition
参数数组包含目标 PID 和退出码存储地址。

Post-Condition
调用 do_wait，用户地址的合法性由等待路径检查。

## sys_exec

Pre-Condition
参数包含程序名、名称长度、内存 ELF 地址和镜像大小。

Post-Condition
调用 do_execve，成功后使用新映像，失败时向原程序返回错误。

## sys_yield

Pre-Condition
当前进程有效。

Post-Condition
将让出请求交给 do_yield。

## sys_kill

Pre-Condition
参数数组包含目标 PID。

Post-Condition
返回 do_kill 的处理结果。

## sys_getpid

Pre-Condition
当前进程已分配 PID。

Post-Condition
返回 current->pid。

## sys_putc

Pre-Condition
第一个参数是字符值。

Post-Condition
输出该字符并返回 0。

## sys_pgdir

Pre-Condition
当前进程有效。

Post-Condition
有用户地址空间时显示其映射，没有时返回 -E_INVAL。

## SAVE_ALL / RESTORE_ALL 与用户库封装

Pre-Condition
异常入口能够区分用户态和内核态，寄存器参数与内核约定一致。

Post-Condition
恢复后继续执行正确的代码，用户栈和内核栈各自有效。

Case 1
用户陷入时切换到内核栈，返回 U 态前重新设置 sscratch。

Case 2
内核态嵌套异常继续使用内核栈，返回时保持内核态的 sscratch 约定。

Requirements
恢复 sp 放在最后，用户库对未使用的参数填零，返回值按机器字接收后再转换为 int。
````

### 检查与补充提问

````markdown
[PROMPT]
任务
请核对 user/libs/syscall.c 的每个调用者实际传了几个参数，以及 sd 写入的目标有多大。把封装改成固定的机器字参数，空参数填零，并说明寄存器约束。

操作要求
请在项目中修改实际文件，保留框架已有逻辑和实验标记。按下面的接口清单与行为规格完成本模块。

输出要求
给出问题原因、对应修改和再次验证的方法，保留已通过的接口行为。

[RELY]
当前模块的源码和上面列出的结构体、宏及接口。结合已有输出核对分配、映射或寄存器操作。

[GUARANTEE]
必须实现或修改的接口如下。

```c
static inline int syscall(uintptr_t number, uintptr_t arg1, uintptr_t arg2, uintptr_t arg3, uintptr_t arg4, uintptr_t arg5);
```

模块内的辅助函数可以按需添加，并尽量声明为 static。公开接口与头文件保持一致。

[SPECIFICATION]
## 用户库 syscall

Pre-Condition
前一阶段的实现已接入工程，需要检查上述问题对应的路径。

Post-Condition
相关接口满足前述完整规格，本次问题得到处理，修改位置和原因能够对应。

Requirements
对照已有实现逐项检查补充问题，并使用该模块的对应测试验证。
````

### 验证结果

课程用例检查调用号、getpid 与返回地址推进，双重 GDB 另外观察实际用户态往返。[客体 GDB](./logs/08-guest-gdb.log)

## 功能模块二　启动首个用户进程

### 需求分析

先检查 PCB 初始化和启动顺序，再检查 ELF、用户栈与首次恢复现场。旧内核线程帧所在的栈顶区域可能被活动 C 调用使用，因此增加临时帧和汇编搬运。

### 实现提示词

````markdown
[PROMPT]
任务
我已经接通系统调用，接下来完成首个用户进程。请在 kern/process/proc.c 实现创建、ELF 装载、首次进入 U 态和等待回收，并在 kern/trap/trapentry.S 补充首次恢复现场所需的汇编入口。

操作要求
请在项目中修改实际文件，保留框架已有逻辑和实验标记。按下面的接口清单与行为规格完成本模块。

输出要求
先画出 idle、init、user_main 和用户程序入口之间的调用顺序，再修改文件并说明每一步如何验证。

[RELY]
proc_struct 包含 state、pid、kstack、parent、mm、context、tf、pgdir、exit_code、wait_state、cptr、yptr、optr。mm_struct 用 mmap_list 保存 VMA，pgdir 指向根页表，mm_count 记录共享该地址空间的进程数。ELF 字段以 libs/elf.h 为准。可使用 mm_create、mm_map、pgdir_alloc_page、exit_mmap、mm_destroy、forkrets 和 schedule。用户镜像由 KERNEL_EXECVE 系列宏定位。

[GUARANTEE]
必须实现或修改的接口如下。

```c
void proc_init(void);
static struct proc_struct *alloc_proc(void);
int kernel_thread(int (*fn)(void *), void *arg, uint32_t clone_flags);
static int init_main(void *arg);
static int user_main(void *arg);
static int kernel_execve(const char *name, unsigned char *binary, size_t size);
int do_execve(const char *name, size_t len, unsigned char *binary, size_t size);
static int load_icode(unsigned char *binary, size_t size);
int do_wait(int pid, int *code_store);
```

模块内的辅助函数可以按需添加，并尽量声明为 static。公开接口与头文件保持一致。

[SPECIFICATION]
## alloc_proc

Pre-Condition
内核堆可用。

Post-Condition
成功时得到未发布的 PCB，失败返回 NULL。

Case 1
成功时将状态设为 PROC_UNINIT、pid 设为 -1，清零等待状态、退出码和亲属指针，初始化链表。

## proc_init

Pre-Condition
物理内存和 Trap 已初始化，进程管理尚未启动。

Post-Condition
idle 为 PID 0，init 为 PID 1，两者具有有效的初始状态。

Case 1
idle 使用启动栈并成为 current，再创建 init 内核线程。创建失败时报告启动错误。

## kernel_thread

Pre-Condition
fn 是有效的内核线程入口。

Post-Condition
成功时返回新线程 PID，该线程首次运行能够调用 fn(arg)。

Case 1
准备入口、参数和 S 态执行现场，再通过进程创建接口登记线程。失败时返回错误码。

## init_main

Pre-Condition
init 已开始执行，进程管理与调度可用。

Post-Condition
启动一个用户程序，等待其及后续孤儿进程退出，最终检查进程和内存账目。

Case 1
用户程序退出后继续回收剩余子进程。全部结束后进入调试监控器。

## user_main

Pre-Condition
编译进内核的用户镜像符号有效。

Post-Condition
选定的用户 ELF 交给 kernel_execve。

Case 1
存在 TEST 配置时选对应镜像，默认选 exit。

## kernel_execve

Pre-Condition
当前执行流是具有内核栈的过渡线程。

Post-Condition
成功时从指定用户程序入口执行，失败时返回错误码。

Case 1
装载成功后准备可靠的临时帧，再转入异常返回汇编完成 S 态到 U 态切换。

Requirements
新帧与活动内核调用栈可能重叠，完成帧搬运后直接进入恢复路径。

## do_execve

Pre-Condition
当前进程有效，参数指定内存中的 ELF。

Post-Condition
成功替换映像并保留 PID，失败时返回错误并保留原程序。

Case 1
程序名或镜像地址非法时返回错误。

Case 2
新地址空间完整构造后再切换，最后释放旧地址空间的最后一个引用。

## load_icode

Pre-Condition
镜像范围已验证可读。

Post-Condition
成功时建立段映射、初始化用户栈，并设置新程序的 TrapFrame。

Case 1
检查 ELF 头和 PT_LOAD 范围，按权限装载文件字节，并对剩余内容清零。

Case 2
用户栈预留范围由常量确定，映射顶端四页，入口应落在有效可执行内容内。

Case 3
格式错误或分配失败时回收本次创建的资源并返回错误。

Requirements
新帧的 sp 指向用户栈顶，epc 指向 ELF 入口，SPP=0、SPIE=1、SIE=0。切换页表时处理 TLB，装载代码后同步指令流。

## do_wait

Pre-Condition
调用者是父进程，非空 code_store 应是有效的可写地址。

Post-Condition
成功时回写退出码并回收一个僵尸子进程，错误时保留仍需处理的资源。

Case 1
pid 为 0 时查找任意直接子进程，pid 为正时查找指定子进程。

Case 2
有僵尸子进程时先完成退出码回写，再取消登记并释放栈和 PCB。

Case 3
只有活子进程时睡眠，唤醒后重新检查。没有匹配子进程时返回 -E_BAD_PROC。

Requirements
检查条件和设置等待状态使用本核中断保护，回写失败时保留僵尸供重试。
````

### 检查与补充提问

````markdown
[PROMPT]
任务
请检查 kernel_execve 的新 TrapFrame 与当前调用栈是否可能重叠。还要考虑 ELF 来自旧用户栈的情况，给出先建立新映像、成功后切换并释放旧 mm 的处理，以及失败回收。

操作要求
请在项目中修改实际文件，保留框架已有逻辑和实验标记。按下面的接口清单与行为规格完成本模块。

输出要求
给出问题原因、对应修改和再次验证的方法，保留已通过的接口行为。

[RELY]
当前模块的源码和上面列出的结构体、宏及接口。结合已有输出核对分配、映射或寄存器操作。

[GUARANTEE]
必须实现或修改的接口如下。

```c
static int kernel_execve(const char *name, unsigned char *binary, size_t size);
static int load_icode(unsigned char *binary, size_t size);
int do_execve(const char *name, size_t len, unsigned char *binary, size_t size);
```

模块内的辅助函数可以按需添加，并尽量声明为 static。公开接口与头文件保持一致。

[SPECIFICATION]
## kernel_execve / do_execve / load_icode

Pre-Condition
前一阶段的实现已接入工程，需要检查上述问题对应的路径。

Post-Condition
相关接口满足前述完整规格，本次问题得到处理，修改位置和原因能够对应。

Requirements
对照已有实现逐项检查补充问题，并使用该模块的对应测试验证。
````

### 验证结果

exit、testbss 和 exec_check 分别检查运行回收、BSS 清零以及非法 ELF 和成功替换。[exec 专项测试](./logs/07-exec-check.log)

## 功能模块三　复制用户进程

### 需求分析

先确定 PCB、地址空间和物理页的归属，再检查子进程返回值与进程发布。页表回收检查中，发现只根据当前 VMA 涉及的目录项判断整张中间表是否可释放并不充分。

### 实现提示词

````markdown
[PROMPT]
任务
我已经能运行并等待一个用户程序，现在完成 fork。请修改 kern/process/proc.c、kern/mm/vmm.c 和 kern/mm/pmm.c，将进程现场、父子关系和用户地址空间复制接起来。

操作要求
请在项目中修改实际文件，保留框架已有逻辑和实验标记。按下面的接口清单与行为规格完成本模块。

输出要求
说明父子返回值为何不同，并检查 VMA、页面复制和失败回收。普通模式先使用立即复制。

[RELY]
proc_struct 的 context 用于调度切换，tf 保存用户寄存器。VMA 使用 [vm_start, vm_end) 半开区间，vm_flags 保存访问属性。可使用 alloc_proc、setup_kstack、copy_thread、get_pid、hash_proc、set_links、wakeup_proc、mm_create、setup_pgdir、get_pte、page_insert、page2kva、pte2page 和 alloc_page。CLONE_VM 表示共享同一个 mm。

[GUARANTEE]
必须实现或修改的接口如下。

```c
int do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf);
static int copy_mm(uint32_t clone_flags, struct proc_struct *proc);
static void copy_thread(struct proc_struct *proc, uintptr_t stack, struct trapframe *tf);
int dup_mmap(struct mm_struct *to, struct mm_struct *from);
int copy_range(pde_t *to, pde_t *from, uintptr_t start, uintptr_t end, bool share);
```

模块内的辅助函数可以按需添加，并尽量声明为 static。公开接口与头文件保持一致。

[SPECIFICATION]
## do_fork

Pre-Condition
当前进程有效，tf 包含待复制的执行现场。

Post-Condition
成功后子进程拥有独立 PCB 和内核栈并可被调度，父进程取得子 PID。

Case 1
按 PCB、内核栈、地址空间、现场的顺序准备资源，再发布进程。

Case 2
达到进程上限或分配失败时返回相应错误，并释放本次已取得的资源。

Requirements
分配 PID、登记哈希与亲属关系、唤醒子进程在同一个受保护的发布阶段完成。

## copy_mm

Pre-Condition
子 PCB 已创建，当前进程可能有用户 mm。

Post-Condition
子进程持有正确的 mm 引用和根页表物理地址。

Case 1
父进程无用户空间时保持内核线程路径。

Case 2
CLONE_VM 时共享同一 mm 并增加计数。

Case 3
普通 fork 时建立新 mm 与根页表，复制失败时完整清理目标空间。

## copy_thread

Pre-Condition
子进程内核栈已分配，父帧可读。

Post-Condition
子进程首次调度经过 forkret 恢复现场，用户返回值为 0。

Case 1
用户 fork 保持原用户栈指针和已推进的 epc。

Case 2
内核线程未传用户栈时使用新内核栈顶。

## dup_mmap

Pre-Condition
源 VMA 有序，目标 mm 与根页表已建立。

Post-Condition
目标获得相同区间和权限，以及对应的页面映射。

Case 1
按源顺序建立目标 VMA，并复制各区间映射。

Case 2
失败时返回错误，由 copy_mm 回收部分构造的空间。

Requirements
利用源链表有序的条件，直接追加目标 VMA。

## copy_range

Pre-Condition
区间位于用户空间，起止地址按页对齐。

Post-Condition
目标取得源区间已存在页的映射，引用和权限正确。

Case 1
普通复制时为已映射源页分配新物理页并复制全部内容。

Case 2
没有源映射时跳过，缺少下级页表时跳过该页表覆盖区间。

Case 3
共享方式的具体权限处理由 COW 规格补充，分配或插入失败时返回错误。

Requirements
映射通过页表接口建立，避免绕开引用计数和 TLB 更新。
````

### 检查与补充提问

````markdown
[PROMPT]
任务
请检查 exit_mmap 和 exit_range，考虑多个 VMA 共用中间页表的情况。先解除各 VMA 的叶映射，再检查整张表是否为空，解释如何避免遗漏目录项和提前释放。

操作要求
请在项目中修改实际文件，保留框架已有逻辑和实验标记。按下面的接口清单与行为规格完成本模块。

输出要求
给出问题原因、对应修改和再次验证的方法，保留已通过的接口行为。

[RELY]
当前模块的源码和上面列出的结构体、宏及接口。结合已有输出核对分配、映射或寄存器操作。

[GUARANTEE]
必须实现或修改的接口如下。

```c
void exit_mmap(struct mm_struct *mm);
void exit_range(pde_t *pgdir, uintptr_t start, uintptr_t end);
```

模块内的辅助函数可以按需添加，并尽量声明为 static。公开接口与头文件保持一致。

[SPECIFICATION]
## exit_mmap / exit_range

Pre-Condition
前一阶段的实现已接入工程，需要检查上述问题对应的路径。

Post-Condition
相关接口满足前述完整规格，本次问题得到处理，修改位置和原因能够对应。

Requirements
对照已有实现逐项检查补充问题，并使用该模块的对应测试验证。
````

### 验证结果

forktest 完成 32 个子进程的创建回收，forktree 检查多代进程关系和孤儿收养。[forktree](./logs/11-forktree-cow0.log)

## 功能模块四　退出、让出和终止

### 需求分析

先将退出和等待的资源分工写清，再检查让出和终止路径。首次评分为 123/130，forktest 已输出通过，但最终缺少 init check memory pass。串口中的断言定位到 PMM 空闲页账目。

### 实现提示词

````markdown
[PROMPT]
任务
我已完成 fork 和 wait，接下来实现 kern/process/proc.c 中的退出、主动让出和终止功能，并检查它们与调度器和进程树的配合。

操作要求
请在项目中修改实际文件，保留框架已有逻辑和实验标记。按下面的接口清单与行为规格完成本模块。

输出要求
逐项说明资源由谁释放、父进程何时唤醒，以及 kill 返回后目标何时退出。用 exit、yield、spin 和 waitkill 验证。

[RELY]
状态为 PROC_SLEEPING、PROC_RUNNABLE、PROC_ZOMBIE。WT_CHILD 表示等待子进程，WT_INTERRUPTED 表示可中断的等待，PF_EXITING 表示待退出。proc_struct 的 cptr、optr、yptr 维护子进程与兄弟关系。可调用 wakeup_proc、schedule、exit_mmap、mm_destroy 和本核中断保护接口。最后一个 mm 引用负责释放地址空间，do_wait 负责释放僵尸的内核栈及 PCB。

[GUARANTEE]
必须实现或修改的接口如下。

```c
int do_exit(int error_code);
int do_yield(void);
int do_kill(int pid);
```

模块内的辅助函数可以按需添加，并尽量声明为 static。公开接口与头文件保持一致。

[SPECIFICATION]
## do_exit

Pre-Condition
current 有效，正常退出对象是普通进程。

Post-Condition
当前进程留下退出码并进入僵尸态，CPU 调度到其他进程。

Case 1
idle 或 init 被要求退出时报告错误。

Case 2
普通进程退出时先切离旧页表，再释放对应的 mm 引用。

Case 3
唤醒等待中的父进程，将剩余子进程交给 init，必要时唤醒 init。

Requirements
进程树与退出状态在中断保护下修改。当前内核栈和 PCB 留给父进程最终回收。

## do_yield

Pre-Condition
当前进程正在执行。

Post-Condition
need_resched 被设置，函数返回 0。

Requirements
由公共调度路径完成切换。

## do_kill

Pre-Condition
参数是待查找的 PID。

Post-Condition
成功时登记退出意图，失败返回 -E_INVAL。

Case 1
合法的普通活动进程尚未标记退出时，设置 PF_EXITING，并唤醒可中断睡眠。

Case 2
PID 无效、目标是 init、目标已退出或已有退出标记时返回错误。

Requirements
目标由自己的退出路径清理资源。
````

### 检查与补充提问

````markdown
[PROMPT]
任务
请沿着 forktest 退出后的回收路径检查页表和 SLOB。判断 PMM 空闲页减少是对象未释放还是 SLOB 留作复用的 arena 页。分别统计 arena 页和堆在用字节，保留有效的资源回收检查。另请核对 OpenSBI 无输入时的返回值与控制台接口约定。

操作要求
请在项目中修改实际文件，保留框架已有逻辑和实验标记。按下面的接口清单与行为规格完成本模块。

输出要求
给出问题原因、对应修改和再次验证的方法，保留已通过的接口行为。

[RELY]
当前模块的源码和上面列出的结构体、宏及接口。结合已有输出核对分配、映射或寄存器操作。

[GUARANTEE]
必须实现或修改的接口如下。

```c
size_t slob_reserved_pages(void);
size_t kallocated(void);
static int init_main(void *arg);
int cons_getc(void);
```

模块内的辅助函数可以按需添加，并尽量声明为 static。公开接口与头文件保持一致。

[SPECIFICATION]
## slob_reserved_pages / kallocated / init_main / cons_getc

Pre-Condition
前一阶段的实现已接入工程，需要检查上述问题对应的路径。

Post-Condition
相关接口满足前述完整规格，本次问题得到处理，修改位置和原因能够对应。

Requirements
对照已有实现逐项检查补充问题，并使用该模块的对应测试验证。
````

### 验证结果

补充统计后普通复制和 COW 评分均为 130/130，exit、yield、spin 和 waitkill 有对应运行记录。[首轮评分](./logs/04-first-grade.log) · [回归评分](./logs/12-audit-grade-cow0.log)

## Challenge　写时复制

### 需求分析

先设计共享页、私有页和最后一个引用的状态，再检查用户写缺页及回收。随后沿 do_wait 检查到内核回写路径也会访问 COW 页，补充 copy_to_user 的处理。

### 实现提示词

````markdown
[PROMPT]
任务
普通 fork 已能运行，我想进一步实现 Challenge 的 COW。请修改 kern/mm/mmu.h、kern/mm/pmm.c、kern/mm/vmm.c、kern/mm/vmm.h、kern/trap/trap.c 和 Makefile，并在 user/cowcheck.c 增加验证程序。

操作要求
请在项目中修改实际文件，保留框架已有逻辑和实验标记。按下面的接口清单与行为规格完成本模块。

输出要求
解释原来可写的页、COW 页和真正只读页的区别，给出状态变化，并用测试与 PTE 观察验证共享和写入后的隔离。

[RELY]
Sv39 的 RSW 位可用于软件标记，PTE_COW 取 0x100。数据页的 Page.ref 记录映射引用，mm_count 记录共享地址空间的进程数。VMA 的 VM_WRITE 表示逻辑可写，PTE_W 决定硬件当前是否允许写入。写缺页使用 CAUSE_STORE_PAGE_FAULT，故障地址在 tf->tval。已有 page_insert、get_page、page_ref、tlb_invalidate、copy_to_user 和 user_mem_check。COW 为编译期开关。

[GUARANTEE]
必须实现或修改的接口如下。

```c
int copy_range(pde_t *to, pde_t *from, uintptr_t start, uintptr_t end, bool share);
int dup_mmap(struct mm_struct *to, struct mm_struct *from);
int resolve_cow(struct mm_struct *mm, uintptr_t addr);
bool user_mem_check(struct mm_struct *mm, uintptr_t addr, size_t len, bool write);
bool copy_to_user(struct mm_struct *mm, void *dst, const void *src, size_t len);
void exception_handler(struct trapframe *tf);
int main(void); /* user/cowcheck.c */
```

模块内的辅助函数可以按需添加，并尽量声明为 static。公开接口与头文件保持一致。

[SPECIFICATION]
## dup_mmap / copy_range

Pre-Condition
父子有各自的 mm 和页表，源用户映射有效。

Post-Condition
COW 模式下，父子共享源物理页并分别持有映射引用。

Case 1
原可写页清 W、置 COW；真正只读页保持写保护；已经是 COW 的页可继续共享。

Case 2
普通模式使用原有立即复制路径。

Case 3
复制中途失败时回收目标空间，父进程保留的数据仍可正常读取和在后续写入时处理。

Requirements
子映射建立成功后再修改父映射，并刷新父地址的旧 TLB 翻译。

## resolve_cow

Pre-Condition
mm 有效，addr 是准备写入的地址。

Post-Condition
成功后当前进程得到私有可写映射，失败时返回错误。

Case 1
VMA 允许写、PTE 为有效用户 COW 映射且页引用大于 1 时，分配副本并替换当前映射。

Case 2
引用等于 1 时在原页恢复 W 并清 COW。

Case 3
真正只读页、非法地址及无法分配页面时返回错误。

Requirements
替换映射、失效 TLB、减少旧页引用按此顺序完成。

## user_mem_check

Pre-Condition
参数给出完整地址范围和读写意图。

Post-Condition
仅当 VMA 与实际映射满足要求时返回真。

Case 1
合法 COW 页的逻辑写权限可以通过检查，但真正写入前仍需要私有化。

Case 2
空范围、地址溢出、缺少映射或访问权限不足时返回假。

## copy_to_user

Pre-Condition
目标范围通过用户写权限检查，源数据可读。

Post-Condition
成功回写后其他进程的共享数据保持原值。

Case 1
先准备目标涉及的全部 COW 页，再写入数据。

Case 2
准备失败时返回假，调用者保留尚未完成回收的对象。

## exception_handler 的 COW 分支

Pre-Condition
用户写入触发 store page fault。

Post-Condition
成功处理后重试原指令，失败时结束当前用户进程。

Requirements
COW 成功时保持 epc，ecall 的 epc 前移规则保持独立。

## cowcheck 的 main

Pre-Condition
测试通过 COW=1 构建，fork、wait 和 yield 可用。

Post-Condition
检查父子写入隔离、内核回写隔离和真正只读页保护。

Case 1
子进程改 value，父进程仍观察到原值。

Case 2
父进程经 waitpid 写退出码，另一个子进程看到自己的 status_slot 保持原值。

Case 3
父进程独占后再次写入正常；子进程写代码段应以 -E_FAULT 退出。
````

### 检查与补充提问

````markdown
[PROMPT]
任务
请检查 waitpid 回写退出码是否会向 COW 只读页写入。把完整范围检查、私有页准备和数据写入的顺序写清，并设计一个仍在读取旧值的子进程验证隔离。结合 Dirty COW 说明当前实现的适用条件。

操作要求
请在项目中修改实际文件，保留框架已有逻辑和实验标记。按下面的接口清单与行为规格完成本模块。

输出要求
给出问题原因、对应修改和再次验证的方法，保留已通过的接口行为。

[RELY]
当前模块的源码和上面列出的结构体、宏及接口。结合已有输出核对分配、映射或寄存器操作。

[GUARANTEE]
必须实现或修改的接口如下。

```c
bool copy_to_user(struct mm_struct *mm, void *dst, const void *src, size_t len);
int resolve_cow(struct mm_struct *mm, uintptr_t addr);
int main(void); /* user/cowcheck.c */
```

模块内的辅助函数可以按需添加，并尽量声明为 static。公开接口与头文件保持一致。

[SPECIFICATION]
## copy_to_user / resolve_cow / cowcheck

Pre-Condition
前一阶段的实现已接入工程，需要检查上述问题对应的路径。

Post-Condition
相关接口满足前述完整规格，本次问题得到处理，修改位置和原因能够对应。

Requirements
对照已有实现逐项检查补充问题，并使用该模块的对应测试验证。
````

### 验证结果

cowcheck 通过数据隔离和只读保护检查，GDB 记录物理页号及引用计数变化。Dirty COW 部分分析缺陷原因与回写防护，原始文件映射竞争的运行复现仍需相应接口。[COW 运行](./logs/06-cowcheck.log) · [COW 页表观察](./logs/10-cow-gdb.log)

## 思考题　用户程序预加载

### 需求分析

先沿 Makefile 找到用户 ELF 如何进入内核，再沿 user_main 和 load_icode 找到用户映射何时建立。

### 实现提示词

````markdown
[PROMPT]
任务
结合本工程说明用户 ELF 什么时候进入 RAM，什么时候成为用户进程的地址空间，再与常用操作系统的程序加载比较。

操作要求
结合指定源码分析，给出可以逐步检查的解释。

输出要求
按问题组织回答，并指出需要查看的代码或运行现象。

[RELY]
Makefile 的 USER_BINS 和内核链接规则，tools/user.ld，proc.c 中的 KERNEL_EXECVE、user_main、kernel_execve 和 load_icode。

[GUARANTEE]
需要给出的分析结果
1. 用户程序从编译、链接、镜像载入到进程装载的时间顺序。
2. 与文件系统加载、按需分页的区别。
3. 采用该方案的原因与代价。

[SPECIFICATION]
Pre-Condition
以工程实际构建方式和当前已实现的功能为依据。

Post-Condition
区分镜像中的 ELF 字节已在 RAM 和已经建立可执行的用户映射，说明本实验尚无文件系统时采用预嵌入的原因。
````

### 检查与补充提问

````markdown
[PROMPT]
任务
请把“ELF 字节已经在物理内存中”和“进程已经有可执行的用户映射”分开解释，并用本工程的构建和启动顺序核对。

操作要求
结合指定源码分析，给出可以逐步检查的解释。

输出要求
按问题组织回答，并指出需要查看的代码或运行现象。

[RELY]
当前模块列出的源码、指令反汇编与调试输出。

[GUARANTEE]
需要给出的分析结果
给出问题原因、可核对的代码位置和下一步观察方法。

[SPECIFICATION]
Pre-Condition
已有上述问题，需要结合真实工程进一步解释。

Post-Condition
解释与源码或调试记录相符，并给出具体检查方法。
````

### 验证结果

分析写入报告的预加载时机一节，并与文件系统加载和按需分页对照。[程序装载实现](../code/kern/process/proc.c)

## 分支任务　双重 GDB

### 需求分析

先定位当前 ELF 中的 ecall，再给两个调试器分配观察目标。加载用户符号后，syscall 的同名符号可能对应多处断点，检查时以实际 PC 和函数来源确认。

### 实现提示词

````markdown
[PROMPT]
任务
我需要完成双重 GDB 分支任务。请结合当前 exit 程序和 QEMU 4.1.1，给出从用户 ecall、内核分派到 sret 返回的逐步调试命令，并说明两个 GDB 分别观察什么。

操作要求
结合指定源码分析，给出可以逐步检查的解释。

输出要求
按问题组织回答，并指出需要查看的代码或运行现象。

[RELY]
bin/kernel、obj/__user_exit.out、user/libs/syscall.c、kern/syscall/syscall.c、kern/trap/trapentry.S，以及 QEMU 的 trans_ecall、riscv_cpu_do_interrupt、trans_sret、helper_sret。

[GUARANTEE]
需要给出的分析结果
1. 客体加载用户符号、定位 ecall 和 sret 的命令。
2. 宿主对同一次调用设置条件断点的命令。
3. 两个终端交替操作的顺序。
4. PC、sepc、scause、参数和 priv 的观察项。
5. TCG 与之前地址翻译调试之间的联系。

[SPECIFICATION]
Pre-Condition
程序已经编译，宿主使用带符号的 QEMU，RISC-V GDB 能连接其调试端口。

Post-Condition
能用同一个 ecall 的地址对应两端记录，并观察 U→S→U 的完整过程。单步 ecall 前后核对原地址，返回后核对下一条指令地址和返回值。宿主暂停时说明客体等待的原因，并给出远程超时配置。
````

### 检查与补充提问

````markdown
[PROMPT]
任务
我加载用户符号后，syscall 断点出现多个位置。请说明原因，给出由反汇编确定 ecall 地址、用文件限定内核 syscall、用 PC 条件过滤宿主异常的命令，并说明宿主 finish 后何时切回客体。

操作要求
结合指定源码分析，给出可以逐步检查的解释。

输出要求
按问题组织回答，并指出需要查看的代码或运行现象。

[RELY]
当前模块列出的源码、指令反汇编与调试输出。

[GUARANTEE]
需要给出的分析结果
给出问题原因、可核对的代码位置和下一步观察方法。

[SPECIFICATION]
Pre-Condition
已有上述问题，需要结合真实工程进一步解释。

Post-Condition
解释与源码或调试记录相符，并给出具体检查方法。
````

### 验证结果

截图显示 ecall 地址为 0x800136，宿主 priv 从 0 变为 1，再由 helper_sret 从 1 变为 0，客体继续于 0x80013a。[客体记录](./logs/08-guest-gdb.log) · [宿主记录](./logs/09-host-gdb.log)
