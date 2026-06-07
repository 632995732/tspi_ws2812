# Makefile 逐行解析

## 变量定义 (第 1~22 行)

```makefile
# 交叉编译工具链
CROSS = $(HOME)/tspi/SDK/Release/prebuilts/gcc/linux-x86/aarch64/gcc-linaro-6.3.1-2017.05-x86_64_aarch64-linux-gnu/bin/aarch64-linux-gnu-
```
定义交叉编译器路径前缀。`$(HOME)` 是 Make 内置变量，展开为 `/home/maykyp`。末尾 `-` 是前缀的一部分，拼出来 `aarch64-linux-gnu-gcc`。

```makefile
CC  = $(CROSS)gcc          # → /home/.../aarch64-linux-gnu-gcc
STRIP = $(CROSS)strip      # → /home/.../aarch64-linux-gnu-strip
```
`CC` 交叉编译器，`STRIP` 裁掉调试符号减小二进制体积。

```makefile
TARGET    = hello           # hello 程序名
SRCS      = hello.c         # hello 源码
WS_TARGET = ws2812          # ws2812 程序名
WS_SRCS   = ws2812.c        # ws2812 源码
```
变量名随意，约定大写。`WS_` 前缀自己加的，区分两个目标。

```makefile
CFLAGS   = -Wall -O2        # -Wall=所有警告  -O2=二级优化
LDFLAGS  =                  # 链接选项，默认空
```

```makefile
BOARD_IP   = 192.168.1.207   # 板卡 IP
BOARD_PASS = rockchip        # 板卡 root 密码
BOARD_DIR  = /tmp/           # 板卡上存放目录
```

```makefile
SSHPASS = sshpass -p $(BOARD_PASS)                          # sshpass 前缀
SCP     = $(SSHPASS) scp -o StrictHostKeyChecking=no         # 免密免确认 scp
SSH     = $(SSHPASS) ssh -o StrictHostKeyChecking=no         # 免密免确认 ssh
```
`-o StrictHostKeyChecking=no` 跳过首次连接时的 `(yes/no)` 确认。

---

## 默认目标 (第 24 行)

```makefile
all: $(TARGET) $(WS_TARGET)
```
`make` 不带参数等于 `make all`，依赖 hello 和 ws2812，触发两者编译。

---

## 编译 hello (第 26~30 行)

```makefile
$(TARGET): $(SRCS)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)
	$(STRIP) $@
	@echo "=== Build done: $(TARGET) ==="
	@file $(TARGET)
```

| 符号 | 含义 | 实际值 |
|------|------|--------|
| `$@` | 目标名 | `hello` |
| `$^` | 所有依赖 | `hello.c` |
| `@` | 行首加 @ 只输出结果，不输出命令本身 | — |

展开后实际执行：
```bash
aarch64-linux-gnu-gcc -Wall -O2 -o hello hello.c
aarch64-linux-gnu-strip hello
echo "=== Build done: hello ==="
file hello
```
`file` 输出产物架构，确认 `ARM aarch64`。

---

## 编译 ws2812 (第 32~36 行)

```makefile
$(WS_TARGET): $(WS_SRCS)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS) -lm -lpthread
	$(STRIP) $@
	@echo "=== Build done: $(WS_TARGET) ==="
	@file $(WS_TARGET)
```
较 hello 多两个链接库：
- `-lm` 数学库 (sin, pow 等)
- `-lpthread` 线程库 (TCP 监听线程)

---

## 清理 (第 38~39 行)

```makefile
clean:
	rm -f $(TARGET) $(WS_TARGET)
```
`rm -f`: 文件不存在也不报错（force）。

---

## 部署 (第 41~44 行)

```makefile
deploy: all
	$(SSH) root@$(BOARD_IP) "killall ws2812 2>/dev/null; rm -f $(BOARD_DIR)ws2812"
	$(SCP) $(WS_TARGET) root@$(BOARD_IP):$(BOARD_DIR)ws2812_tmp
	$(SSH) root@$(BOARD_IP) "mv $(BOARD_DIR)ws2812_tmp $(BOARD_DIR)ws2812 && chmod +x $(BOARD_DIR)ws2812 && echo '=== Deploy OK ==='"
```

三步走：

| 步骤 | 命令 | 作用 |
|------|------|------|
| ① | `ssh ... killall ws2812` | 杀旧进程 |
| ② | `scp ... ws2812_tmp` | 传到临时文件名 |
| ③ | `ssh ... mv ws2812_tmp ws2812` | 原子替换 |

`2>/dev/null` 把 stderr 丢弃——旧进程不存在时 `killall` 会报错，但无所谓。

为什么传 tmp 文件再 rename？直接 scp 覆盖同名文件时，如果旧进程还占着文件句柄，scp 会假成功（显示 100% 但文件没变）。用新文件名 + mv 原子替换避开这个问题。

---

## 运行 (第 46~48 行)

```makefile
run: deploy
	$(SSH) root@$(BOARD_IP) "nohup $(BOARD_DIR)ws2812 > /dev/null 2>&1 &"
	@echo "=== Server started on $(BOARD_IP):8888, open GUI ==="
```
`deploy` 依赖 → 先编译部署、再启动。

| 部分 | 含义 |
|------|------|
| `nohup` | SSH 断开后进程不退出 (no hangup) |
| `> /dev/null 2>&1` | 丢弃所有标准输出和标准错误 |
| `&` | 后台运行，SSH 立即返回不阻塞 |

---

## 杀进程 (第 50~51 行)

```makefile
kill:
	$(SSH) root@$(BOARD_IP) "killall ws2812 2>/dev/null; echo '=== Server killed ==='"
```

---

## 伪目标声明 (第 53 行)

```makefile
.PHONY: all clean deploy run kill
```
告诉 Make："这些不是真实文件，是逻辑目标"。

为什么需要？假设目录下刚好有个叫 `clean` 的文件，不加 `.PHONY` 的话 `make clean` 会因为"clean 文件已存在且无依赖更新"而跳过执行。加了 `.PHONY` 后任何时候都强制执行。

---

## 常用命令速查

```bash
make              # 编译所有
make hello        # 只编译 hello
make ws2812       # 只编译 ws2812
make clean        # 清理产物
make deploy       # 编译 + 部署到板卡
make run          # 编译 + 部署 + 启动 server
make kill         # 停板卡 server
```
