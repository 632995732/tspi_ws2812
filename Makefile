# 交叉编译工具链
CROSS = $(HOME)/tspi/SDK/Release/prebuilts/gcc/linux-x86/aarch64/gcc-linaro-6.3.1-2017.05-x86_64_aarch64-linux-gnu/bin/aarch64-linux-gnu-

CC  = $(CROSS)gcc
STRIP = $(CROSS)strip

TARGET  = hello
SRCS    = hello.c

WS_TARGET = ws2812
WS_SRCS   = ws2812.c

CFLAGS   = -Wall -O2
LDFLAGS  =

BOARD_IP   = 192.168.1.207
BOARD_PASS = rockchip
BOARD_DIR  = /tmp/

SSHPASS = sshpass -p $(BOARD_PASS)
SCP = $(SSHPASS) scp -o StrictHostKeyChecking=no
SSH = $(SSHPASS) ssh -o StrictHostKeyChecking=no

all: $(TARGET) $(WS_TARGET)

$(TARGET): $(SRCS)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)
	$(STRIP) $@
	@echo "=== Build done: $(TARGET) ==="
	@file $(TARGET)

$(WS_TARGET): $(WS_SRCS)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS) -lm -lpthread
	$(STRIP) $@
	@echo "=== Build done: $(WS_TARGET) ==="
	@file $(WS_TARGET)

clean:
	rm -f $(TARGET) $(WS_TARGET)

deploy: all
	$(SSH) root@$(BOARD_IP) "killall ws2812 2>/dev/null; rm -f $(BOARD_DIR)ws2812"
	$(SCP) $(WS_TARGET) root@$(BOARD_IP):$(BOARD_DIR)ws2812_tmp
	$(SSH) root@$(BOARD_IP) "mv $(BOARD_DIR)ws2812_tmp $(BOARD_DIR)ws2812 && chmod +x $(BOARD_DIR)ws2812 && echo '=== Deploy OK ==='"

run: deploy
	$(SSH) root@$(BOARD_IP) "nohup $(BOARD_DIR)ws2812 > /dev/null 2>&1 &"
	@echo "=== Server started on $(BOARD_IP):8888, open GUI ==="

kill:
	$(SSH) root@$(BOARD_IP) "killall ws2812 2>/dev/null; echo '=== Server killed ==='"

.PHONY: all clean deploy run kill