/*
 * ws2812.c — 用 SPI 驱动 WS2812/WS2812B 灯带 (泰山派 / Rockchip RK3566)
 *
 * 硬件连接:
 *   GPIO4_C3 (AP12) = SPI3_MOSI  →  灯带 DATA IN
 *   VCC               = 5V       →  灯带 VCC
 *   GND               = GND      →  灯带 GND
 *
 * 原理 (3.2MHz 方案):
 *   SPI 时钟 3.2MHz = 312.5ns/bit
 *   每 4 个 SPI 位 = 1.25µs = 1 个 WS2812 位
 *     WS2812 "0": 0b1000 → 312ns高, 937ns低 (规范 350±150, 850±150) ✓
 *     WS2812 "1": 0b1110 → 937ns高, 312ns低 (规范 800±150, 450±150) ✓
 *   每字节 (8 SPI位) 编码 2 个 WS2812 位
 *
 * 编译: make ws2812
 * 用法:
 *   ./ws2812                       # 默认 8 灯 50% 彩虹动画
 *   ./ws2812 -n 18 -b 100 -e red   # 18 灯全红, 满亮度
 *   ./ws2812 -n 18 -e red -1       # 单次发送后退出
 *   ./ws2812 -n 18 -f 3200000      # 指定 SPI 频率
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <math.h>
#include <time.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/ioctl.h>
#include <linux/spi/spidev.h>

#define DEFAULT_SPI_DEV  "/dev/spidev3.0"
#define DEFAULT_SPEED    3200000    /* 3.2 MHz */
#define DEFAULT_LEDS     18
#define DEFAULT_BRIGHT   50
#define DEFAULT_EFFECT   "off"
#define DEFAULT_PORT     8888
#define DEFAULT_SLEEP    20

#define SPI_BITS         8
#define SPI_MODE         SPI_MODE_0

/*
 * WS2812 位编码查找表 (3.2MHz 方案)
 * 每字节编码 2 个 WS2812 位 (高4位=第1位, 低4位=第2位)
 *   WS2812 0 → SPI nibble 0b1000 = 0x8
 *   WS2812 1 → SPI nibble 0b1110 = 0xE
 */
/* 2 位 → 1 字节编码表 [bit1][bit0] */
static const uint8_t ws2812_byte[2][2] = {
    { 0x88, 0x8E },   /* 00, 01 */
    { 0xE8, 0xEE },   /* 10, 11 */
};

/* 每颗灯珠 = 3色 × 8位 × 0.5字节 = 12 字节 SPI 数据 */
#define BYTES_PER_LED  12

/* Reset: >50µs 低电平. 3.2MHz 下每字节 2.5µs. 24字节=60µs > 50µs 最小 */
#define RESET_BYTES    24

/* 颜色顺序: GRB (WS2812/WS2812B 标准) */
#define IDX_G   0
#define IDX_R   1
#define IDX_B   2

/* ========== 网络控制共享状态 ========== */

static pthread_mutex_t g_mutex = PTHREAD_MUTEX_INITIALIZER;
static char     g_effect[32]   = "rainbow";
static int      g_brightness   = 50;
static int      g_n_leds       = 8;
static int      g_sleep_ms     = 5;
static int      g_running      = 1;
static int      g_request_quit = 0;
static int      g_br_r = 255, g_br_g = 0, g_br_b = 0;  /* 呼吸基色 */

/* ========== TCP 服务线程 ========== */

static void *server_thread(void *arg)
{
    int port = *(int *)arg;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) { perror("socket"); return NULL; }

    int opt = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in addr = {
        .sin_family = AF_INET,
        .sin_port   = htons(port),
        .sin_addr.s_addr = INADDR_ANY,
    };

    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind"); close(fd); return NULL;
    }
    if (listen(fd, 3) < 0) {
        perror("listen"); close(fd); return NULL;
    }

    printf("[server] 监听端口 %d ...\n", port);

    while (g_running) {
        int cli = accept(fd, NULL, NULL);
        if (cli < 0) continue;

        char buf[128];
        int n = recv(cli, buf, sizeof(buf) - 1, 0);
        if (n > 0) {
            buf[n] = '\0';
            /* 去掉换行 */
            char *nl = strchr(buf, '\n');
            if (nl) *nl = '\0';
            nl = strchr(buf, '\r');
            if (nl) *nl = '\0';

            char cmd[32] = {0};
            int  val = -1;
            sscanf(buf, "%31s %d", cmd, &val);

            pthread_mutex_lock(&g_mutex);

            if (strcmp(cmd, "quit") == 0) {
                g_request_quit = 1;
                send(cli, "OK bye\n", 7, 0);
            } else if (strcmp(cmd, "off") == 0) {
                strcpy(g_effect, "off");
                send(cli, "OK off\n", 7, 0);
            } else if (strcmp(cmd, "red") == 0) {
                strcpy(g_effect, "red");
                g_br_r = 255; g_br_g = 0;   g_br_b = 0;
                if (val >= 1 && val <= 100) g_brightness = val;
            } else if (strcmp(cmd, "green") == 0) {
                strcpy(g_effect, "green");
                g_br_r = 0;   g_br_g = 255; g_br_b = 0;
                if (val >= 1 && val <= 100) g_brightness = val;
            } else if (strcmp(cmd, "blue") == 0) {
                strcpy(g_effect, "blue");
                g_br_r = 0;   g_br_g = 0;   g_br_b = 255;
                if (val >= 1 && val <= 100) g_brightness = val;
            } else if (strcmp(cmd, "white") == 0) {
                strcpy(g_effect, "white");
                g_br_r = 255; g_br_g = 255; g_br_b = 255;
                if (val >= 1 && val <= 100) g_brightness = val;
            } else if (strcmp(cmd, "chase") == 0 || strcmp(cmd, "rainbow") == 0 ||
                       strcmp(cmd, "wave") == 0 || strcmp(cmd, "morph") == 0 ||
                       strcmp(cmd, "comet") == 0 || strcmp(cmd, "breathe") == 0 ||
                       strcmp(cmd, "breathe_morph") == 0) {
                strcpy(g_effect, cmd);
                if (val >= 1 && val <= 100) g_brightness = val;
            } else if (strcmp(cmd, "color") == 0) {
                /* color R G B 或 color red/green/blue/white */
                int r2 = -1, g2 = -1, b2 = -1;
                sscanf(buf, "%*s %d %d %d", &r2, &g2, &b2);
                if (r2 >= 0 && g2 >= 0 && b2 >= 0) {
                    g_br_r = r2; g_br_g = g2; g_br_b = b2;
                }
            } else if (strcmp(cmd, "speed") == 0) {
                if (val >= 0 && val <= 1000) g_sleep_ms = val;
            } else if (strcmp(cmd, "leds") == 0) {
                if (val >= 1 && val <= 512) g_n_leds = val;
            } else if (strcmp(cmd, "bright") == 0 || strcmp(cmd, "bri") == 0) {
                if (val >= 0 && val <= 100) g_brightness = val;
            } else {
                send(cli, "ERR unknown\n", 12, 0);
                pthread_mutex_unlock(&g_mutex);
                close(cli);
                continue;
            }

            pthread_mutex_unlock(&g_mutex);
        }
        close(cli);
    }

    close(fd);
    return NULL;
}

/* ========== 编码 ========== */

/*
 * 将 1 字节颜色值编码为 4 字节 SPI 数据
 * 每个 SPI 字节编码 2 个 WS2812 位 (从高位开始)
 */
static void encode_color(uint8_t val, uint8_t out[4])
{
    /* WS2812 MSB 先发: 每对 [高位][低位] */
    out[0] = ws2812_byte[(val >> 7) & 1][(val >> 6) & 1];
    out[1] = ws2812_byte[(val >> 5) & 1][(val >> 4) & 1];
    out[2] = ws2812_byte[(val >> 3) & 1][(val >> 2) & 1];
    out[3] = ws2812_byte[(val >> 1) & 1][(val >> 0) & 1];
}

/*
 * 构建整条灯带的 SPI 数据
 */
static int build_spi(const uint8_t *led_data, int n_leds, uint8_t *buf)
{
    int pos = 0;
    for (int i = 0; i < n_leds; i++) {
        encode_color(led_data[i * 3 + IDX_G], &buf[pos]); pos += 4;
        encode_color(led_data[i * 3 + IDX_R], &buf[pos]); pos += 4;
        encode_color(led_data[i * 3 + IDX_B], &buf[pos]); pos += 4;
    }
    /* Reset 脉冲 */
    memset(&buf[pos], 0, RESET_BYTES);
    pos += RESET_BYTES;
    return pos;
}

/* ========== SPI ========== */

static int spi_fd = -1;
static uint32_t spi_speed;

static int spi_open(const char *dev, uint32_t speed)
{
    int fd = open(dev, O_RDWR);
    if (fd < 0) { perror("open"); return -1; }

    uint8_t mode = SPI_MODE;
    uint8_t bits = SPI_BITS;

    if (ioctl(fd, SPI_IOC_WR_MODE, &mode) < 0) {
        perror("SPI_IOC_WR_MODE"); close(fd); return -1;
    }
    if (ioctl(fd, SPI_IOC_WR_BITS_PER_WORD, &bits) < 0) {
        perror("SPI_IOC_WR_BPW"); close(fd); return -1;
    }
    if (ioctl(fd, SPI_IOC_WR_MAX_SPEED_HZ, &speed) < 0) {
        perror("SPI_IOC_WR_SPEED"); close(fd); return -1;
    }

    /* 读回实际频率 */
    uint32_t actual = 0;
    ioctl(fd, SPI_IOC_RD_MAX_SPEED_HZ, &actual);

    spi_speed = actual ? actual : speed;
    spi_fd = fd;
    return 0;
}

static int spi_xfer(const uint8_t *tx, int len)
{
    struct spi_ioc_transfer t = {
        .tx_buf   = (unsigned long)tx,
        .rx_buf   = 0,
        .len      = len,
        .speed_hz = spi_speed,
        .bits_per_word = SPI_BITS,
    };
    return ioctl(spi_fd, SPI_IOC_MESSAGE(1), &t);
}

/* ========== 颜色工具 ========== */

static void wheel(uint8_t pos, uint8_t *r, uint8_t *g, uint8_t *b)
{
    if (pos < 85) {
        *r = pos * 3; *g = 255 - pos * 3; *b = 0;
    } else if (pos < 170) {
        pos -= 85; *r = 255 - pos * 3; *g = 0; *b = pos * 3;
    } else {
        pos -= 170; *r = 0; *g = pos * 3; *b = 255 - pos * 3;
    }
}

/*
 * 呼吸灯: 12 位精度亮度表(0~4095) + 4 位时分抖动 → 等效 12 位平滑.
 * 8 位 WS2812 低亮度每级跳变太大, 抖动将小数部分分摊到多帧, 人眼平均.
 */
static uint16_t breath_lut[4096];

static void breath_init(void)
{
    for (int i = 0; i < 4096; i++) {
        double t = sin(i * 3.14159265 / 4095.0);  /* 0→π */
        breath_lut[i] = (uint16_t)(t * 4095.0 + 0.5);
    }
}

/* ========== 主程序 ========== */

static void usage(const char *p)
{
    fprintf(stderr,
        "用法: %s [选项]\n"
        "  -d DEV    SPI 设备 (默认 %s)\n"
        "  -n NUM    灯珠数量 (默认 %d)\n"
        "  -b BRI    亮度 %% (默认 %d)\n"
        "  -f FREQ   SPI 频率 Hz (默认 %d)\n"
        "  -e EFF    效果: rainbow|wave|morph|comet|chase|breathe|red|green|blue|white|off (默认 %s)\n"
        "  -s MS     帧延迟 毫秒 (默认 5, 越小越快)\n"
        "  -p PORT   开启 TCP 网络控制端口\n"
        "  -1        单次发送后退出\n"
        "  -h        帮助\n"
        "\n示例:\n"
        "  %s -n 18 -b 100 -e chase -s 20   # 慢速追逐\n"
        "  %s -n 18 -e breathe -s 3         # 快速呼吸\n",
        p, DEFAULT_SPI_DEV, DEFAULT_LEDS, DEFAULT_BRIGHT,
        DEFAULT_SPEED, DEFAULT_EFFECT, p, p);
}

int main(int argc, char *argv[])
{
    const char *device  = DEFAULT_SPI_DEV;
    uint32_t freq       = DEFAULT_SPEED;
    int   once          = 0;
    int   server_port   = DEFAULT_PORT;

    /* 初始化默认值 */
    g_n_leds    = DEFAULT_LEDS;
    g_brightness= DEFAULT_BRIGHT;
    g_sleep_ms  = DEFAULT_SLEEP;
    strcpy(g_effect, DEFAULT_EFFECT);

    /* 参数解析 */
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0) { usage(argv[0]); return 0; }
        else if (strcmp(argv[i], "-d") == 0 && i+1<argc) device = argv[++i];
        else if (strcmp(argv[i], "-n") == 0 && i+1<argc) g_n_leds = atoi(argv[++i]);
        else if (strcmp(argv[i], "-b") == 0 && i+1<argc) g_brightness = atoi(argv[++i]);
        else if (strcmp(argv[i], "-f") == 0 && i+1<argc) freq = atoi(argv[++i]);
        else if (strcmp(argv[i], "-e") == 0 && i+1<argc) strcpy(g_effect, argv[++i]);
        else if (strcmp(argv[i], "-s") == 0 && i+1<argc) g_sleep_ms = atoi(argv[++i]);
        else if (strcmp(argv[i], "-p") == 0 && i+1<argc) server_port = atoi(argv[++i]);
        else if (strcmp(argv[i], "-1") == 0) once = 1;
        else {
            /* 兼容旧位置参数 */
            if (i == 1 && argv[1][0] == '/') device = argv[1];
            else if (i == 2 || (i == 1 && argv[1][0] != '/')) g_n_leds = atoi(argv[i]);
        }
    }

    if (g_n_leds < 1)  g_n_leds = 1;
    if (g_n_leds > 512) g_n_leds = 512;
    if (g_brightness < 0) g_brightness = 0;
    if (g_brightness > 100) g_brightness = 100;
    if (g_sleep_ms < 0) g_sleep_ms = 0;

    printf("=== 泰山派 WS2812 SPI 驱动 ===\n");
    printf("设备:    %s\n", device);
    printf("灯珠数:  %d\n", g_n_leds);
    printf("亮度:    %d%%\n", g_brightness);
    printf("频率:    %.2f MHz\n", freq / 1000000.0);
    printf("效果:    %s\n", g_effect);
    printf("帧延迟:  %d ms\n", g_sleep_ms);
    printf("帧延迟:  %d ms\n", g_sleep_ms);
    printf("模式:    %s\n", once ? "单次发送" : "循环动画");
    if (server_port)
        printf("TCP 端口: %d\n", server_port);

    if (spi_open(device, freq) < 0) {
        fprintf(stderr, "\n排查:\n"
            "  1. ls /dev/spidev*        # 看设备\n"
            "  2. dmesg | tail -20       # 看内核日志\n"
            "  3. 绑定: echo spidev > /sys/bus/spi/devices/spi3.0/driver_override\n"
            "            echo spi3.0 > /sys/bus/spi/drivers/spidev/bind\n");
        return 1;
    }
    printf("SPI 实际: %.2f MHz\n", spi_speed / 1000000.0);

    /* 初始化呼吸灯亮度表 */
    breath_init();

    /* 初始缓冲区分配 */
    int  buf_cap  = g_n_leds;
    int  buf_sz   = g_n_leds * BYTES_PER_LED + RESET_BYTES;
    uint8_t *spi_buf  = malloc(buf_sz);
    uint8_t *led_data = calloc(g_n_leds * 3, 1);

    if (!spi_buf || !led_data) {
        fprintf(stderr, "内存不足\n");
        free(spi_buf); free(led_data); close(spi_fd); return 1;
    }

    /* 启动 TCP 服务线程 */
    pthread_t tid = 0;
    if (server_port > 0)
        pthread_create(&tid, NULL, server_thread, &server_port);

    /* 先发送一帧关闭 */
    build_spi(led_data, buf_cap, spi_buf);
    spi_xfer(spi_buf, buf_cap * BYTES_PER_LED + RESET_BYTES);

    int step = 0;
    int fps_count = 0;
    time_t fps_t0 = time(NULL);

    while (1) {
        /* 读取共享状态 */
        pthread_mutex_lock(&g_mutex);
        int  local_n      = g_n_leds;
        int  local_bri    = g_brightness;
        int  local_sleep  = g_sleep_ms;
        char local_eff[32];
        strcpy(local_eff, g_effect);
        int  do_quit      = g_request_quit;
        int  br_r = g_br_r, br_g = g_br_g, br_b = g_br_b;
        pthread_mutex_unlock(&g_mutex);

        if (do_quit) { printf("\n收到 quit\n"); break; }

        /* 灯数变了就重新分配缓冲区 */
        if (local_n != buf_cap) {
            buf_cap = local_n;
            buf_sz  = local_n * BYTES_PER_LED + RESET_BYTES;
            free(spi_buf);  free(led_data);
            spi_buf  = malloc(buf_sz);
            led_data = calloc(local_n * 3, 1);
            if (!spi_buf || !led_data) break;
        }

        for (int i = 0; i < local_n; i++) {
            uint8_t r = 0, g = 0, b = 0;

            if (strcmp(local_eff, "red") == 0)      { r = 255; }
            else if (strcmp(local_eff, "green") == 0) { g = 255; }
            else if (strcmp(local_eff, "blue") == 0)  { b = 255; }
            else if (strcmp(local_eff, "white") == 0) { r = 255; g = 255; b = 255; }
            else if (strcmp(local_eff, "off") == 0)   { /* all 0 */ }
            else if (strcmp(local_eff, "chase") == 0) {
                int head = (step / 10) % local_n;
                int dist = (head - i + local_n) % local_n;
                if (dist < 10) {
                    uint8_t v = (uint8_t)(255 - dist * 25);
                    r = (uint8_t)((int)v * br_r / 255);
                    g = (uint8_t)((int)v * br_g / 255);
                    b = (uint8_t)((int)v * br_b / 255);
                }
            } else if (strcmp(local_eff, "breathe") == 0) {
                int idx = (step * 5) % 4096;
                uint16_t t12 = breath_lut[idx];
                /* 映射 12bit→8bit: 0..4095 → 2..254, 避免边界时序 */
                uint8_t v = (uint8_t)((t12 * 252 / 4095) + 2);
                r = (uint8_t)((int)v * br_r / 254);
                g = (uint8_t)((int)v * br_g / 254);
                b = (uint8_t)((int)v * br_b / 254);
            } else if (strcmp(local_eff, "breathe_morph") == 0) {
                /* 渐变呼吸: 每次呼吸到最暗换色 */
                int breath_idx = (step * 5) % 4096;
                uint8_t v = (uint8_t)((breath_lut[breath_idx] * 252 / 4095) + 2);
                int color_seg = ((step * 5) / 4096) % 6;
                uint8_t cr = 0, cg = 0, cb = 0;
                switch (color_seg) {
                case 0: cr=255; cg=0;   cb=0;   break;
                case 1: cr=255; cg=255; cb=0;   break;
                case 2: cr=0;   cg=255; cb=0;   break;
                case 3: cr=0;   cg=255; cb=255; break;
                case 4: cr=0;   cg=0;   cb=255; break;
                case 5: cr=255; cg=0;   cb=255; break;
                }
                r = (uint8_t)((int)v * cr / 255);
                g = (uint8_t)((int)v * cg / 255);
                b = (uint8_t)((int)v * cb / 255);
            } else if (strcmp(local_eff, "morph") == 0) {
                /* 多色渐变: 全灯统一, 每帧只变一级, 亮度恒饱满.
                   红→黄→绿→青→蓝→品→红, 6段×255帧, ~7.6s/圈@5ms */
                int seg = (step / 255) % 6;
                int pos = step % 255;
                switch (seg) {
                case 0: r = 255;       g = pos;        b = 0;   break;
                case 1: r = 255 - pos; g = 255;        b = 0;   break;
                case 2: r = 0;         g = 255;        b = pos;  break;
                case 3: r = 0;         g = 255 - pos;  b = 255;  break;
                case 4: r = pos;       g = 0;          b = 255;  break;
                case 5: r = 255;       g = 0;          b = 255 - pos; break;
                }
            } else if (strcmp(local_eff, "wave") == 0) {
                int hue = (i * 256 / local_n + step) & 0xFF;
                wheel(hue, &r, &g, &b);
                float env = (local_n > 1)
                    ? 0.30f + 0.70f * sinf((float)i / (float)(local_n - 1) * 3.14159f)
                    : 1.0f;
                r = (uint8_t)(r * env);
                g = (uint8_t)(g * env);
                b = (uint8_t)(b * env);
            } else if (strcmp(local_eff, "comet") == 0) {
                int head = step % (local_n + 15);
                int dist = head - i;
                if (dist >= 0 && dist < 15) {
                    uint8_t v = (uint8_t)(255 * (15 - dist) / 15);
                    r = v; g = (uint8_t)(v * (15 - dist) / 30); b = 0;
                }
            } else { /* rainbow */
                int pos = (i * 256 / local_n + step) & 0xFF;
                wheel(pos, &r, &g, &b);
            }

            r = (uint8_t)((int)r * local_bri / 100);
            g = (uint8_t)((int)g * local_bri / 100);
            b = (uint8_t)((int)b * local_bri / 100);

            led_data[i * 3 + IDX_G] = g;
            led_data[i * 3 + IDX_R] = r;
            led_data[i * 3 + IDX_B] = b;
        }

        int len = build_spi(led_data, local_n, spi_buf);
        if (spi_xfer(spi_buf, len) < 0) {
            perror("spi_xfer"); break;
        }

        fps_count++;
        if (once) { printf("完成\n"); break; }

        step++;
        usleep(local_sleep * 1000);

        time_t now = time(NULL);
        if (now != fps_t0) {
            printf("\rFPS: %d [%s] ", fps_count, local_eff);
            fflush(stdout);
            fps_count = 0;
            fps_t0 = now;
        }
    }

    g_running = 0;
    if (server_port > 0) pthread_join(tid, NULL);

    memset(led_data, 0, buf_cap * 3);
    build_spi(led_data, buf_cap, spi_buf);
    spi_xfer(spi_buf, buf_cap * BYTES_PER_LED + RESET_BYTES);
    printf("灯已关闭\n");

    free(spi_buf);
    free(led_data);
    close(spi_fd);
    return 0;
}
