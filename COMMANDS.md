# 泰山派交叉编译命令速查

## 环境

| 项目 | 值 |
|------|-----|
| PC IP | 192.168.1.196 |
| 板卡 IP | 192.168.1.207 |
| 板卡密码 | rockchip |
| 架构 | aarch64 (ARM64) |
| 交叉编译器 | Linaro GCC 6.3.1 |

## 串口连接板卡

```bash
# 查看串口设备
ls /dev/ttyUSB* /dev/ttyACM*

# 连接 (泰山派 fiq-debugger 波特率 1500000)
picocom -b 1500000 /dev/ttyUSB0

# 如果没装 picocom
sudo apt install picocom
```

| 按键 | 作用 |
|------|------|
| `Ctrl+A` `Ctrl+X` | 退出 picocom |
| `Ctrl+A` `Ctrl+H` | 帮助 |

> **注意**: 泰山派调试串口波特率是 **1.5M** (1500000)，不是常见的 115200。

## 编译

```bash
make                    # 编译所有
make hello              # 只编译 hello
make ws2812             # 只编译 ws2812
make clean              # 清理
file hello              # 查看产物架构 (应为 ARM aarch64)
```

## 部署

```bash
make deploy             # 编译 + 杀旧进程 + 传文件 (免密)
make run                # 编译 + 部署 + 启动 server (8888端口)
make kill               # 停掉板卡 server
```

## scp 传文件

```bash
# 基本格式
scp 本地文件 用户名@IP:远程路径

# 常用
scp ws2812 root@192.168.1.207:/tmp/
scp -r dir/ root@192.168.1.207:/tmp/                    # 传目录
scp root@192.168.1.207:/tmp/log.txt ./                  # 拉文件
scp -v file.txt root@192.168.1.207:/tmp/                # 调试模式
```

## ssh 远程执行

```bash
ssh root@192.168.1.207 "命令"

ssh root@192.168.1.207 "ls /tmp/"
ssh root@192.168.1.207 "killall ws2812"
ssh root@192.168.1.207 "ps | grep ws2812"
ssh root@192.168.1.207 "/tmp/hello"                     # 运行程序
ssh -t root@192.168.1.207 "/tmp/ws2812 -n 18 -e chase"  # Ctrl+C 可停
```

## scp 传不进去的坑

旧进程占着同名文件，scp 报成功但实际没写进去。解决：

```bash
# 三步: 杀进程 → 传 tmp → 原子替换
ssh root@192.168.1.207 "killall ws2812 2>/dev/null; rm -f /tmp/ws2812"
scp ws2812 root@192.168.1.207:/tmp/ws2812_tmp
ssh root@192.168.1.207 "mv /tmp/ws2812_tmp /tmp/ws2812 && chmod +x /tmp/ws2812"
```

## sshpass 免密

```bash
sudo apt install sshpass

# 基本用法
sshpass -p rockchip scp -o StrictHostKeyChecking=no ws2812 root@192.168.1.207:/tmp/
sshpass -p rockchip ssh -o StrictHostKeyChecking=no root@192.168.1.207 "ls /tmp/"

# 环境变量方式 (密码不出现在命令历史)
export SSHPASS=rockchip
sshpass -e scp ws2812 root@192.168.1.207:/tmp/
```

## 板卡端常用命令

```bash
# 网络
ifconfig              # 查看 IP
udhcpc                # DHCP 获取 IP
ping 192.168.1.196    # ping PC

# 进程
ps                    # 查看进程
killall ws2812        # 杀掉 ws2812

# SPI
ls /dev/spidev*       # 看 SPI 设备
dmesg | grep spi      # 内核 SPI 日志

# 绑定 spidev (如果 /dev/spidev3.0 不存在)
echo spidev > /sys/bus/spi/devices/spi3.0/driver_override
echo spi3.0 > /sys/bus/spi/drivers/spidev/bind
```

## PC 端网络排查

```bash
ping 192.168.1.207           # 测连通
arp -a                       # 看局域网设备
nmap -sn 192.168.1.0/24      # 扫描网段
hostname -I                  # 查看本机 IP
```

## 上位机 GUI

```bash
python3 ledctl.py             # 启动 GUI (需先装 python3-tk)
```

GUI 连板卡 192.168.1.207:8888，板卡需先启动 server：

```bash
./ws2812 -n 18 -p 8888 -e off -s 20
```

## ws2812 命令行参数

```
-d DEV   SPI 设备路径    默认 /dev/spidev3.0
-n NUM   灯珠数量        默认 8
-b 0-100 亮度%           默认 50
-f FREQ  SPI 频率 Hz     默认 3200000
-e EFF   效果名称        默认 rainbow
-s MS    帧延迟 ms       默认 5
-p PORT  TCP 端口        开启网络控制
-1       单次发送后退出
-h       帮助
```

效果: `red green blue white off chase rainbow wave morph comet breathe`
