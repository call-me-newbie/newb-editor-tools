<p align="center">
  <img src="ofx_plugin/installers/assets/icon_128.png" width="96" height="96" alt="Simple Deflicker Icon">
</p>

<h1 align="center">Simple Deflicker</h1>
<p align="center"><b>Free OpenFX Plugin for DaVinci Resolve</b></p>

A free, open-source, self-contained **OpenFX 1.4** plugin for **DaVinci Resolve Free** and **DaVinci Resolve Studio** that removes LED, fairy-light, and fluorescent light flicker (such as shooting 30 fps in a 50 Hz country or 25 fps in a 60 Hz country), while keeping your footage sharp and playing back smoothly in real time.

- **Works on all 3 OSes:** macOS (Universal Apple Silicon + Intel, macOS 12.0+), Windows (64-bit), and Linux (64-bit)
- **GPU-accelerated everywhere:** Apple **Metal** on macOS, **OpenCL** on Windows & Linux (NVIDIA, AMD, Intel), plus automatic multi-threaded **CPU fallback**
- **Zero external dependencies:** Self-contained single plugin binary, with no extra DLLs, dylibs, or runtimes to install
- **No watermarks, no accounts, MIT open-source**

---

## Download & Install

Grab the installer for your operating system from the **Releases** page, run it, and **restart DaVinci Resolve**:

| Operating System | Installer | Installs To |
| :--- | :--- | :--- |
| **macOS** *(Apple Silicon & Intel, macOS 12+)* | `SimpleDeflicker-macOS.pkg` *(double-click)* | `/Library/OFX/Plugins/SimpleDeflicker.ofx.bundle` |
| **Windows** *(64-bit)* | `SimpleDeflicker-Windows-Setup.exe` *(double-click)* | `C:\Program Files\Common Files\OFX\Plugins\SimpleDeflicker.ofx.bundle` |
| **Linux** *(64-bit)* | `SimpleDeflicker-Linux.tar.gz` *(extract & run `./install_linux.sh`)* | `/usr/OFX/Plugins/SimpleDeflicker.ofx.bundle` |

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

- **macOS:** Delete `/Library/OFX/Plugins/SimpleDeflicker.ofx.bundle` (or run `ofx_plugin/installers/Uninstall_macOS.command`).
- **Windows:** Uninstall **Simple Deflicker** from *Settings -> Apps -> Installed apps*.
- **Linux:** Run `./uninstall_linux.sh` (or delete `/usr/OFX/Plugins/SimpleDeflicker.ofx.bundle`).

---

## Building from Source

Requires **CMake 3.16+** and a **C++17 compiler** (Xcode CLT on macOS, Visual Studio 2022 on Windows, GCC/Clang on Linux).

### 1. Fetch OpenCV 4.10.0 source (once)
```bash
git clone --depth 1 --branch 4.10.0 https://github.com/opencv/opencv.git ofx_plugin/third_party/opencv
```

### 2. Configure, Build & Test

**macOS / Linux:**
```bash
cmake -S ofx_plugin -B ofx_plugin/build -DCMAKE_BUILD_TYPE=Release
cmake --build ofx_plugin/build --target SimpleDeflicker test_ofx --parallel
./ofx_plugin/build/bin/test_ofx
```

**Windows (PowerShell / x64 Native Tools):**
```powershell
cmake -S ofx_plugin -B ofx_plugin/build -A x64
cmake --build ofx_plugin/build --config Release --target SimpleDeflicker test_ofx --parallel
.\ofx_plugin\build\bin\Release\test_ofx.exe
```

### 3. Automated 3-OS Releases (GitHub Actions)
Pushing to `main` runs [.github/workflows/build-ofx.yml](.github/workflows/build-ofx.yml) on cloud macOS, Windows, and Linux runners to build, test, and update the single GitHub Release with `SimpleDeflicker-macOS.pkg`, `SimpleDeflicker-Windows-Setup.exe`, and `SimpleDeflicker-Linux.tar.gz`.

---

## License

Released under the [MIT License](LICENSE).
