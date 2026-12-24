<div align="center">
  <h1>⚙️ TermTIX Terminal</h1>
  <p><strong>TermTIX - A very lightweight terminal designed for LungoOS</strong></p>

  <!-- Badges -->
<img src="https://img.shields.io/badge/C-00599C?style=flat-square&logo=c&logoColor=white" alt="C">
<img src="https://img.shields.io/badge/X11-7C7C7C?style=flat-square&logo=xorg&logoColor=white" alt="X11">
<img src="https://img.shields.io/badge/Makefile-427819?style=flat-square&logo=gnu&logoColor=white" alt="Makefile">
<img src="https://img.shields.io/badge/License-GPLv3-blue?style=flat-square" alt="GPL License">
<img src="https://img.shields.io/badge/version-1.2-blue?style=flat-square" alt="Version 1.2">
</div>

## 📖 About the Project

**TermTIX** is a lightweight terminal designed to reduce RAM consumption in Linux systems. Built for LungoOS, it uses X11, XRender and libvterm. A single idle tab used about 4.5 MiB of RAM in testing.

## ✨ Features

| Advantage | Description |
| :--- | :--- |
| 🪶 **Lightweight** | The default x86-64 build is about **278 KiB**, including the Adwaita Mono glyphs. |
| 🧠 **RAM Efficiency** | Measured **4.5 MiB RSS** with one idle tab at 836×606 on Arch Linux under WSLg, excluding the shell and display server. |
| ⚙️ **Simple Setup** | Run `make` for Adwaita Mono or `make -B FONT=/path/to/mono.ttf` to choose another monospace font at build time. |
| 🚀 **High Performance** | FreeType renders glyphs at build time. XRender caches them for reuse. |
| 🎯 **Built for LungoOS** | Specially optimized for the lightweight LungoOS operating system. |
| 📦 **Arch-Optimized** | Build dependencies are available through Pacman on Arch Linux. |
| 🔒 **Stability** | Reliable performance with no unnecessary dependencies or heavy libraries. |
| 💡 **Intuitive** | Up to **16 tabs** with **128 lines** of scrollback per tab and a blinking cursor. |

---

### 🔧 Installation

**Requirements:**

Use X11, XWayland or WSLg. To build from source on Arch Linux, install the following packages.

```bash
sudo pacman -S --needed git base-devel pkgconf libx11 libxrender libxext libvterm freetype2 adwaita-fonts
```

**LungoOS (XungoOS):**

```bash
nova -S termtix
```

**Arch Linux:**
Before downloading, you need to add the LungoOS repositories to pacman (a guide for this is available in the lungo-repo repository).
```bash
sudo pacman -S termtix
```

**Arch Linux AUR:**
COMING SOON

**GIT:**
```bash
git clone https://github.com/lungoOS/TermTIX.git && cd TermTIX && make
./termtix
```
---

<div align="center">

### 🌟 Support the Project

If **TermTIX** helped you optimize your system, leave a star on GitHub! It is the best way to support the project❤️.

[![GitHub Group](https://shields.io)](https://github.com/lungoOS)
</div>
