#!/usr/bin/env python3
"""
ledctl.py — WS2812 灯带网络控制上位机 (GUI)
连接板卡 TCP 端口, 可视化控制灯光效果
"""

import socket
import tkinter as tk
from tkinter import ttk
import threading

HOST = "192.168.1.207"
PORT = 8888

# ========== 网络通信 ==========

def send(msg):
    """发送命令, 返回响应"""
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        s.settimeout(2)
        s.connect((HOST, PORT))
        s.send((msg + "\n").encode())
        resp = s.recv(128).decode().strip()
        s.close()
        return resp
    except ConnectionRefusedError:
        return "ERR: 板卡未运行 server 模式"
    except socket.timeout:
        return "ERR: 超时"
    except Exception as e:
        return f"ERR: {e}"

# ========== GUI ==========

class LedGUI:
    def __init__(self):
        self.root = tk.Tk()
        self.root.title("泰山派 WS2812 灯带控制")
        self.root.geometry("520x460")
        self.root.minsize(400, 380)
        self._last_bright = None   # 上次已发的亮度值
        self._last_speed  = None   # 上次已发的速度值

        # === 连接设置 ===
        frame_conn = ttk.LabelFrame(self.root, text="连接", padding=5)
        frame_conn.pack(fill="x", padx=10, pady=5)

        ttk.Label(frame_conn, text="地址:").pack(side="left")
        self.entry_host = ttk.Entry(frame_conn, width=14)
        self.entry_host.pack(side="left", padx=2)
        self.entry_host.insert(0, HOST)

        ttk.Label(frame_conn, text="端口:").pack(side="left", padx=(8,2))
        self.entry_port = ttk.Entry(frame_conn, width=6)
        self.entry_port.pack(side="left")
        self.entry_port.insert(0, str(PORT))

        self.lbl_status = ttk.Label(frame_conn, text="● 就绪", foreground="gray")
        self.lbl_status.pack(side="right", padx=5)

        # === 纯色按钮 ===
        frame_color = ttk.LabelFrame(self.root, text="纯色 (可点亮度%)", padding=5)
        frame_color.pack(fill="x", padx=10, pady=5)

        colors = [
            ("🔴 红", "red", "#ff4444"),
            ("🟢 绿", "green", "#44ff44"),
            ("🔵 蓝", "blue", "#4488ff"),
            ("⚪ 白", "white", "#eeeeee"),
            ("🌑 关", "off", "#555555"),
        ]
        for text, cmd, bg in colors:
            btn = tk.Button(frame_color, text=text, bg=bg,
                            command=lambda c=cmd: self.cmd_effect(c))
            btn.pack(side="left", padx=3, ipadx=6)

        # === 动画效果 ===
        frame_anim = ttk.LabelFrame(self.root, text="动画效果", padding=5)
        frame_anim.pack(fill="x", padx=10, pady=5)

        anims = [
            ("🌈 彩虹", "rainbow"),
            ("🏃 追逐", "chase"),
            ("🌊 波浪", "wave"),
            ("💫 渐变", "morph"),
            ("☄️ 彗星", "comet"),
            ("😮 呼吸", "breathe"),
            ("🎨 渐变呼吸", "breathe_morph"),
        ]
        for text, cmd in anims:
            btn = ttk.Button(frame_anim, text=text,
                             command=lambda c=cmd: self.cmd_effect(c))
            btn.pack(side="left", padx=2)

        # === 亮度滑条 ===
        frame_bri = ttk.LabelFrame(self.root, text="亮度", padding=5)
        frame_bri.pack(fill="x", padx=10, pady=5)

        ttk.Button(frame_bri, text="−", width=2,
                   command=lambda: self.bri_delta(-1)).pack(side="left")
        self.scale_bri = ttk.Scale(frame_bri, from_=1, to=100, value=50,
                                    command=self.on_brightness)
        self.scale_bri.pack(side="left", fill="x", expand=True, padx=3)
        ttk.Button(frame_bri, text="+", width=2,
                   command=lambda: self.bri_delta(+1)).pack(side="left")
        self.lbl_bri = ttk.Label(frame_bri, text="50%", width=4)
        self.lbl_bri.pack(side="right")

        # === 速度滑条 ===
        frame_spd = ttk.LabelFrame(self.root, text="速度", padding=5)
        frame_spd.pack(fill="x", padx=10, pady=5)

        ttk.Label(frame_spd, text="快").pack(side="left")
        ttk.Button(frame_spd, text="−", width=2,
                   command=lambda: self.spd_delta(-1)).pack(side="left")
        self.scale_spd = ttk.Scale(frame_spd, from_=1, to=80, value=20,
                                    command=self.on_speed)
        self.scale_spd.pack(side="left", fill="x", expand=True, padx=3)
        ttk.Button(frame_spd, text="+", width=2,
                   command=lambda: self.spd_delta(+1)).pack(side="left")
        ttk.Label(frame_spd, text="慢").pack(side="right")
        self.lbl_spd = ttk.Label(frame_spd, text="20ms", width=4)
        self.lbl_spd.pack(side="right")

        # === 灯珠数 ===
        frame_leds = ttk.LabelFrame(self.root, text="灯珠数", padding=5)
        frame_leds.pack(fill="x", padx=10, pady=5)

        self.spin_leds = ttk.Spinbox(frame_leds, from_=1, to=512, width=5,
                                      command=self.on_leds)
        self.spin_leds.pack(side="left")
        self.spin_leds.set("18")
        ttk.Button(frame_leds, text="应用", command=self.on_leds).pack(side="left", padx=5)

        # === 快捷 ===
        frame_quick = ttk.Frame(self.root)
        frame_quick.pack(fill="x", padx=10, pady=5)

        ttk.Button(frame_quick, text="全部设为默认",
                   command=self.cmd_defaults).pack(side="left", padx=2)

        # === 状态栏 ===
        self.statusbar = ttk.Label(self.root, text="就绪", relief="sunken", anchor="w")
        self.statusbar.pack(side="bottom", fill="x")

        self.update_id = None

    # ========== 命令 ==========

    def cmd(self, msg):
        self.statusbar.config(text=f"发送: {msg}")
        resp = send(msg)
        self.statusbar.config(text=f"响应: {resp}")
        if "ERR:" in resp:
            self.lbl_status.config(text="● 断连", foreground="red")
        else:
            self.lbl_status.config(text="● 已连", foreground="green")

    def cmd_effect(self, effect):
        bri = int(float(self.scale_bri.get()))
        self.cmd(f"{effect} {bri}")

    def bri_delta(self, d):
        """亮度 ±1, set() 会触发 on_brightness 发送, 不重复发"""
        v = int(float(self.scale_bri.get())) + d
        if 1 <= v <= 100:
            self.scale_bri.set(v)
            self.lbl_bri.config(text=f"{v}%")

    def on_brightness(self, val):
        v = int(float(val))
        self.lbl_bri.config(text=f"{v}%")
        if v != self._last_bright:
            self._last_bright = v
            self.cmd(f"bright {v}")

    def spd_delta(self, d):
        """速度 ±1ms"""
        v = int(float(self.scale_spd.get())) + d
        if 1 <= v <= 80:
            self.scale_spd.set(v)
            self.lbl_spd.config(text=f"{v}ms")
            self._last_speed = v
            self.cmd(f"speed {v}")

    def on_speed(self, event=None):
        v = int(float(self.scale_spd.get()))
        self.lbl_spd.config(text=f"{v}ms")
        if v != self._last_speed:
            self._last_speed = v
            self.cmd(f"speed {v}")

    def on_leds(self):
        v = self.spin_leds.get()
        self.cmd(f"leds {v}")

    def cmd_defaults(self):
        self.scale_bri.set(50)
        self.scale_spd.set(20)
        self.spin_leds.set("18")
        self.cmd("leds 18")
        self.cmd("speed 20")
        self.cmd("off")

    def run(self):
        self.root.mainloop()


if __name__ == "__main__":
    app = LedGUI()
    app.run()
