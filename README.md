# TermTIX

TermTIX is a lightweight terminal for LungoOS and other Linux distributions.
It uses X11, XRender and libvterm. Each tab runs your login shell in a
separate pseudo-terminal.

## Build and run

On Arch Linux, run these commands in an X11, XWayland or WSLg session.

```bash
sudo pacman -S --needed git base-devel pkgconf libx11 libxrender libxext libvterm freetype2 adwaita-fonts
git clone https://github.com/lungoOS/TermTIX.git
cd TermTIX
make
./termtix
```

## Font and controls

TermTIX uses antialiased Adwaita Mono at 16 px. The build generates the glyphs
with FreeType and the terminal draws them using XRender. Include
`LICENSE-Adwaita` with distributions of the default binary. To try another
monospace font with the same cell dimensions, run
`make -B FONT=/path/to/font.ttf`. TermTIX supports
Cyrillic, ANSI colors, an alternate screen, 128 lines of scrollback per tab
and up to 16 tabs. The toolbar shows the active shell and available grid size.

| Action | Shortcut |
| --- | --- |
| New / close tab | Ctrl+Shift+T / W |
| Previous / next tab | Ctrl+PageUp / PageDown |
| Scroll history | Wheel or Shift+PageUp / PageDown |
| Select and copy | Drag with the left button, then Ctrl+Shift+C |
| Paste UTF-8 text under 32 KiB | Ctrl+Shift+V |

Click a tab to switch, use + to open a tab or × to close it. Scroll over the
toolbar to cycle through tabs. Unsupported glyphs appear as question marks.
Font settings are fixed at build time.

## Memory

A single idle tab at 836×606 pixels used about 4.4 MiB RSS on Arch Linux
under WSLg. RSS includes resident shared libraries and excludes the shell
and display server. Larger windows and additional tabs can increase memory use.

To repeat the measurement, launch the program from a shell and read its
process counters while the window is open.

```bash
./termtix &
pid=$!
sleep 2
grep -E '^(Rss|Pss|Pss_Anon):' "/proc/$pid/smaps_rollup"
```

## License

See [LICENSE](LICENSE) for TermTIX and [LICENSE-Adwaita](LICENSE-Adwaita)
for the bundled font glyphs.
