# Lab6 提示词与调试记录

这次实验从 Lab5 的调度代码接着做。下面把实现时需要弄清的问题、用到的提示词和测试后的追问按模块整理。四段式提示词写的是各模块最后采用的规格，追问根据代码和运行记录归纳。

## 前置练习　Lab5 的哪些代码可以接着用？

先看 `priority.c`。它一开始就会调用 `lab6_setpriority`，循环中还要读时间。如果直接用 Lab5 的系统调用表覆盖这次的版本，两个入口都会丢掉。迁移时先把这点列进依赖。

### 实现提示词

```text
[PROMPT]
Lab5 已经能运行用户程序了。请对照这次发的 lab6_new，先找出哪些地方能接着用，哪些地方直接复制会把新接口覆盖掉。把内存、Trap、进程和系统调用接好，列出启动时可以检查的输出。

[RELY]
上次的 Best-Fit、Sv39、SLOB、TrapFrame 和普通 fork 都已通过测试。Lab6 新增了 sched_class、SYS_gettime 和 SYS_lab6_set_priority。进程表还要给 find_proc 和 wait 使用。

[GUARANTEE]
保留 page_init、get_pte、copy_range、switch_to、do_fork、do_execve、do_wait、do_exit 和 syscall 的原型。用户库仍能调用 gettime_msec() 和 lab6_setpriority(uint32_t priority)。

[SPECIFICATION]
前置条件：使用本组 Lab5 的实现和本次发放的头文件。
正常路径：先恢复内存自检和上下文切换，再让 priority 经 fork 创建子进程，父进程能取回每个退出码。
边界情况：系统调用参数按 RV64 的寄存器宽度传递。未注册调用返回 -E_INVAL，创建失败要回收已申请的资源。
完成条件：保留本章的就绪队列和时钟分发入口，能看到页表自检、用户程序启动和最后的内存回收结果。
```

**接着检查**　内存自检全过之后，还能从哪里看出用户进程确实完成了创建和回收？

看父进程打印的五个 `main: pid` 和 `acc`。这些值来自 `waitpid` 取回的退出码。最后还要等到 `init check memory pass.`，才能确认内核完成了回收检查。[启动记录](./logs/qemu-default.log)

## 模块一　进程在什么时候入队？

### 先比较两个版本

> Lab5 的 schedule 会沿着 proc_list 找到可运行的进程。Lab6 的 pick_next 只看运行队列。如果仍然只改 state，刚 fork 的孩子能被选到吗？

从 `do_fork` 往下看，孩子先有内核栈、地址空间和执行现场，再建立父子关系，最后才由 `wakeup_proc` 入队。这个顺序也解释了为什么 `alloc_proc` 只初始化节点。

### 编译后的追问

> trap.c 同时报 current 未声明、PF_EXITING 未声明，还说 do_exit 是隐式声明。这三个名字在哪里定义或声明？对照两版 sched.h，看是否只缺了同一个头文件。

Lab5 的 `sched.h` 包含 `proc.h`，Lab6 这里只前置声明了 `struct proc_struct`。在 `trap.c` 直接包含 `proc.h` 后，这三个报错和警告一起消失。最终提示词把这条依赖写进了时钟处理的要求。[第一次编译](./logs/first-build.log) · [修正后的编译](./logs/build.log)

### 最终提示词

```text
[PROMPT]
Lab5 在 wakeup_proc 里把状态改成 RUNNABLE 后就能调度了。Lab6 多了一个运行队列，这一步还够吗？请沿着 fork 到第一次被选中的路径检查，再补上 PCB 初始化和时钟分支。

[RELY]
对照 proc.h、sched.h、sched.c 和 trap.c。alloc_proc 已经 memset 整个 PCB。框架提供 sched_class_proc_tick 和队列操作，trap 返回前会检查 need_resched。

[GUARANTEE]
static struct proc_struct *alloc_proc(void);
void interrupt_handler(struct trapframe *tf);
void wakeup_proc(struct proc_struct *proc);
void schedule(void);

[SPECIFICATION]
alloc_proc：分配失败返回 NULL。成功时保留页表和亲属字段初始化，rq 为空，时间片和 stride 为 0，权重为 1。run_link 自指，斜堆节点清空，此时先不入队。
wakeup_proc：进程转为可运行时清 wait_state，非当前的普通进程入队一次。重复唤醒不能重复挂节点。
interrupt_handler：直接包含 proc.h。时钟到达后续设下一事件并累加 ticks，current 有效才分发 tick。其余中断沿用原有处理。
schedule：在关本地中断的区间清请求。仍可运行的普通进程归队，选中后出队，队列为空就选 idle。若选回自己，跳过上下文切换。
```

**再检查一个分支**　如果队列里只有当前进程，它的时间片用完会怎样？当前进程先归队，得到新时间片，随后又被选中并出队。此时 `runs` 加一，`next == current`，可以省掉 `switch_to`。

## 模块二　RR 如何处理主动让出和时间片耗尽？

### 实现提示词

```text
[PROMPT]
假设 A 还剩两个 tick 就主动 yield，B 正在排队。请先推一遍下次轮到谁、A 还剩多少时间，再在 default_sched.c 里实现 RR，用两个 PCB 验证刚才的推导。

[RELY]
schedule 已经把 pick_next 和 dequeue 分成两次调用。run_list 是带哨兵的双向链表，run_link 是 PCB 里的节点。MAX_TIME_SLICE 为 5，idle 由框架处理。

[GUARANTEE]
static void RR_init(struct run_queue *rq);
static void RR_enqueue(struct run_queue *rq, struct proc_struct *proc);
static void RR_dequeue(struct run_queue *rq, struct proc_struct *proc);
static struct proc_struct *RR_pick_next(struct run_queue *rq);
static void RR_proc_tick(struct run_queue *rq, struct proc_struct *proc);
用 default_sched_class 注册这五个接口。

[SPECIFICATION]
init：空表自指，计数为 0，独立初始化时也设置时间片上限。
enqueue：要求节点已脱链且 rq 为空。插到队尾，记录归属并增加计数。余片在 1 至 5 之间就保留，否则补到 5。
pick_next：空表返回 NULL，非空返回队首，调用前后链表和计数相同。
dequeue：检查归属和计数，list_del_init 后清 rq 并减少计数。
proc_tick：正数才减 1，到 0 设置 need_resched，再来一个 tick 仍是 0。用 priority 对照不同权重下的工作量。
```

### 用两个例子检查

> A 主动让出和 A 用完时间片都会走 enqueue。怎样验证这两条路径保留了不同的余量？只测一个进程，能发现队首、队尾写反了吗？

先给 A 留 2 tick，给 B 一个超过上限的值。入队后分别检查 2 和 5。取出 A，让它连续收到三个 tick，余量应为 1、0、0。A 再入队后应补到 5，同时下一位是 B。这样既检查了计数，也检查了顺序。[检查源码](../code/tools/check_sched.c) · [运行结果](./logs/stride-shares.log)

### 拓展问题

- **优先级 RR。** 将规格改为“每级一个 FIFO，同级按时间片轮转，优先选最高非空级。低级任务等到阈值就提升一级”。设计一组同级任务验证轮转，再让高级任务不断到达，检查低级任务能否获得 CPU。
- **多核 RR。** 将依赖补为每核的 current、idle 和运行队列。要求写清队列锁、跨核迁移时的加锁顺序、唤醒 IPI 和负载均衡。让两个核心并发唤醒同一个任务，检查它至多入队一次且不会同时运行在两核上。

## 模块三　Stride 的两秒结果为什么和权重有差距？

### 实现提示词

```text
[PROMPT]
把 RR 换成 Stride，先看斜堆怎么调用比较器。假如两个进程的 stride 分别是 0xfffffffe 和 2，跨过回绕点后该选谁？请把这个例子也加进检查里。

[RELY]
lab6_stride 是 uint32_t。skew_heap_merge 检查 comp(a,b) == -1。schedule 在 pick_next 后立即删除选中的根，当前进程用完时间片后才重新入队。

[GUARANTEE]
static int proc_stride_comp_f(void *a, void *b);
static void stride_init(struct run_queue *rq);
static void stride_enqueue(struct run_queue *rq, struct proc_struct *proc);
static void stride_dequeue(struct run_queue *rq, struct proc_struct *proc);
static struct proc_struct *stride_pick_next(struct run_queue *rq);
static void stride_proc_tick(struct run_queue *rq, struct proc_struct *proc);
把五项调度操作注册到 stride_sched_class，保留切回 RR 的入口。

[SPECIFICATION]
比较：先算无符号差，再按 int32_t 判断方向。要求活跃进程的进度差小于半个计数空间。相同进度按 PID 排序，结果限制为 -1、0、1。
队列：初始根为 NULL。入堆、删堆均更新根、rq 和计数。出队后清空节点。正常轮转保留累计值，新进程和唤醒者从最近选中时的虚拟进度开始。
选择：空堆返回 NULL。选最小者，保存加步长前的值，再增加 BIG_STRIDE / weight。零权重按 1 处理，商至少为 1。
计时：沿用 RR 的时间片规则。运行 priority，保留五个 acc 原值，检查长期份额和权重的关系。
```

### 第一次检查　先看评分到底检查了什么

> make grade 已经是 60/60，为什么 priority 打出的五个数是 1 2 2 3 3？请逐项看 grade.sh 的断言，再看 priority.c 最后一行是怎么算的。

评分脚本会检查两个类的接口、启动输出、优先级设置和进程回收。比例要另算。比如第二个孩子的 `1,016,000 / 676,000 ≈ 1.503`，刚过取整到 2 的界线。另一次默认启动中 `1,024,000 / 684,000 ≈ 1.497`，就取整到 1。[评分脚本](../code/tools/grade.sh) · [两秒对照](./logs/priority-stride.log) · [默认启动](./logs/qemu-default.log)

### 第二次检查　只延长时间会怎样？

> 先保留两秒的输出。让同一个程序再跑到 20000 ms，时间片、权重和循环都不改。请用每个 acc 除以五个 acc 的总和，再和权重除以 15 比较。

权重 1 的目标份额是 6.67%，两秒测到 9.88%，二十秒测到 7.00%。五个进程里最大的绝对偏差从 3.22 个百分点降到了 0.33 个百分点。[二十秒记录](./logs/priority-long.log)

### 补充验证　能直接数出每个进程获得的时间片吗？

> 子进程第一次运行前，内核已经调用过一次 pick_next。请单独调用项目里的 Stride 调度类，按 priority.c 的顺序先选中、再设置权重。让五个进程一直就绪，每次跑满 5 tick，分别数到第 40 和第 400 片。

```text
[PROMPT]
扩展 tools/check_sched.c，比较固定轮数下的实际获选次数，保留原来的边界测试。

[RELY]
使用现有 stride_sched_class，创建 PID 为 3 至 7 的五个 PCB，初始权重都为 1。每轮依次调用 pick_next、dequeue、proc_tick 和 enqueue。

[GUARANTEE]
在 make check-sched 中调用 check_stride_shares。调度函数使用内核原有实现，测试端只准备输入和统计次数。

[SPECIFICATION]
选中后设置 current，按 PID 赋目标权重 1 至 5。运行满一片后检查时间片归零和重调度标志，再让 current 归队。每轮结束应有五个进程。在 40 和 400 片时输出各自次数。400 片时检查每个进程偏离理想份额不超过两片。
```

得到的次数分别为 `4 6 8 10 12` 和 `28 54 80 106 132`。第一次的 4 片占 10%，第二次的 28 片占 7%。这个测试统计调度次数，QEMU 统计忙循环次数，两个量给出了相近的趋势。[补测日志](./logs/stride-shares.log)

## Challenge 1　长作业排在前面会怎样？

### 实现提示词

```text
[PROMPT]
先把一个长作业放在两个短作业前面，再让三个作业一样长。请在同一个用户程序里比较 FIFO、非抢占 SJF、RR 和加权策略，分别看谁先响应、谁先完成。

[RELY]
复用 RR 的链表操作。gettime_msec 返回经过的时间，cpu_ticks 统计当前进程得到的 tick。fork 会在孩子执行用户代码之前唤醒它。

[GUARANTEE]
实现 fifo_sched_class、sjf_sched_class 和 user/schedbench.c。用户程序可调用 set_burst_hint(unsigned int ticks) 和 cpu_ticks(void)。

[SPECIFICATION]
入队前：父进程先设预计长度再 fork，让孩子第一次入队就带有长度信息。
排序：FIFO 追加到队尾。SJF 按预计长度升序，同长度保留到达顺序，未知长度排最后。两者在阻塞、退出或主动让出时换人。
测量：两组工作量为 24、4、12 和 10、10、10 tick。用每个孩子的服务 tick 控制工作量。用 fork 前、首次执行和结束时的读数算响应与周转，父进程从退出码取数。
输出：各策略跑三轮，列出每组的平均响应、平均周转和最大响应，注明时钟精度。
```

**追问**　如果等子进程自己调用 `set_burst_hint`，SJF 第一次选它时能看到长度吗？

孩子要先被选中，才能执行自己的第一条用户指令。所以把设置提示的动作放到父进程 `fork` 之前，由孩子继承。混合组中，第二个创建的 4 tick 作业在 FIFO 下等了 240 ms，在 SJF 下首次响应为 0 ms。两组都按创建顺序打印结果，实际运行顺序要看响应时间。[FIFO](./logs/bench-fifo-1.log) · [SJF](./logs/bench-sjf-1.log)

## Challenge 2　按实际用时记账会有什么变化？

### 实现提示词

```text
[PROMPT]
Stride 在进程被选中时就加了一次步长。如果进程只运行了一个 tick 就让出 CPU，怎么按已经用掉的时间比较公平性？请用同一套负载实现并检查一个简化的 CFS。

[RELY]
使用 PCB 中的 64 位 vruntime、权重和队列的 min_vruntime。单核环境每 tick 约 10 ms，队列规模很小，可以复用现有双向链表。

[GUARANTEE]
实现 cfs_enqueue、cfs_pick_next、cfs_tick，用 cfs_sched_class 接入，初始化和出队复用已有函数。

[SPECIFICATION]
入队：把落后于 min_vruntime 的值提高到该下界，再按虚拟运行时间升序插入，相同值排在已有节点后。
选择：空队列返回 NULL，否则取首项并更新下界。
计时：每个服务 tick 增加 2^32 / weight，零权重按 1。队首虚拟运行时间更小时请求调度，同时维护下界。
验证：用 priority 看权重，用等长负载看首次响应。说明按 tick 计时对很短的运行片段有什么限制。
```

**追问**　等长的三个作业都要 10 tick，为什么简化 CFS 下第三个作业 20 ms 就响应了，三个作业的周转时间却都是 300 ms？

前两个进程各跑一个 tick 后，第三个进程就有机会执行。完成时刻取自子进程读到服务 tick 达标之后。最后一个 tick 也可能触发切换，进程要等下一次被选中才能读时间并退出。首次响应和程序记录的结束时间对应不同的指令位置。[等长组记录](./logs/bench-cfs-1.log) · [计时位置](../code/user/schedbench.c)

## 最后核对

> 对照 RR、Stride 两次评分以及 waitkill、forktree 的输出，检查运行时选中的调度类、父子进程的退出情况和内存回收。逐行核算实验表格，保留两秒和二十秒的原始结果，注明测量单位和取整方式。

两次评分均为 60/60。RR 下的忙循环子进程可以被终止，Stride 下的进程树打印了 31 个节点，两项都通过回收检查。[RR 评分](./logs/grade-rr.log) · [Stride 评分](./logs/grade.log) · [waitkill](./logs/waitkill.log) · [forktree](./logs/forktree.log)

