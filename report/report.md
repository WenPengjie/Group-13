# 实验报告

## 实验基本信息

| 项目 | 内容 |
|---|---|
| 实验名称 | Lab5 用户程序 |
| 小组成员 | 2511057-祝安毅、2511955-洪亮、2511565-闻鹏杰 |
| 完成日期 | 2026-11-19 |
| 测试日期 | 2026-12-02 |
| 实验资料 | [2026 版实验指导书](http://oslab.mobisys.top/lab2026/_book/lab5/lab5.html)、[练习与 Challenge](http://oslab.mobisys.top/lab2026/_book/lab5/lab5_2_1_exercises.html)、[实验报告要求](http://oslab.mobisys.top/lab2026/_book/lab5/lab5_5_lab_requirement.html) |

### 小组分工

| 成员 | 练习分工 | 报告分工 |
|---|---|---|
| 2511057-祝安毅 | 前置内存与 Trap 衔接、模块一、模块四、双重 GDB | 实验主线、系统调用、退出回收与调试 |
| 2511955-洪亮 | 模块二 | 首个用户进程、ELF 装载和预加载时机 |
| 2511565-闻鹏杰 | 模块三、COW | 进程复制、写时复制状态与专项测试 |

## 一、实验目的

1. 理清 `idle`、`init` 和首个用户进程的创建过程，理解内核装载 ELF 后怎样通过 `sret` 启动用户程序。
2. 掌握 RV64 下系统调用的寄存器约定、Trap 保存和恢复，以及内核的统一分派。
3. 理解 `fork`、`exec`、`exit` 和 `wait` 如何配合管理进程，并验证进程退出后的资源回收。
4. 在普通复制的基础上实现 COW，观察父子进程何时共享同一物理页、何时得到各自的页面。

## 二、实验环境

Windows / WSL2 Ubuntu 26.04.1 LTS，QEMU 4.1.1 模拟 RV64 单核 `virt`，128 MiB 内存，使用 Sv39 和 OpenSBI v0.4。交叉工具为 SiFive GCC-Metal 10.2.0 与 GDB-Metal 10.1。构建使用 GNU Make 4.4.1、Python 3.14.4。双重调试还使用带符号的 QEMU 4.1.1 和宿主 GDB 17.1。[环境日志](./logs/01-environment.log)

| 成员 | AI 编程工具 | 底层模型 |
|---|---|---|
| 2511057-祝安毅 | Codex | GPT-6.1-Sol |
| 2511955-洪亮 | DeepSeek | DeepSeek V4 |
| 2511565-闻鹏杰 | Codex（ChatGPT） | gpt-6.1-sol |

## 三、实验整体逻辑分析

### 3.1 本章节的逻辑主线

Lab4 里的线程切换只涉及内核的运行现场。Lab5 加入了用户地址空间以后，一条执行链多了两个环节。调度到进程时要选对 `satp`，进入或退出内核时要选对栈和特权级。第一次执行由内核构造 TrapFrame，之后每次 `ecall` 则由 Trap 入口为这个进程重新保存现场。

```text
idle → schedule → init_main → kernel_thread(user_main)
  → kernel_execve → do_execve → load_icode → forkrets → sret → U 态 _start
  → ecall → __alltraps → trap → exception_handler → syscall → do_*
  → __trapret → sret → 用户程序继续执行
```

### 3.2 功能的逐步实现

1. 先迁入 Lab2～Lab4 的内存和线程基础，并补齐 Trap 的双向恢复。后续装载、复制、释放都要用同一套页表接口。
2. 接通系统调用分派，再实现首个用户程序的启动，先用最短的输出和退出路径验证访存权限、栈及返回地址。
3. 加入 `fork` 的地址空间复制和父子关系，再以 `wait`、`exit`、`kill` 核对睡眠、唤醒、退出和最终回收。
4. 普通复制通过后，用相同的生命周期测试验证 COW，再观察两种写入路径的实际 PTE 变化。

## 四、实验内容与实现

### 前置练习　迁入 Lab2～Lab4

**负责人**　2511057-祝安毅

从 DTB 确定 RAM 范围，保留固件、内核和 `Page` 描述符。Best-Fit 找最小的够用空闲块，释放后合并相邻块。课程脚本检查管理器名，因此仍通过 Lab5 的 `default_pmm_manager` 导出。线程切换使用 `switch_to` 保存被调用者寄存器，并通过轮转调度分配 CPU，同时保留 Lab5 唤醒时清除 `wait_state` 的行为。启动页表使用 1 GiB 叶映射，`check_boot_pgdir` 直接核对其地址和权限。普通用户页操作仍按 4 KiB 页查找。[前置提示词](./prompt.md)

### 功能模块一　用户态系统调用

**负责人**　2511057-祝安毅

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

用户库用 `a0` 传编号，`a1`～`a5` 传参数。这个寄存器约定由本实验的用户库和内核共同定义。硬件发生 Trap 时会写入 `sepc` 与 `scause`，汇编入口通过 `sscratch` 切到内核栈，把通用寄存器和 CSR 保存进帧，再清零 `sscratch`，供嵌套的 S 态 Trap 识别。软件只给用户 `ecall` 的 `epc` 加 4。分派表先检查编号上界和空项，再由 `sys_*` 转接到进程操作。普通调用把结果写回本帧的 `a0`，`exit` 会离开当前执行流，成功的 `exec` 则从新程序入口继续。退出 Trap 时，若将返回 U 态，会把弹出 TrapFrame 后的内核栈顶存回 `sscratch`，并最后恢复用户 `sp`。[Trap 汇编](../code/kern/trap/trapentry.S) · [分派实现](../code/kern/syscall/syscall.c)

#### 最终提示词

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

#### 实现迭代过程

1. 检查框架用户库时发现，变参函数固定读取五个参数，调用方实际可能一个也没有传。原汇编又用 `sd` 写到 C 的 `int ret`。改用固定参数和寄存器约束，空出来的参数传零，用 C 转换返回值。
2. 在恢复现场时分别检查 U 态和 S 态。课程注入用例验证了 `getpid`、非法编号以及 `epc += 4`，双重 GDB 验证了真正由用户指令触发的往返。

**本模块验证结果。** 课程注入的 `test_lab5_syscall` 断言检查 `getpid`、非法编号和返回地址推进，`hello` 检查用户输出和 PID。实际 `ecall → sret` 往返另由两个 GDB 观测。[评分](./logs/04-make-grade.log) · [客体调试](./logs/08-guest-gdb.log)

### 功能模块二　启动首个用户进程

**负责人**　2511955-洪亮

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

`proc_init` 注册启动执行流为 PID 0，再创建 PID 1 的 `init`。新 PCB 的 `exit_code`、`wait_state` 和亲属指针一并清零。遗漏这些字段时，进程可能被误当成正在等待，或把旧堆内容当成兄弟节点。`init_main` 启动 `user_main`，后者根据构建选项选择嵌入的用户 ELF。

`load_icode` 检查 ELF 类型、程序头和每个 `PT_LOAD` 的范围，逐页装载文件字节，补零页边界及 BSS。它按段标志设置 R/W/X，并给用户栈预留 1 MiB 虚拟范围、映射顶端 4 页。入口必须落在某个可执行段的文件内容中。装载成功后切换根页表、刷新 TLB，旧 `mm` 的最后一个引用才能释放。随后 `fence.i` 同步指令流。新帧将 `epc` 改为 ELF 入口、`sp` 设为 `USTACKTOP`，并设置 `SPP=0`、`SPIE=1`。同一个 PID 下的用户态 `exec` 可直接借用已有 Trap 返回路径。[进程实现](../code/kern/process/proc.c)

指导书按“回收旧 mm 后加载新程序”介绍替换流程。本实现先构造新 `mm`，装载成功后再切换并释放旧 `mm`，这样用户栈中的 ELF 源数据在加载期间仍可读取，失败也能返回原程序。成功路径仍会回收旧空间的最后一个引用。这里的用户栈只映射顶端 16 KiB，尚未实现向下按需增长，其余预留范围的访问会触发未处理缺页并结束进程。

第一条用户指令的经过如下。调度器选中 `user_main` 对应的可运行进程，`proc_run` 把上下文切换给它。新线程通过 `forkret` 和第一次 `sret` 先进入 S 态的 `kernel_thread_entry`，再调用 `user_main`。装载完成后，`kernel_execve` 关闭本核中断，把临时帧搬到内核栈顶并跳到 `forkrets`。汇编从帧恢复 `sstatus`、`sepc` 和寄存器。第二次 `sret` 依据 `SPP=0` 进入 U 态，从 ELF 的 `_start` 取指，随后才会调用用户 `main`。

#### 最终提示词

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

#### 实现迭代过程

1. 核对内核线程调用栈时发现，创建线程时保存帧的栈顶区域会被之后的 C 调用复用。先在当前栈帧准备上下文，最后由汇编从高地址向低地址搬运并直接恢复，可以处理重叠。
2. 用户传入的 ELF 可能位于旧栈。如果先释放旧 `mm`，装载时就读不到镜像。改为在新页表里完整构造，成功后切换并回收。回归测试检查短 ELF、非法指针、错误段长度，随后用旧栈中的有效镜像替换进程并退出 37。

**本模块验证结果。** `exit` 验证用户程序启动与父进程等待，`testbss` 验证 BSS 清零，`exec_check` 验证错误输入返回和成功替换后退出 37。这里的 `exec` 接收内存中的 ELF 和大小，接口尚未扩展到文件路径及参数列表。[评分](./logs/04-make-grade.log) · [exec 回归](./logs/07-exec-check.log)

### 功能模块三　复制用户进程

**负责人**　2511565-闻鹏杰

```c
int do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf);
static int copy_mm(uint32_t clone_flags, struct proc_struct *proc);
int dup_mmap(struct mm_struct *to, struct mm_struct *from);
int copy_range(pde_t *to, pde_t *from, uintptr_t start, uintptr_t end, bool share);
```

`do_fork` 先准备 PCB、内核栈、地址空间和子进程的 TrapFrame，再在关中断期间分配 PID、挂上哈希表和进程树、唤醒子进程。父进程由系统调用拿到新 PID。子进程通过 `forkret` 恢复帧时，`a0` 已被清零，`epc` 是推动过的 `ecall + 4`，所以双方接下来会沿同一段用户代码的不同分支执行。

`copy_mm` 对无用户地址空间的内核线程直接返回，`CLONE_VM` 增加同一个 `mm` 的引用。普通 `fork` 新建根页表，并从头到尾复制已排好序的 VMA，直接挂到目标链表末尾。`copy_range` 找不到最下级页表时跳到下一个 2 MiB 边界，有叶映射才分配目标页、复制 4 KiB 和建立映射。失败时先清目标地址空间，再释放内核栈和 PCB。[页复制](../code/kern/mm/pmm.c) · [VMA 复制](../code/kern/mm/vmm.c)

#### 最终提示词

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

#### 实现迭代过程

检查框架的 `exit_range` 时发现，一个 VMA 只覆盖中间页表中的一部分。按这部分判断整表能否释放，可能漏掉未覆盖的有效目录项或空目录。改成先解除所有 VMA 的叶映射，再检查整张下级表是否为空，最后才拆掉目录。官方 `forktest` 验证了 32 个子进程的创建与回收。

**本模块验证结果。** `forktest` 覆盖 32 个子进程的创建与回收，`forktree` 覆盖多代父子关系和孤儿收养。两种复制模式都有对应的运行记录。[评分](./logs/04-make-grade.log) · [普通复制进程树](./logs/11-forktree-cow0.log) · [COW 进程树](./logs/11-forktree-cow1.log)

### 功能模块四　退出、让出和终止

**负责人**　2511057-祝安毅

```c
int do_exit(int error_code);
int do_yield(void);
int do_kill(int pid);
```

`do_exit` 先切回启动页表并减少旧地址空间引用，再填写退出码和 `PROC_ZOMBIE`。等候子进程的父进程会被唤醒。若退出进程还有子进程，内核把它们交给 `init`。退出进程仍在用自己的栈，`do_wait` 负责检查父子关系、回写退出码、取消登记并释放栈和 PCB。回写失败时僵尸仍可重试。父进程没有可回收子进程但有活着的子进程时，按 `WT_CHILD` 睡眠。

`do_yield` 只设置 `need_resched`，时钟中断也会置位。调度由用户 Trap 返回前的公共路径执行。`do_kill` 为合法目标设置 `PF_EXITING`，并唤醒可中断的睡眠者。目标在从用户 Trap 或等待路径继续时进入退出流程。这样 `spin` 里的用户程序即使一直计算，也会被时钟打断并最终回收。[进程控制实现](../code/kern/process/proc.c)

#### 最终提示词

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

#### 实现迭代过程

1. 首轮评分为 123/130。`forktest` 打印通过后，内核在检查 PMM 空闲页时触发断言。SLOB 会保留已经扩张的 arena 页，释放其上的对象并不会增加 PMM 空闲页。加上 arena 页与在用字节计数，同时核对页总量和堆对象账目，两项都回到启动前的基线。[首轮评分](./logs/04-first-grade.log)
2. 默认 QEMU 试跑还发现调试监控器重复输出提示符。OpenSBI `sbi_console_getchar` 的 `-1` 表示暂时没有字符，控制台层把它转换成 `getchar` 循环等待所用的 0。[控制台实现](../code/kern/driver/console.c)

**本模块验证结果。** `yield` 检查让出后的继续执行，`spin` 检查运行中进程响应终止，`waitkill` 检查终止正在等待的父进程后，剩余子进程能被收养和回收。`kill` 成功返回表示已登记退出请求，最终回收由目标退出及父进程等待共同完成。[评分](./logs/04-make-grade.log) · [等待期间终止](./logs/11-waitkill-cow0.log)

### Challenge　Copy on Write

**负责人**　2511565-闻鹏杰

默认 `COW=0` 按基本练习立即复制。用 `COW=1` 构建时，原来可写的用户页先清除 W，借 Sv39 的 RSW 位标记 `PTE_COW`，父子各自留一个 PTE 指向同一 PPN，物理页引用加一。父进程的旧 TLB 翻译也要失效。只读代码页同样可以共享，PTE 不设置 COW 位。

下面的状态描述当前进程某个虚拟地址的映射。Private 表示 W=1、COW=0 的私有可写页，Shared 表示 W=0、COW=1 且物理页引用大于 1，Sole 表示标记仍为 COW、物理页引用已降到 1。真正的只读页保持 W=0、COW=0，写入会失败。COW 数据页的 `Page.ref` 统计页面映射引用，`mm_count` 统计共享同一个地址空间的进程，两种计数用途不同。

```mermaid
stateDiagram-v2
    [*] --> Private: 进程映射可写页
    Private --> Shared: fork 后清 W 置 COW
    Shared --> Private: 写入且引用大于 1，分配并复制
    Shared --> Sole: 其他进程解除或替换映射，引用降到 1
    Shared --> Shared: 再次 fork 或仍有多个引用
    Sole --> Private: 写入时原地恢复 W
    Sole --> Shared: 再次 fork
    Private --> [*]: 解除映射
    Shared --> [*]: 本进程解除映射并减引用
    Sole --> [*]: 解除最后一个映射
```

COW 的写缺页入口检查用户可写 VMA、有效用户叶 PTE 和 COW 位。多引用时，先分配一页并复制，再切换故障进程的映射，减少旧物理页引用。引用已经为 1 时只改权限。两种情况下都刷新该地址的 TLB 并重试原写指令。真正的只读页和未映射页会让当前进程退出。内核向用户地址写入退出码时也会触及共享页，因此 `copy_to_user` 先检查整段范围并拆分相关 COW 页，再写入。[COW 实现](../code/kern/mm/vmm.c) · [最终提示词及修订](./prompt.md)

**失败路径与临界区。** 子进程映射成功后才把父映射改成 COW。若后续某页分配失败，会回收半成品子进程的映射及其引用，父进程中已降权的页仍可在下一次写入时恢复或拆分，原数据有效。处理写缺页时若无法分配私有页，用户异常路径以 `-E_NO_MEM` 退出当前进程，旧映射留到退出回收。若内核回写准备失败，`do_wait` 返回错误并保留僵尸子进程，用户数据尚未写入。修改 PTE、刷新 TLB、减少旧页引用按此顺序完成，避免继续使用已释放的页。本实现依赖单核和内核态不被时钟抢占，准备 COW 页的路径不会主动调度。

#### 最终提示词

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

#### 实现迭代过程

首次规格覆盖用户写缺页和物理页引用，复查 `do_wait` 时补上了内核回写。若直接向 COW 地址执行内核 `memcpy`，会在 S 态写只读页时触发内核异常，本实现通过 `copy_to_user` 显式准备可写私有页。`cowcheck` 中的观察子进程反复读取 `status_slot`，同时父进程通过 `waitpid` 回写另一子进程的退出码，以此检查兄弟进程不会看到父进程的内核回写。

在 `cowcheck` 中，客体 GDB 观察到三个过程。这样可以区分「写后数据正确」和「写前确实共享」。

| 观测 | 写入前 | 写入后 |
|---|---|---|
| 子进程写 `value`（VA `0x802000`） | 父子都指向 PPN `0x804db`，引用 2，W=0、COW=1 | 父页仍为 `0x804db`，子页变为 `0x804eb`，双方引用都为 1 |
| `waitpid` 内核回写（VA `0x801000`） | PPN `0x804da`，引用 2 | 换成 `0x804ec`，W=1、COW=0 |
| 父进程独占后写 `value` | PPN `0x804db`，引用 1，W=0、COW=1 | PPN 保持 `0x804db`，W=1、COW=0 |

同一用例也检查了父子数据隔离和只读段的写保护。最后，`init` 检查进程链和内存账目。[COW 串口日志](./logs/06-cowcheck.log) · [COW GDB 日志](./logs/10-cow-gdb.log)

复现时先执行 `make clean`，再执行 `make -j4 build-cowcheck COW=1` 和 `make qemu COW=1`。切回基本练习同样先清理，再以 `COW=0` 构建。`COW` 是编译期开关，已生成的对象文件需要重新编译。

**Dirty COW 对照。** Linux CVE-2016-5195 涉及内核取用户页路径上的 COW 竞争。完成 COW 后，旧逻辑在重试时丢掉了写意图，后续取到的页可能已与第一次检查时不同。上游修复保留了写请求信息，并用单独的状态与 PTE 脏位核对当前映射是否已经完成 COW。本实验运行于单核，内核态不会被时钟抢占，没有 `get_user_pages`、文件后备映射或可并行更换映射的接口。这里实际落实的措施是用 PTE 标记辨认 COW，并在 `copy_to_user` 回写前准备私有可写页。若把实验扩展到多核，需要在同一同步范围内核对 VMA、PTE、引用以及写入时仍然有效的映射，并让其他 CPU 的旧 TLB 翻译失效。[Linux 上游修复说明](https://lists.ubuntu.com/archives/kernel-team/2016-October/080535.html)

本次记录提供上述竞争的原因分析与回写隔离验证。Linux 文件后备映射中原始竞争的运行复现，需要补上实验尚未具备的文件映射和并发改映射接口。

### Big Challenge　用户程序的预加载时机

**负责人**　2511955-洪亮

构建时，用户 C 和汇编先独立链接成 `obj/__user_*.out`，再由链接器以二进制数据的形式纳入内核镜像。QEMU 把镜像加载至物理地址 `0x80200000` 时，这些 ELF 字节便随内核进入 RAM。直到 `user_main` 选中一个 ELF 并调用 `kernel_execve`，内核才按它的 `PT_LOAD` 把代码和数据放进新建的用户地址空间。前一步是镜像数据驻留，后一步才建立进程可用的映射。

通用操作系统通常在收到 `execve` 请求后，从文件系统定位和校验可执行文件，建立段映射，常在有访问需求时才通过页缓存和缺页路径取入相应页面，还可交给动态链接器处理依赖。Lab5 先把测试 ELF 链进内核，再按段立即装载。这让实验可以在尚无文件系统时集中验证权限、地址空间和进程生命周期，代价是内核镜像增大，测试程序集合由构建决定。

### 分支任务　双重 GDB 调试系统调用和返回

**负责人**　2511057-祝安毅

以默认 `exit` 的第一次 `SYS_putc` 为样本。宿主 GDB 启动带符号的 QEMU 4.1.1，以 `-S -gdb tcp:127.0.0.1:19051` 暂停客体启动。客体 GDB 加载 `bin/kernel` 后执行 `add-symbol-file obj/__user_exit.out`，以 `target remote 127.0.0.1:19051` 连接。内核中的 ELF 数据不自动为 GDB 提供用户函数符号，因此要把单独链接的用户 ELF 加入符号表。先从反汇编定位 `sys_putc` 中的 `ecall` 和 `__trapret` 中的 `sret`，再分别在两端设置断点。[课程调试说明](http://oslab.mobisys.top/lab2026/_book/lab5/lab5_4_gdb_ecall.html)

宿主 GDB 使用下面两个条件断点跟踪同一次调用。`finish` 用于读取 helper 返回后的状态，随后继续运行 QEMU，客体 GDB 才会收到此次单步的结果。重新编译后，可用 `riscv64-unknown-elf-objdump -d obj/__user_exit.out` 确认新的 `ecall` 地址。

连接客体前可用 `set remotetimeout unlimited` 避免宿主 GDB 长时间暂停 QEMU 时出现远程超时。若该版本拒绝此取值，可改用较大的秒数，例如 `set remotetimeout 600`。宿主暂停 QEMU 时，客体 GDB 也会等待，两个终端需要交替继续执行。

```gdb
break riscv_cpu_do_interrupt if cs->exception_index == 8 && ((RISCVCPU *)cs)->env.pc == 0x800136
break helper_sret if env->sepc == 0x80013a
```

| 阶段 | 客体 GDB | 宿主 GDB |
|---|---|---|
| 发起调用 | `pc=0x800136`，`a0=30`，`a1=73`（字符 I） | `riscv_cpu_do_interrupt` 收到 cause 8，当前 `priv=0` |
| 陷入 S 态 | 入口观察到 `sepc=0x800136`、`scause=8` | 委托后 `priv=1`，`pc=0xffffffffc0200d30`，保留原 `sepc` |
| 内核分派 | `current->tf->epc=0x80013a`，`a0=30` | 由 uCore 处理字符输出 |
| 返回 | `sret` 前 `sepc=0x80013a`、`a0=0`，单步后 `pc=0x80013a` | `helper_sret` 以该 `sepc` 返回，`priv` 从 1 变 0 |

QEMU 的 `trans_ecall` 生成异常路径并退出当前翻译块。运行时的 `riscv_cpu_do_interrupt` 根据当前特权级确定 ecall 的异常号，读取 `medeleg`，再写入 S 态的异常寄存器并把 PC 设为 `stvec`。QEMU 4.1.1 的 `trans_sret` 生成对 `helper_sret` 的调用，后者取出 `sepc`，更新模拟的状态位和特权级。宿主回溯中的 `code_gen_buffer` 表明 helper 是由 TCG 生成的宿主代码调用的。

本次调试还有两个容易混淆的现象。加载用户符号后，直接对 `syscall` 设断点会出现多个位置，因为内核分派函数和用户封装具有同名符号，实际记录用 `x/i`、PC 和参数核对命中位置。另一个现象是，宿主日志的 `sret` 前后 `mstatus` 从 `0x8000000000046020` 变为 `0x8000000000046002`。本机 QEMU 4.1.1 的 `target/riscv/op_helper.c` 在 `helper_sret` 中把 SPIE 赋给 SIE，随后将 SPIE 清零。这是当前模拟器版本的实际行为，应与 `load_icode` 主动设置初始 TrapFrame 的 SPIE 区分。用户程序首次正常运行和中断返回的证据仍以实际 PC、特权级和寄存器为准。

调试时，先根据反汇编确认当前 ELF 的指令地址，再请 AI 检查同名函数断点的区别和宿主条件断点的写法。随后按两个终端交替操作，用 `sepc` 和 `epc+4` 对照同一次调用的记录。[调试提示词与补充问题](./prompt.md)

Lab2 的地址翻译调试也经过 TCG。客体访存可从生成的宿主代码查软件 TLB，未命中才进入慢路径来解释地址。两次实验分别观察访存翻译和处理特权指令，底层都由 QEMU 将客体指令翻译后执行。[客体 GDB 原始记录](./logs/08-guest-gdb.log) · [宿主 GDB 原始记录](./logs/09-host-gdb.log)

## 五、测试与验证

课程 `tools/grade.sh`、`tools/inject.py` 和原测试程序用于两轮评分。汇总如下。

测试先检查基本练习，再使用 COW 模式运行同一套课程用例，最后补充 exec、写时复制和进程关系的专项测试。课程评分工具及原有用户测试与框架文件保持一致。

| 项目 | 结果 | 日志 |
|---|---|---|
| 默认 `make -j4`、`make qemu` | 用户程序 `exit` 输出 `waitpid 3 ok.` 和 `exit pass.`，最后通过内存回收自检 | [编译](./logs/02-build.log)、[串口](./logs/03-make-qemu.log) |
| `make grade`，普通复制 | 13 个程序均通过，`130/130` | [评分](./logs/04-make-grade.log) |
| `make grade COW=1` | 同一组 13 个程序均通过，`130/130` | [评分](./logs/05-make-grade-cow.log) |
| `cowcheck` | 私有数据、退出码回写、只读保护和回收通过，PTE 变化见 GDB 日志 | [串口](./logs/06-cowcheck.log)、[GDB](./logs/10-cow-gdb.log) |
| `exec_check` | 错误输入返回错误码，合法 ELF 替换后退出 37，回收通过 | [串口](./logs/07-exec-check.log) |
| `forktree`、`waitkill` | 两种模式均通过回收检查。前者生成深度为 4 的进程树，后者终止正在等待的父进程和运行中的子进程 | 普通复制 [forktree](./logs/11-forktree-cow0.log)、[waitkill](./logs/11-waitkill-cow0.log)，COW [forktree](./logs/11-forktree-cow1.log)、[waitkill](./logs/11-waitkill-cow1.log) |
| 2026-12-02 回归测试 | 分别重新构建普通复制和 COW 模式，两轮评分均为 `130/130` | [普通复制回归](./logs/12-audit-grade-cow0.log)、[COW 回归](./logs/12-audit-grade-cow1.log) |

课程自带的 `testbss.c` 包含故意越界写，编译器对该行给出 `-Warray-bounds`。这个测试用来确认未映射访问会中止用户进程。正常 QEMU 运行最后留在内核监控器，批量采集串口时在结果输出后使用 `timeout` 停止。

![make qemu 运行终端](./images/make-qemu.png)

![评分终端输出 130/130](./images/make-grade.png)

![COW 专项测试通过及内存回收](./images/cowcheck.png)

![exec 专项测试通过及内存回收](./images/exec-check.png)

![用户态 ecall 指令和调用参数](./images/gdb-ecall.png)

![宿主处理 ecall，特权级从 U 态转为 S 态](./images/gdb-host-ecall.png)

![宿主执行 helper_sret，特权级从 S 态返回 U 态](./images/gdb-host-sret.png)

![客体执行 sret 并返回用户程序](./images/gdb-sret.png)

![forktree 进程树与内存回收](./images/forktree.png)

![waitkill 终止与内存回收](./images/waitkill.png)

## 六、实验总结与收获

### 对操作系统的理解

| 实验知识点 | 对应原理及本实验中的体现 |
|---|---|
| Trap 与特权级 | CPU 保存少数关键 CSR，内核汇编维护其余寄存器和栈。`ecall` 触发同步异常，内核根据约定读取请求，`sret` 恢复执行。 |
| PCB 与上下文 | `context` 保存调度切换需要的被调用者寄存器，`trapframe` 保存被打断或首次构造的完整现场。两者的保存频率和用途不同。 |
| VMA、页表和 TLB | VMA 记录地址区间与逻辑权限，PTE 记录当前映射和硬件权限。COW 时 VMA 可写而 PTE 暂时只读，软件借缺页完成复制，权限变更后由 `sfence.vma` 处理旧翻译。 |
| 退出与等待 | 运行中的进程先回收本身的用户映射并登记退出结果，父进程随后回收身份和内核栈。阻塞、唤醒和重判条件共同避免错过退出事件。 |

OS 原理中的多核抢占和跨核 TLB 同步、本地文件系统与页缓存、动态链接、交换机制、按需文件分页和完整信号语义，在这次单核实验中没有对应实现。

### AI 协作开发的经验

这次实验中，我们先根据指导书列出每个模块的接口和检查条件，再围绕当前模块向 AI 提问。比如做系统调用时，先确定寄存器约定和返回地址，再检查用户库封装。做 COW 时，先考虑用户写缺页，随后沿着 `waitpid` 的退出码回写路径补上内核写入的情况。把这些条件写进规格后，检查生成代码时就有明确的依据。

测试结果也需要看完整。首轮运行中，`forktest` 已打印通过，但之后没有出现 `init check memory pass.`。继续查看串口断言，才定位到 SLOB 缓存页与 PMM 空闲页的统计口径问题。后续提问围绕具体错误、相关代码和预期状态展开，修改后重新评分。双重 GDB 则帮助我们把寄存器传参、异常入口和返回用户态的过程对应起来，比只看函数调用更容易理解上下文切换。
