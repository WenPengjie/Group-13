# Lab5 用户程序

使用 Linux 或 WSL、`riscv64-unknown-elf-` 工具链（含 GCC、Binutils 和 GDB）、QEMU、GNU Make、Python 3 和 `bc`。在本目录运行以下命令。

```sh
make -j4
make qemu
```

默认运行 `user/exit.c`。看到 `exit pass.` 和 `init check memory pass.` 后，在交互终端按 Ctrl+A 再按 X 退出 QEMU。

```sh
make grade GRADE_TMP="$(mktemp -d /tmp/lab5-grade.XXXXXXXX)"
```

默认 `COW=0`，普通 `fork` 逐页复制。切换编译模式前执行 `make clean`。

```sh
make clean
make -j4 build-cowcheck COW=1
make qemu COW=1
# 退出 QEMU 后执行
make grade COW=1 GRADE_TMP="$(mktemp -d /tmp/lab5-grade.XXXXXXXX)"
```

用户态 `exec` 回归用例验证畸形 ELF、非法指针和成功替换映像。

```sh
make clean
make -j4 build-exec_check
make qemu
```

实现、测试截图和双重 GDB 观察记录见 [实验报告](../report/report.md)。评分及调试若使用同一 GDB 端口，应先关闭上一轮 QEMU。
