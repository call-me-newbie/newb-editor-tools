<p align="center">
  <img src="ofx_plugin/installers/assets/icon_128.png" width="96" height="96" alt="Simple Deflicker Icon">
</p>

<h1 align="center">Simple Deflicker</h1>
<p align="center"><b>Free OpenFX Plugin for DaVinci Resolve</b></p>

A free, open-source **OpenFX 1.4** plugin for **DaVinci Resolve Free** and **DaVinci Resolve Studio** that removes LED, fairy-light, and fluorescent light flicker (such as shooting 30 fps in a 50 Hz country or 25 fps in a 60 Hz country), while keeping your footage sharp and playing back smoothly in real time.

- **Works on all 3 OSes:** macOS (Universal Apple Silicon + Intel, macOS 12.0+), Windows (64-bit), and Linux (64-bit)
- **GPU-accelerated everywhere:** Apple **Metal** on macOS, **OpenCL** on Windows & Linux (NVIDIA, AMD, Intel), plus automatic multi-threaded **CPU fallback**
- **Zero external dependencies:** Self-contained installer with no extra DLLs, dylibs, or runtimes needed
- **No watermarks, no accounts, MIT open-source**

---

## Download & Install

Click the installer for your operating system below (or visit the [Releases page](https://github.com/call-me-newbie/simple-deflicker/releases/latest)), run it, and **restart DaVinci Resolve**:

| Operating System | Direct Download | Installs To |
| :--- | :--- | :--- |
| **macOS** *(Apple Silicon & Intel, macOS 12+)* | [**SimpleDeflicker-macOS.pkg**](https://github.com/call-me-newbie/simple-deflicker/releases/latest/download/SimpleDeflicker-macOS.pkg) *(double-click)* | `/Library/OFX/Plugins/Newb Editor Tools.ofx.bundle` |
| **Windows** *(64-bit)* | [**SimpleDeflicker-Windows-Setup.exe**](https://github.com/call-me-newbie/simple-deflicker/releases/latest/download/SimpleDeflicker-Windows-Setup.exe) *(double-click)* | `C:\Program Files\Common Files\OFX\Plugins\Newb Editor Tools.ofx.bundle` |
| **Linux** *(64-bit)* | [**SimpleDeflicker-Linux.tar.gz**](https://github.com/call-me-newbie/simple-deflicker/releases/latest/download/SimpleDeflicker-Linux.tar.gz) *(extract & run `./install_linux.sh`)* | `/usr/OFX/Plugins/Newb Editor Tools.ofx.bundle` |

> **First-run security note (unsigned free plugin):**
> - **macOS:** If macOS says the developer cannot be verified, right-click `SimpleDeflicker-macOS.pkg` -> **Open** -> **Open** (or allow it in *System Settings -> Privacy & Security*).
> - **Windows:** If Windows SmartScreen appears, click **More info** -> **Run anyway**.

---

## How to Use in DaVinci Resolve

1. Open **Effects -> Open FX -> Newb Editor Tools -> Simple Deflicker** (works on the **Edit**, **Color**, and **Fusion** pages).
2. Drag **Simple Deflicker** onto your flickering clip. It works out of the box with no tweaking required.
3. Optional controls in the Inspector:
   - **`Flicker Mode`:** **`Normal (Most Lights)`** *(default)* handles most LED and fairy-light flicker while staying sharpest. Switch to **`Heavy (Stubborn Flicker)`** if flicker is still visible.
   - **`Deflicker Strength`** (`0.00` to `1.00`, default `1.00`): how strongly to remove flicker.
   - **`Keep Sharpness`** (`0.00` to `1.00`, default `1.00`): preserves original detail on faces, hair, clothes, and text. Leave at `1.0` for maximum sharpness, or lower slightly if tiny bright lights still shimmer.

> **Best suited for:** Mains-powered LED, fairy-light, and fluorescent flicker (including handheld pans and moving subjects). Not designed for slow multi-second timelapse exposure drift.

---

## Performance (Apple Silicon, Metal GPU)

| Mode | 1080p | Full-4K Open-Gate (`3840x2880`) |
| :--- | :--- | :--- |
| **`Normal (Most Lights)`** | **90 to 101 fps** | **31 to 55 fps** |
| **`Heavy (Stubborn Flicker)`** | **59 to 62 fps** | **37 to 38 fps** |

---

## Uninstalling

- **macOS:** Delete `/Library/OFX/Plugins/Newb Editor Tools.ofx.bundle`.
- **Windows:** Uninstall **Simple Deflicker** from *Settings -> Apps -> Installed apps*.
- **Linux:** Run `./uninstall_linux.sh` (or delete `/usr/OFX/Plugins/Newb Editor Tools.ofx.bundle`).

---

## License

Released under the [MIT License](LICENSE).
