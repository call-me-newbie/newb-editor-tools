<p align="center">
  <img src="ofx_plugin/installers/assets/icon_suite_128.png" width="96" height="96" alt="Newb Editor Tools Icon">
</p>

<h1 align="center">Newb Editor Tools</h1>
<p align="center"><b>Free OpenFX Plugins for DaVinci Resolve</b></p>

A free, open-source **OpenFX 1.4** plugin pack for **DaVinci Resolve Free** and **DaVinci Resolve Studio**. One lightweight install puts all tools cleanly inside a single **Newb Editor Tools** folder in DaVinci Resolve's Effects panel.

- **Works on all 3 OSes:** macOS (Universal Apple Silicon + Intel, macOS 12.0+), Windows (64-bit), and Linux (64-bit)
- **GPU-accelerated everywhere:** Apple **Metal** on macOS, **OpenCL** on Windows & Linux (NVIDIA, AMD, Intel), plus automatic multi-threaded **CPU fallback**
- **Zero external dependencies:** Self-contained installer with no extra DLLs, dylibs, or runtimes needed
- **No watermarks, no accounts, MIT open-source**

---

## Included Plugins

### 1. Simple Deflicker
<img src="ofx_plugin/installers/assets/icon_128.png" width="44" height="44" align="left" alt="Simple Deflicker Icon">

Removes LED, fairy-light, and fluorescent light flicker (such as shooting 30 fps in a 50 Hz country or 25 fps in a 60 Hz country) while keeping faces, hair, text, and moving subjects sharp in real time.

<br clear="left"/>

### 2. Simple Outline & Fill
<img src="ofx_plugin/installers/assets/icon_outline_128.png" width="44" height="44" align="left" alt="Simple Outline & Fill Icon">

Animates any **Text+**, transparent **PNG** logo, line drawing, or solid-background **JPG** logo by smoothly tracing its outlines first and then filling it with color (Manim style), completely automatically with zero keyframes and built-in automatic background removal.

<br clear="left"/>

---

## Download & Install

Click the installer for your operating system below (or visit the [Releases page](https://github.com/call-me-newbie/newb-editor-tools/releases/latest)), run it, and **restart DaVinci Resolve**:

| Operating System | Direct Download | Installs To |
| :--- | :--- | :--- |
| **macOS** *(Apple Silicon & Intel, macOS 12+)* | [**NewbEditorTools-macOS.pkg**](https://github.com/call-me-newbie/newb-editor-tools/releases/latest/download/NewbEditorTools-macOS.pkg) *(double-click)* | `/Library/OFX/Plugins/Newb Editor Tools.ofx.bundle` |
| **Windows** *(64-bit)* | [**NewbEditorTools-Windows.exe**](https://github.com/call-me-newbie/newb-editor-tools/releases/latest/download/NewbEditorTools-Windows.exe) *(double-click)* | `C:\Program Files\Common Files\OFX\Plugins\Newb Editor Tools.ofx.bundle` |
| **Linux** *(64-bit)* | [**NewbEditorTools-Linux.tar.gz**](https://github.com/call-me-newbie/newb-editor-tools/releases/latest/download/NewbEditorTools-Linux.tar.gz) *(extract & run `./install_linux.sh`)* | `/usr/OFX/Plugins/Newb Editor Tools.ofx.bundle` |

> **First-run security note (unsigned free plugin):**
> - **macOS:** If macOS says the developer cannot be verified, right-click `NewbEditorTools-macOS.pkg` -> **Open** -> **Open** (or allow it in *System Settings -> Privacy & Security*).
> - **Windows:** If Windows SmartScreen appears, click **More info** -> **Run anyway**.

---

## How to Use in DaVinci Resolve

Open **Effects -> Open FX -> Newb Editor Tools** (works on the **Edit**, **Color**, and **Fusion** pages).

### Simple Deflicker
1. Drag **Simple Deflicker** onto your flickering clip. It works out of the box with no tweaking required.
2. Optional controls in the Inspector:
   - **`Flicker Mode`:** **`Normal (Most Lights)`** *(default)* handles most LED and fairy-light flicker while staying sharpest. Switch to **`Heavy (Stubborn Flicker)`** if flicker is still visible.
   - **`Deflicker Strength`** (`0.00` to `1.00`, default `1.00`): how strongly to remove flicker.
   - **`Keep Sharpness`** (`0.00` to `1.00`, default `1.00`): preserves original detail on faces, hair, clothes, and text.

### Simple Outline & Fill
1. Drag **Simple Outline & Fill** onto any **Text+** title, transparent **PNG** logo, line-art drawing, or solid-background **JPG** logo. It automatically animates in at the start of the clip and out at the end with zero keyframes.
2. Controls in the Inspector:
   - **`Draw Order`:** **`All Together (Best for Images)`** *(default)* traces every outline at the same time before filling. **`Left to Right (Best for Text)`** and **`Right to Left (Best for Text)`** trace shapes one by one.
   - **`Animation`:** **`In & Out`** *(default)*, **`In Only`**, or **`Out Only`**.
   - **`Duration (Seconds)`** (`0.2` to `10.0`, default `1.5`): length of each outline and fill animation.
   - **`Outline Width`** (`0.5` to `15.0`, default `1.0`): thickness of the animated outline stroke.
   - **`Outline Color`:** **`Match Original`** *(default)* traces each shape in its own color, or pick **`Custom Color`**.
   - **`Remove Background`:** **`Off`** *(default)* keeps PNG or Text+ transparency. **`All Matching Color (Best for Text)`** removes any solid background color including inside letter gaps like P, B, and a. **`Outer Only (Keep Inner Shapes)`** removes only the outer background so inner shapes of the same color stay intact (like the white play triangle inside a YouTube logo on a white JPG).

---

## Uninstalling

- **macOS:** Delete `/Library/OFX/Plugins/Newb Editor Tools.ofx.bundle`.
- **Windows:** Uninstall **Newb Editor Tools** from *Settings -> Apps -> Installed apps*.
- **Linux:** Run `./uninstall_linux.sh` (or delete `/usr/OFX/Plugins/Newb Editor Tools.ofx.bundle`).

---

## License

Released under the [MIT License](LICENSE).
