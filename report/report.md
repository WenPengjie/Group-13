# 实验报告

## 实验基本信息

| 项目 | 内容 |
|---|---|
| 实验名称 | Lab6 进程调度 |
| 小组成员 | 2511057-祝安毅、2511955-洪亮、2511565-闻鹏杰 |
| 完成日期 | 2026-11-19 |
| 补测日期 | 2026-12-14 |
| 课程评分 | RR 和 Stride 分别运行 `make grade`，均为 60/60 |
| 实验资料 | [实验指导书](http://oslab.mobisys.top/lab2026/_book/lab6/lab6.html) · [练习及两个 Challenge](http://oslab.mobisys.top/lab2026/_book/lab6/lab6_2_1_exercises.html) · [实验报告要求](http://oslab.mobisys.top/lab2026/_book/lab6/lab6_5_labs_requirement.html) |

### 小组分工

| 成员 | 练习分工（按源码学号标记） | 报告分工（按模块） |
|---|---|---|
| 2511057-祝安毅 | 前序实验衔接、PCB 初始化和时钟中断 | 框架分析、调度流程图、编译与回归测试 |
| 2511955-洪亮 | RR、FIFO、SJF 和用户态测量 | 时间片轮转、响应时间和周转时间对比 |
| 2511565-闻鹏杰 | Stride、简化 CFS 和调度边界检查 | 斜堆、权重比例和虚拟运行时间 |

## 一、实验目的

1. 从一次时钟中断追到下一次用户态执行，分清提出调度请求、选择进程和切换上下文的时机。
2. 在 ucore 的调度类接口下实现 RR，观察时间片和就绪队列怎样决定进程第一次得到 CPU 的时间。
3. 用斜堆实现 Stride，检验不同优先级的长期 CPU 份额。通过 FIFO、SJF 和简化 CFS 比较公平性、响应时间和周转时间。[课程实验目的](http://oslab.mobisys.top/lab2026/_book/lab6/lab6_1_goals.html)

## 二、实验环境

Windows 下运行 WSL2 Ubuntu 26.04.1 LTS。工具为 SiFive GCC-Metal 10.2.0、GDB-Metal 10.1、GNU Make 4.4.1、Python 3.14.4。QEMU 4.1.1 使用单核运行的 RV64 `virt` 机器与 OpenSBI v0.4。内核的一个时钟 tick 约 10 ms，RR 和 Stride 的整片为 5 tick，约 50 ms。[环境日志](./logs/environment.log) · [启动日志](./logs/qemu-default.log)

| 成员 | AI 编程工具 | 底层模型 |
|---|---|---|
| 2511057-祝安毅 | Codex | GPT-6.1-Sol |
| 2511955-洪亮 | DeepSeek | DeepSeek V4 |
| 2511565-闻鹏杰 | Codex（ChatGPT） | gpt-6.1-sol |

### AI 协作方式

这次用 Codex 辅助实现调度类、排查编译问题和跑测试。下面各节保留最终提示词，调试时补充的问题和检查结果放在[提示词与调试记录](./prompt.md)。

## 三、实验整体逻辑分析

### 3.1 子进程什么时候才算排上了队？

Lab5 里，父进程 `fork` 之后，内核把孩子的状态改成 `PROC_RUNNABLE`。即使没有单独给它排队，`schedule` 沿着全局进程表找一圈也能找到它。到了 Lab6，如果只照搬这一步，就会出现一个矛盾：进程表里明明有一个可运行的孩子，调度类却可能返回空队列。

区别在于 `pick_next` 只看就绪队列。因此这次先沿着 `do_fork → wakeup_proc → enqueue` 看孩子怎样进入队列，再沿着 `schedule → pick_next → dequeue → proc_run` 看它怎样获得 CPU。两段接通以后，换调度算法就有了共同的起点。[调度框架](../code/kern/schedule/sched.c)

### 3.2 为什么先做 RR，再做 Stride？

RR 可以直接按队列顺序推演。假如 A 正在运行，B 在等，A 用完时间片之后就应该轮到 B。这个例子能同时检查时钟有没有扣时间片、A 有没有回到队尾、B 有没有在执行前出队。

接下来再让五个孩子做同样的计算，只改变权重。RR 下它们完成的工作量接近，Stride 下权重大的孩子应该做得更多。实验中最值得追下去的现象就出现在这里：评分已经满分，第一次两秒测试的比例却是 `1 2 2 3 3`。第五节用两种办法检验了这个差距。

## 四、实验内容与实现

### 前置练习 · 迁入 Lab2 至 Lab5

**负责人**　2511057-祝安毅

Lab2 至 Lab5 的物理页分配、Sv39 页表、TrapFrame、`switch_to` 和用户进程管理沿用本组前序实现。本次默认使用普通页复制。合并时需要特别检查两处接口。

- `priority.c` 要设置权重和读取时钟，系统调用表里要保留 `SYS_lab6_set_priority` 和 `SYS_gettime`。后者把全局 `ticks` 乘 10，得到毫秒数。
- `list_link` 仍用于全局进程表。一个进程睡眠时还得能被父进程找到，但不能被调度器选中，所以 RR 另用 `run_link`，Stride 另用斜堆节点。[系统调用表](../code/kern/syscall/syscall.c) · [进程结构](../code/kern/process/proc.h) · [前置提示词](./prompt.md)

### 功能模块一 · PCB、时钟与调度框架

**负责人**　2511057-祝安毅

```c
static struct proc_struct *alloc_proc(void);
void interrupt_handler(struct trapframe *tf);
void sched_init(void);
void wakeup_proc(struct proc_struct *proc);
void schedule(void);
```

#### 任务一　既然已经清零，为什么还要初始化链表？

`alloc_proc` 里的 `memset` 已经让 `rq` 为空、`time_slice` 和 `lab6_stride` 为 0。可空链表要求前后指针都指向自己，两个空指针不能通过 `list_empty` 的判断。因此这里还要用 `list_init` 初始化 `run_link`，用 `skew_heap_init` 初始化斜堆节点，再把默认权重设为 1。等内核栈、页表、上下文和父子关系都建好，`do_fork` 才调用 `wakeup_proc`。[PCB 初始化和创建顺序](../code/kern/process/proc.c) · [链表定义](../code/libs/list.h)

#### 任务二　一个 tick 会引起一次切换吗？

Lab5 收到时钟中断就给当前进程置 `need_resched`。如果照搬这句，设定的 5 tick 时间片就失去了作用。现在 `IRQ_S_TIMER` 先调用 `clock_set_next_event()`，再把 `ticks` 加一。`current` 有效时才交给 `sched_class_proc_tick`。普通进程增加一个服务 tick，再由策略决定要不要让出 CPU。idle 只设置重调度请求。其他中断沿用原来的诊断逻辑。[时钟处理](../code/kern/trap/trap.c)

#### 任务三　框架和具体算法怎样配合？

| 调度类字段 | 调用时机 | 本次用法 |
|---|---|---|
| `name` | `sched_init` 完成时 | 打印正在使用的策略，便于核对实际运行的内核 |
| `init` | 绑定调度类后，第一次唤醒前 | 准备空链表或空堆、队列计数和时间片上限 |
| `enqueue` | 非当前进程被唤醒，或当前普通进程在调度时仍可运行 | 将进程加入该策略的就绪队列 |
| `pick_next` | 每次 `schedule` 选择下一进程时 | 返回候选者，Stride 还在此按权重记一次步长 |
| `dequeue` | 选中候选者之后、交给 `proc_run` 之前 | 脱链或删堆，清除队列归属 |
| `proc_tick` | 普通进程收到时钟节拍时 | 更新策略状态，必要时提出调度请求 |

**函数指针和运行队列。** 从唤醒一个进程的角度看，只需调用一次 `enqueue`。具体是插到链表尾，还是按 stride 合并到斜堆，由初始化时选中的函数指针决定。Lab5 的代码没有独立的 `struct run_queue`，Lab6 把 `proc_num`、`max_time_slice` 和两种容器的入口放在一起。RR 能在常数时间取队首，Stride 也能直接取最小值。两种策略各用自己的容器，避免了每次选人都扫描全局进程表。[调度类和队列定义](../code/kern/schedule/sched.h)

**启动顺序。** `kern_entry` 进入 `kern_init`，控制台、设备树、物理内存、中断入口和虚拟内存初始化后，依次执行 `sched_init → proc_init → clock_init → intr_enable → cpu_idle`。这个顺序不能随便交换，因为 `proc_init` 创建 init 时就会用到就绪队列。[启动代码](../code/kern/init/init.c)

**三个函数的分工。** `sched_init` 初始化定时器链表，把 `sched_class` 指向选定实例，设置时间片上限，再调用该类的 `init`。`wakeup_proc` 负责把等待进程变为可运行，清除 `wait_state`，并给非当前进程排队。`schedule` 关本地中断、清掉本次请求，按进程状态决定当前进程能否归队，然后选人、出队并更新 `runs`。如果只有自己能运行，选出来的还是自己，此时可以省掉 `proc_run`。

**调度请求和切换时机。** 用户态进程用完时间片后，`proc_tick` 设置 `need_resched`，`trap` 在准备返回用户态时检查它。内核态被打断时不会走这条抢占路径。`yield` 也会设置标志。进程在 `wait` 中睡眠或在 `exit` 中成为僵尸后直接调用 `schedule`，这两种情况都要跳过当前进程归队这一步。

```mermaid
flowchart TD
    T["IRQ_S_TIMER"] --> I["续设时钟，ticks 加一"]
    I --> V{"current 有效？"}
    V -->|否| R["返回原执行现场"]
    V -->|是| C["sched_class_proc_tick"]
    C -->|普通进程| P["累计服务 tick，调用策略的 proc_tick"]
    C -->|idle| D["置 need_resched，cpu_idle 循环检查"]
    P --> U{"从用户态陷入且需要重调度？"}
    Y["用户进程 yield，置 need_resched"] --> U
    U -->|否| R
    U -->|是| S["schedule 关本地中断，清标志"]
    D --> S
    W["wait 睡眠或 exit 退出"] --> S
    S --> E{"当前是可运行的普通进程？"}
    E -->|是| A["enqueue 当前进程"]
    E -->|否| N["pick_next"]
    A --> N
    N -->|有候选者| Q["dequeue 候选者"]
    N -->|无候选者| F["选 idle"]
    Q --> H["next 的 runs 加一"]
    F --> H
    H --> J{"next 与 current 相同？"}
    J -->|是| O["恢复中断状态，继续执行"]
    J -->|否| B["proc_run 切换页表和上下文"]
    B --> K["从被选进程的现场继续执行"]
```

**切换调度类。** RR 的五个函数注册在 `default_sched_class` 中。选择 `SCHED=rr` 时，`sched_init` 通过 `LAB6_SCHED_CLASS` 绑定这个实例。默认构建选用 `stride_sched_class`。再增加一种算法时，需要实现回调、在头文件声明实例、在 Makefile 中登记选择项。切换后检查启动行的 `sched class`，可以确认运行的内核用的是哪一种策略。[构建配置](../code/Makefile)

#### 最终提示词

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

#### 第一次编译遇到的问题

最先报错的是 `trap.c:93`，提示 `'current' undeclared`。再往下看，`do_exit` 也没有声明，`PF_EXITING` 同样找不到。这三个名字都来自 `proc.h`。对比两版头文件就能解释为什么同一段代码在 Lab5 可以编译：上次 `sched.h` 包含了 `proc.h`，这次只对 `struct proc_struct` 做了前置声明。

于是把追问缩小到“这三个名字依赖哪个头文件”，在 `trap.c` 直接加上 `#include <proc.h>`。重新编译后，三条相关诊断都消失了，内核能够启动到 `priority`。[第一次编译](./logs/first-build.log) · [修正后的输出](./logs/build.log)

### 功能模块二 · Round Robin

**负责人**　2511955-洪亮　[RR 源码](../code/kern/schedule/default_sched.c)

```c
static void RR_init(struct run_queue *rq);
static void RR_enqueue(struct run_queue *rq, struct proc_struct *proc);
static void RR_dequeue(struct run_queue *rq, struct proc_struct *proc);
static struct proc_struct *RR_pick_next(struct run_queue *rq);
static void RR_proc_tick(struct run_queue *rq, struct proc_struct *proc);
```

#### 先把两个进程的顺序推一遍

设 A 正在运行，B 已在队列里。无论 A 主动让出 CPU，还是把时间片用完，只要它仍可运行，就会先排到 B 后面。两种情况的区别要等 A 再次运行时才能看出来。

| A 归队前的情况 | 归队后从队首到队尾 | 这次选中 | A 下次运行时的余片 |
|---|---|---|---|
| 还剩 2 tick 就调用 yield | B、A | B | 2 tick |
| 第 5 个 tick 到达，余片变 0 | B、A | B | 5 tick |
| A 正在等待子进程 | B | B | 唤醒后按剩余值决定 |

`RR_init` 建立带哨兵的空表。`list_add_before(head, node)` 把节点插到哨兵前面，正好是队尾。`RR_pick_next` 在非空时用 `list_next` 和 `le2proc` 取出队首对应的 PCB。之后框架还会调用 `RR_dequeue`，所以删除节点只在后者做一次。出队时 `list_del_init` 让节点恢复自指，同时清空所属队列并减少计数。这几步都是 O(1)。

这里有两层防重复的检查。已经可运行的进程又被唤醒时，框架不会再排一次队。若内部调用绕过了这层保护，入队断言还会检查 `rq == NULL` 和节点是否已脱链。队列为空时返回 `NULL`，由框架选择 idle。

#### 最终提示词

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

#### 用边界测试核对推导

课程 RR 检查一次通过。再给 A 留 2 tick，给 B 一个超过上限的值，分别入队后检查 A 保留 2、B 补到 5。取出 A 连续调用三次 `proc_tick`，余片依次是 1、0、0。A 重新入队后，队首是 B，A 也重新得到 5 tick。这个测试覆盖余片和队尾顺序，主动让出对应的调用路径由 `do_yield` 和 `trap` 解释。[边界测试](../code/tools/check_sched.c) · [运行结果](./logs/stride-shares.log)

QEMU 里给五个孩子分别设置权重 1 到 5。RR 下完成次数最多的是 1,388,000，最少的是 1,348,000，相差约 3%。这与 RR 只看排队顺序和剩余时间片的实现相符。[RR 权重实验](./logs/priority-rr.log)

#### 时间片大小的影响

RR 的好处是持续就绪的进程会轮到，入队和选取开销固定。缺点是长短作业和不同权重得到同样的轮转机会。片长缩短可减少队尾首次等待，但会增加上下文切换和缓存扰动，片长过长则会让短作业跟在长作业后面。本次 50 ms 的片长下，等长批次第三个作业首次运行等了 100 ms，恰好是前两个完整时间片。

#### 拓展思考

带优先级的 RR 可要求“每级一个 FIFO，选最高非空级，同级仍轮转，长期等待通过老化逐级提升”。当前只有一份 `current` 和运行队列，关本地中断只能保护本核。多核提示词需规定每核状态、队列锁、迁移加锁次序、跨核唤醒和负载均衡，验收时应检查进程不会同时在两核运行。[完整拓展提示词](./prompt.md)

### 功能模块三 · Stride Scheduling

**负责人**　2511565-闻鹏杰　[Stride 源码](../code/kern/schedule/default_sched_stride.c)

```c
static int proc_stride_comp_f(void *a, void *b);
static void stride_init(struct run_queue *rq);
static void stride_enqueue(struct run_queue *rq, struct proc_struct *proc);
static void stride_dequeue(struct run_queue *rq, struct proc_struct *proc);
static struct proc_struct *stride_pick_next(struct run_queue *rq);
static void stride_proc_tick(struct run_queue *rq, struct proc_struct *proc);
```

#### 权重越大，为什么每次加的数反而越小？

把权重分别为 1 和 2 的两个进程放在一起看。为了方便手算，暂时把大常数取为 12。A 每次被选中就加 12，B 每次加 6，两者初值都为 0，A 的 PID 较小。

| 选择前的 (A, B) | 本次选择 | 选择后的 (A, B) |
|---|---|---|
| (0, 0) | A | (12, 0) |
| (12, 0) | B | (12, 6) |
| (12, 6) | B | (12, 12) |

三次之后两者又在同一起点，B 获得了两片。一般地，进程 i 被选中 nᵢ 次，累计增加的值约为 nᵢ × BIG_STRIDE / wᵢ。每次只推进最小者，所以持续就绪的进程之间最多相差一个最大步长。运行的片数增多后，这个有界差值占总进度的比例越来越小，于是各进程的 nᵢ/wᵢ 逐渐接近。对于能用完整片的 CPU 密集任务，获选比例也近似于 CPU 时间比例。频繁主动让出、步长整除截断或极大权重下的最小步长限制都会影响这种近似。

#### 斜堆和回绕是怎么处理的？

代码使用 `BIG_STRIDE = 0x7fffffffU`。权重 0 按 1 处理，除法得到的步长至少为 1。队列保存最近一次选中时、尚未增加步长的虚拟进度。新进程或睡眠后返回的进程从这里开始，当前进程正常轮转则保留累计值。这样活跃进程的进度差小于 32 位计数空间的一半，才可以用带符号的差判断先后。

例如 A 的值是 `0xfffffffe`，B 已经绕回到 `2`，A 还比 B 少 4。先做无符号减法，再把结果转为 `int32_t`，本机得到 −4。这里还有一个容易漏掉的细节，`skew_heap_merge` 写的是 `comp(a,b) == -1`。所以比较器要把 −4 转成 −1 返回。若两者相等，再按 PID 排序。[斜堆比较位置](../code/libs/skew_heap.h) · [回绕用例](../code/tools/check_sched.c)

取根是 O(1)，入堆和删根的摊还开销为 O(log n)。`pick_next` 修改根节点的进度后，框架会在同一个关中断区间内立即删除该根。此时左右子堆内部的次序仍然成立，合并即可。插入和删除后都必须把返回的新根写回队列。

#### 最终提示词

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

#### 从评分结果追到第一次计费

第一轮 `make grade` 通过了，`priority` 却打印出 `1 2 2 3 3`。对照评分脚本发现，它检查了调度类接口、五个权重是否设置以及进程能否退出，最后一行的比例还得单独验证。

回到 `priority.c` 和 `stride_pick_next`，可以看到一个先后关系。孩子要先被选中，才有机会执行 `lab6_setpriority(i + 1)`。而第一次选中时，内核已经按默认权重 1 给它加过一次步长。于是先保留原来的两秒结果，再做二十秒对照，最后用主机测试直接统计固定轮数下的获选次数。第五节列出了这两种观察结果。[用户程序](../code/user/priority.c) · [调度函数](../code/kern/schedule/default_sched_stride.c)

### Challenge 1 · FIFO、SJF 和调度指标

**负责人**　2511955-洪亮

#### SJF 第一次选人时，从哪里知道作业有多长？

如果让孩子自己设置预计长度，它已经得到过一次 CPU，最需要比较长度的第一次选择就错过了。测试里由父进程先调用 `set_burst_hint`，再 `fork`。孩子继承这个值，第一次入队时就能参与排序。

FIFO 复用 RR 的队尾插入和队首选择。SJF 入队时按预计长度升序查找位置，同长度保持先来先服务，未知长度排到末尾。两者的 tick 回调都不主动抢占，运行者在阻塞、退出或主动让出时才换人。SJF 入队 O(n)，取队首 O(1)。[策略实现](../code/kern/schedule/default_sched.c) · [测试程序](../code/user/schedbench.c)

#### 最终提示词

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

#### 测量方法和结果

混合组按 24、4、12 tick 创建，等长组为 10、10、10 tick。所有子进程权重为 1。父进程在每次 fork 前记到达时间 a，子进程首次读取时钟记 s，读到自己的服务 tick 达标后记 f。响应为 s−a，周转为 f−a，包含 fork 开销。时间单位为 ms，时钟分辨率为 10 ms，子进程通过退出码回传两个间隔，父进程在回收后打印。每种策略各启动三轮，每轮跑两组。下表为每策略每种负载九个作业样本的均值，最长响应取九个样本最大值。

| 策略 | 混合平均响应 | 混合平均周转 | 混合最长响应 | 等长平均响应 | 等长平均周转 | 等长最长响应 |
|---|---:|---:|---:|---:|---:|---:|
| FIFO | 173.3 | 306.7 | 280 | 100.0 | 200.0 | 200 |
| SJF | 66.7 | 200.0 | 160 | 100.0 | 200.0 | 200 |
| RR | 46.7 | 266.7 | 90 | 50.0 | 300.0 | 100 |
| Stride | 46.7 | 266.7 | 90 | 50.0 | 300.0 | 100 |
| 简化 CFS | 10.0 | 276.7 | 20 | 10.0 | 300.0 | 20 |

**手算一次混合组。** FIFO 让 24 tick 的长作业先跑，后两个作业分别等待 240 和 280 ms。SJF 的完成顺序是 4、12、24 tick，三个完成时刻依次是 40、160、400 ms，平均周转就是 (40 + 160 + 400) / 3 = 200 ms。4 tick 作业因此少等了 240 ms，代价是长作业要等 160 ms 才首次运行。[FIFO 第一轮](./logs/bench-fifo-1.log) · [SJF 第一轮](./logs/bench-sjf-1.log)

**等长组里有一个容易误读的数字。** RR 下三个进程首次响应分别为 0、50、100 ms，记录的周转时间却都是 300 ms。按 5 tick 一片推算，A 在 200 ms 时已经拿够 10 个服务 tick。但第 10 个 tick 恰好触发重新调度，A 要等 B 和 C 各跑完一片，才有机会再次执行 `cpu_ticks()`、跳出循环并读取结束时间。因此表里量到的是用户程序读到完成条件的时刻，可能晚于内核记下最后一个服务 tick 的时刻。[RR 第一轮](./logs/bench-rr-1.log) · [测量代码](../code/user/schedbench.c)

三轮数据在 10 ms 分辨率下相同。等长时 SJF 和 FIFO 的次序相同。所有作业等权时，Stride 和 RR 的两组指标也相同，只有换成不同权重的 `priority` 才能看出两者的差别。[各轮原始记录](./logs/)

**适用范围。** FIFO 适合简单的非交互批处理，长作业会阻挡队尾。SJF 适合能估计长度的批作业，持续到达短作业会让长作业久等。RR 适合强调轮流响应的分时任务。Stride 适合按固定权重分配长期份额，简化 CFS 则适合比较按已用服务量追求公平的效果。本程序给了 SJF 准确提示，实际系统的 burst 估计会有误差，轮询系统调用和 tick 采样也让实验不能给出纯上下文切换耗时。

### Challenge 2 · 简化 CFS

**负责人**　2511565-闻鹏杰

#### 如果进程只运行了一个 tick 呢？

Stride 在进程被选中时就加一步。如果两个进程同权，一个每次只跑 1 tick 就主动让出，另一个每次能跑满 5 tick，按获选次数看起来一样，实际占用的时间却不同。简化 CFS 改在每个服务 tick 上更新 64 位 `vruntime`，每次增加 `2^32 / weight`。相同的运行时间下，权重越大，虚拟运行时间增加得越慢。

就绪队列按虚拟运行时间升序排列，同值按入队顺序。进程唤醒时先和 `min_vruntime` 取较大值，避免长时间睡眠使它一直排在最前面。当前进程的虚拟运行时间一旦超过队首，就请求调度。[简化 CFS 实现](../code/kern/schedule/default_sched.c)

#### 最终提示词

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

**对照结果。** 等长组第三个孩子在 RR 下要等 100 ms，在简化 CFS 下等了 20 ms。原因是前两个孩子各跑一个 tick 后，第三个孩子的虚拟运行时间就最小了。不过这组任务的平均周转时间仍是 300 ms。从这个例子能看出，首次获得 CPU 的时间和完成整个作业的时间需要分别衡量。[CFS 第一轮](./logs/bench-cfs-1.log) · [CFS 权重实验](./logs/priority-cfs.log)

经典 Linux CFS 用红黑树组织调度实体，运行时间记账和抢占粒度也更精细。这里队列较小，用有序链表实现，入队 O(n)，取首 O(1)。按 10 ms 的 tick 采样时，比一个 tick 更短的运行片段可能漏计。[Linux 内核 CFS 设计文档](https://docs.kernel.org/scheduler/sched-design-CFS.html)

## 五、测试与验证

### 5.1 构建、启动和课程评分

下列命令在 `code/` 下执行，需要 Linux/WSL、RISC-V 交叉工具链、QEMU、GNU Make、Python 3 和 bc。每次 QEMU 出现 `K>` 后，按 Ctrl+A 再按 X 退出，再执行下一条命令。评分时使用独立临时目录。

本节截图来自在 WSL 终端中重新执行命令时的实际画面。终端显示与检查有关的输出行，完整复跑记录见[截图对应日志](./logs/terminal/)。

```sh
make -j6
make qemu
make grade GRADE_TMP="$(mktemp -d /tmp/lab6-grade.XXXXXXXX)"
make grade SCHED=rr GRADE_TMP="$(mktemp -d /tmp/lab6-grade.XXXXXXXX)"
make check-sched
```

默认镜像打印 `sched class: stride_scheduler`，装载 `priority`，五个子进程退出后打印 `init check memory pass.`。最终构建中，课程原有的 `user/testbss.c` 故意访问数组末尾之外，用于检查用户态非法访存，GCC 对该行给出数组越界警告。[构建日志](./logs/build.log) · [默认启动全量输出](./logs/qemu-default.log)

![编译链接、QEMU 默认启动与回收输出](./images/boot.png)

复跑 `make qemu` 时，终端显示活动调度类、各子进程计数和最终回收结果。[截图对应的串口日志](./logs/terminal/terminal-boot-priority.log)

![make qemu 现场终端截图](./images/terminal-boot.png)

默认 Stride 和显式 RR 的两次官方评分均为 **60/60**。课程脚本在每次运行中分别检查两个类的接口，再检查 `priority` 的运行、内存和时钟输出。脚本没有断言五个工作量成比例。[默认评分](./logs/grade.log) · [截图对应的评分日志](./logs/terminal/grade-stride.log) · [RR 评分](./logs/grade-rr.log) · [课程评分脚本](../code/tools/grade.sh)

![默认 Stride 活动策略下，make grade 现场终端显示 60/60](./images/grade.png)

### 5.2 用相同用户程序看 CPU 份额

`priority.c` 启动五个子进程，依次设置权重 1 至 5。各自做同样的忙循环，每 4000 次检查自启动以来的时钟是否越过截止点。表中 `acc` 是完成的循环次数，是 CPU 服务量的近似指标。20 秒版本只覆盖截止时间宏，五个权重、循环、时间片和调度代码均相同。[测试源码](../code/user/priority.c)

| 策略和截止时间 | 权重 1 | 权重 2 | 权重 3 | 权重 4 | 权重 5 | 程序取整比例 |
|---|---:|---:|---:|---:|---:|---|
| RR，2 秒 | 1,388,000 | 1,352,000 | 1,348,000 | 1,360,000 | 1,356,000 | 1∶1∶1∶1∶1 |
| Stride，2 秒 | 676,000 | 1,016,000 | 1,356,000 | 1,712,000 | 2,080,000 | 1∶2∶2∶3∶3 |
| Stride，20 秒 | 4,764,000 | 9,188,000 | 13,532,000 | 18,032,000 | 22,548,000 | 1∶2∶3∶4∶5 |
| 简化 CFS，2 秒 | 476,000 | 936,000 | 1,376,000 | 1,824,000 | 2,300,000 | 1∶2∶3∶4∶5 |

**先看取整造成的差异。** 第二个进程的工作量除以第一个，两秒对照中为 1,016,000 / 676,000 ≈ 1.503，取整为 2。另一次默认启动中为 1,024,000 / 684,000 ≈ 1.497，取整就变成了 1。两次实际比值只差约 0.006，程序的最后一行却相差一个整数。[两秒输出](./logs/priority-stride.log) · [默认启动](./logs/qemu-default.log)

**再看连续的工作量份额。** 为了减少第一个进程计数波动的影响，改用每个进程的 `acc / sum(acc)`，目标份额为 `weight / 15`。下表保留两位小数，最大偏差按未取整的数据计算。

| 观测条件 | 权重 1 | 权重 2 | 权重 3 | 权重 4 | 权重 5 | 与目标相差最多 |
|---|---:|---:|---:|---:|---:|---:|
| 理论份额 | 6.67% | 13.33% | 20.00% | 26.67% | 33.33% | — |
| Stride，2 秒 | 9.88% | 14.85% | 19.82% | 25.03% | 30.41% | 3.22 个百分点 |
| Stride，20 秒 | 7.00% | 13.50% | 19.88% | 26.49% | 33.13% | 0.33 个百分点 |

延长到 20 秒，五个计数除以第一个计数得到 **1.00∶1.93∶2.84∶3.79∶4.73**。整数输出已经是 1∶2∶3∶4∶5，保留小数后仍能看出误差。[RR](./logs/priority-rr.log) · [Stride 二十秒记录](./logs/priority-long.log) · [简化 CFS](./logs/priority-cfs.log)

复跑时，同一策略下的 `acc` 会随 QEMU 运行情况波动。上表用的是原实验数据，下面截图保留本次复跑的实际计数。[RR 复跑](./logs/terminal/weights-rr.log) · [Stride 两秒复跑](./logs/terminal/weights-stride.log) · [Stride 二十秒复跑](./logs/terminal/weights-long.log) · [CFS 复跑](./logs/terminal/weights-cfs.log)

![四组优先级试验的终端复跑输出](./images/weights.png)

```sh
make SCHED=rr build-priority && make SCHED=rr qemu
make SCHED=stride build-priority && make SCHED=stride qemu
make SCHED=cfs build-priority && make SCHED=cfs qemu
# 修改用户编译参数时先清理，以便 priority.c 重新编译。
make clean && make -j6 SCHED=stride DEFS=-DMAX_TIME=20000
make SCHED=stride qemu
make clean
```

### 5.3 补测　固定轮数后，调度器究竟选了谁？

两秒约能跑 40 个完整时间片，二十秒约能跑 400 个。QEMU 的 `acc` 会受循环速度、计时和退出时机影响。为单独检查选人逻辑，12 月 14 日在 `make check-sched` 里补了一项测试，直接调用同一份 `stride_sched_class`。[测试源码](../code/tools/check_sched.c) · [运行记录](./logs/stride-shares.log)

五个 PCB 同时就绪，初始权重都为 1。每次先选中、出队，随后按 PID 赋予 1 到 5 的目标权重，模拟孩子第一次运行时才设置优先级。每片完整调用 5 次 `proc_tick`，确认时间片归零、调度标志置位，再把当前进程放回堆中。测试期间五个进程始终就绪，排除了父进程参与、阻塞和提前退出的影响。

| 统计时点 | PID 3 | PID 4 | PID 5 | PID 6 | PID 7 |
|---|---:|---:|---:|---:|---:|
| 第 40 片结束 | 4 | 6 | 8 | 10 | 12 |
| 第 400 片结束 | 28 | 54 | 80 | 106 | 132 |

权重 1 的进程在前 40 片里拿到 4 片，占 10%，接近 QEMU 两秒测到的 9.88%。累计到 400 片时，它拿到 28 片，占 7%，与二十秒的 7.00% 一致。即使去掉忙循环和退出时机的影响，短时间内依然会偏离理论值。第一次按相同权重计费，以及只能按整片分配，都能解释这种现象。这个测试没有分别测出两种因素各占多少。

![直接调用 Stride 调度类所得的时间片计数](./images/stride-shares.png)

### 5.4 两组负载、边界与进程回归

下面以 SJF 为例。将 `policy` 依次设为 `rr`、`stride`、`fifo`、`sjf`、`cfs`，每种策略运行三轮。原始三轮输出保存在 `logs/bench-策略-轮次.log`。两张终端对照图来自各策略的复跑，截取了混合负载和等长负载各自的响应、周转与回收结果。

```sh
policy=sjf
make SCHED="$policy" build-schedbench
make SCHED="$policy" qemu
```

![混合长度负载的五种策略输出](./images/mixed.png)

![等长负载的五种策略输出](./images/equal.png)

`make check-sched` 在 64 位主机上直接编译两个策略的 C 文件，用构造的 PCB 测队列状态和整数边界，QEMU 则验证它们接入真实内核后的行为。`waitkill` 在 RR 下验证等待中的父进程可被终止、忙循环子进程也能被抢占，`forktree` 在 Stride 下输出深度 0 至 4 共 31 个进程，最后通过回收检查。[边界测试源码](../code/tools/check_sched.c) · [边界日志](./logs/boundary.log) · [waitkill](./logs/waitkill.log) · [forktree](./logs/forktree.log)

```sh
make SCHED=rr build-waitkill && make SCHED=rr qemu
make SCHED=stride build-forktree && make SCHED=stride qemu
```

![边界检查与两项进程回归输出摘录](./images/boundary.png)

## 六、实验总结与收获

### 6.1 对操作系统原理的理解

这次最容易混淆的是三个时刻。孩子被唤醒时已经可以运行，被调度器选中后才开始占用 CPU，运行结束还要看它什么时候有机会执行退出代码。它们在代码里各有对应的位置。

| 原理课里的概念 | 这次实验里的对应位置 | 从实验里看到的区别 |
|---|---|---|
| 就绪与运行 | `PROC_RUNNABLE`、`current`、`rq` | 正在运行和排队等待的进程都可能是 RUNNABLE，仅看状态值分不开。 |
| 时钟抢占 | `proc_tick`、`need_resched`、`trap` | 时间片用完先记下调度请求，真正切换还要等合适的返回路径。 |
| 比例份额 | Stride 的步长和 CFS 的虚拟运行时间 | 前者按获选次数推进，后者按已用 tick 推进。主动让出时两种记法会有差别。 |
| 响应时间与周转时间 | `schedbench` 的两次用户态读数 | 第三个等长作业在简化 CFS 下比 RR 早响应 80 ms，记录的周转时间却相同。 |

### 6.2 本实验没有涉及的内容

单核关中断能保护本机队列，多核还要解决跨核唤醒、迁移和缓存亲和性。SJF 的作业长度由测试程序提前给出，实际系统还得根据过去的 CPU 使用情况做预测。对于有截止期的任务，平均周转时间也回答不了是否每次都能按时完成，这需要另外做实时调度分析。

### 6.3 和 AI 一起调试时，什么问题最有用？

编译没过时，单看第一条报错容易把注意力都放在 `current` 上。把同一文件里的 `PF_EXITING` 和 `do_exit` 一起列出来，再对照两版头文件，问题就缩小到一个缺失的依赖。

Stride 的情况刚好相反，评分已经通过，仍然有个数字解释不通。把问题从“比例对不对”细化到“第一次加步长时权重是多少”“程序最后一行怎么取整”“如果直接数 40 片会怎样”，每一步都能找到一段代码或一组数字来核对。最后能解释两秒和二十秒为什么不同，也知道了哪些误差来自测量方式。

