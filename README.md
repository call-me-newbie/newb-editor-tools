<p align="center">
  <img src="ofx_plugin/installers/assets/NewbEditorTools-icon.png" width="124" height="124" alt="Newb Editor Tools Suite Icon">
</p>

<h1 align="center">Newb Editor Tools</h1>

<p align="center">
  <b>Free, GPU-Accelerated OpenFX Plugin Suite for DaVinci Resolve Free and Studio</b>
</p>

<p align="center">
  <a href="https://github.com/call-me-newbie/newb-editor-tools/releases/latest">
    <img src="https://img.shields.io/badge/DaVinci%20Resolve-Free%20%2B%20Studio-24292F?style=for-the-badge" alt="DaVinci Resolve Free and Studio">
  </a>
  <a href="https://github.com/call-me-newbie/newb-editor-tools/releases/latest/download/NewbEditorTools-macOS.pkg">
    <img src="https://img.shields.io/badge/macOS-Universal%2012%2B-0A84FF?style=for-the-badge&logo=apple&logoColor=white" alt="macOS Universal">
  </a>
  <a href="https://github.com/call-me-newbie/newb-editor-tools/releases/latest/download/NewbEditorTools-Windows.exe">
    <img src="https://img.shields.io/badge/Windows-64--bit-0078D6?style=for-the-badge&logo=windows&logoColor=white" alt="Windows 64-bit">
  </a>
  <a href="https://github.com/call-me-newbie/newb-editor-tools/releases/latest/download/NewbEditorTools-Linux.tar.gz">
    <img src="https://img.shields.io/badge/Linux-64--bit-FCC624?style=for-the-badge&logo=linux&logoColor=black" alt="Linux 64-bit">
  </a>
  <a href="LICENSE">
    <img src="https://img.shields.io/badge/License-MIT-22C55E?style=for-the-badge" alt="MIT License">
  </a>
</p>

<p align="center">
  One lightweight install adds all 4 plugins cleanly under a single <b>Newb Editor Tools</b> folder in DaVinci Resolve.<br>
  Native <b>Apple Metal</b>, <b>OpenCL</b>, and multi-threaded <b>CPU</b> support. Zero watermarks, zero accounts, zero extra runtimes.
</p>

<br>

<table align="center">
  <tr>
    <td align="center" width="210">
      <a href="#1-simple-deflicker">
        <img src="ofx_plugin/installers/assets/SimpleDeflicker-icon.png" width="96" height="96" alt="Simple Deflicker"><br>
        <b>Simple Deflicker</b>
      </a><br>
      <sub>Remove LED + light flicker</sub>
    </td>
    <td align="center" width="210">
      <a href="#2-simple-outline--fill">
        <img src="ofx_plugin/installers/assets/SimpleOutlineFill-icon.png" width="96" height="96" alt="Simple Outline + Fill"><br>
        <b>Simple Outline + Fill</b>
      </a><br>
      <sub>Trace + fill text and logos</sub>
    </td>
    <td align="center" width="210">
      <a href="#3-simple-showcase">
        <img src="ofx_plugin/installers/assets/SimpleShowcase-icon.png" width="96" height="96" alt="Simple Showcase"><br>
        <b>Simple Showcase</b>
      </a><br>
      <sub>Floating cards + Corner Video</sub>
    </td>
    <td align="center" width="210">
      <a href="#4-simple-cta">
        <img src="ofx_plugin/installers/assets/SimpleCTA-icon.png" width="96" height="96" alt="Simple CTA"><br>
        <b>Simple CTA</b>
      </a><br>
      <sub>Social + YouTube CTAs</sub>
    </td>
  </tr>
</table>

<br>

---

## Download & Install

Grab the installer for your OS below (or open the [Releases page](https://github.com/call-me-newbie/newb-editor-tools/releases/latest)), run it, and **restart DaVinci Resolve**:

| Operating System | Direct Download | Installs To |
| :--- | :--- | :--- |
| **macOS** *(Apple Silicon + Intel, macOS 12+)* | [**NewbEditorTools-macOS.pkg**](https://github.com/call-me-newbie/newb-editor-tools/releases/latest/download/NewbEditorTools-macOS.pkg) *(double-click)* | `/Library/OFX/Plugins/Newb Editor Tools.ofx.bundle` |
| **Windows** *(64-bit)* | [**NewbEditorTools-Windows.exe**](https://github.com/call-me-newbie/newb-editor-tools/releases/latest/download/NewbEditorTools-Windows.exe) *(double-click)* | `C:\Program Files\Common Files\OFX\Plugins\Newb Editor Tools.ofx.bundle` |
| **Linux** *(64-bit)* | [**NewbEditorTools-Linux.tar.gz**](https://github.com/call-me-newbie/newb-editor-tools/releases/latest/download/NewbEditorTools-Linux.tar.gz) *(extract and run `./install_linux.sh`)* | `/usr/OFX/Plugins/Newb Editor Tools.ofx.bundle` |

> [!NOTE]
> **First-run security prompt (unsigned free plugin):**
> - **macOS:** If macOS says the developer cannot be verified, right-click `NewbEditorTools-macOS.pkg` -> **Open** -> **Open** (or allow it in *System Settings -> Privacy & Security*).
> - **Windows:** If Windows SmartScreen appears, click **More info** -> **Run anyway**.

---

## Plugins Inside the Suite

### 1. Simple Deflicker

<table>
  <tr>
    <td width="136" align="center" valign="middle">
      <img src="ofx_plugin/installers/assets/SimpleDeflicker-icon.png" width="112" height="112" alt="Simple Deflicker Icon">
    </td>
    <td valign="top">
      <b>Open FX Filter</b> (<code>Effects -> Open FX -> Newb Editor Tools</code>)<br><br>
      Removes LED, fairy-light, and fluorescent light flicker (such as shooting 30 fps in a 50 Hz country or 25 fps in a 60 Hz country) while keeping faces, hair, text, and moving subjects sharp in real time. Drag it onto any flickering clip and it works out of the box with zero keyframes.
    </td>
  </tr>
</table>

<details>
<summary><b>Inspector Controls (Simple Deflicker)</b></summary>

- **`Template` + `Save Custom Preset`:** Restore **`Default`** or select **`Custom #1`**, **`Custom #2`**, or **`Custom #3`** to save and recall persistent presets across projects and restarts. The **`Save Custom Preset`** button unlocks whenever a Custom slot is selected so **`Default`** stays protected.
- **`Flicker Mode`:** **`Normal (Most Lights)`** *(default)* handles most LED and fairy-light flicker while staying sharpest. Switch to **`Heavy (Stubborn Flicker)`** if flicker is still visible.
- **`Deflicker Strength`** (`0.00` to `1.00`, default `1.00`): how strongly to remove flicker.
- **`Keep Sharpness`** (`0.00` to `1.00`, default `1.00`): preserves original detail on faces, hair, clothes, and text.

</details>

<br>

### 2. Simple Outline + Fill

<table>
  <tr>
    <td width="136" align="center" valign="middle">
      <img src="ofx_plugin/installers/assets/SimpleOutlineFill-icon.png" width="112" height="112" alt="Simple Outline + Fill Icon">
    </td>
    <td valign="top">
      <b>Open FX Filter</b> (<code>Effects -> Open FX -> Newb Editor Tools</code>)<br><br>
      Animates any <b>Text+</b> title, transparent <b>PNG</b> logo, line drawing, or solid-background <b>JPG</b> logo by smoothly tracing its outlines first and then filling it with color (Manim style). Animates in at the start of the clip and out at the end automatically with zero keyframes and built-in background removal.
    </td>
  </tr>
</table>

<details>
<summary><b>Inspector Controls (Simple Outline + Fill)</b></summary>

- **`Template` + `Save Custom Preset`:** Restore **`Default`** or save persistent settings in **`Custom #1`**, **`Custom #2`**, or **`Custom #3`**.
- **`Draw Order`:** **`All Together (Best for Images)`** *(default)* traces every outline at once before filling. **`Left to Right (Best for Text)`** and **`Right to Left (Best for Text)`** trace shapes one by one.
- **`Animation`:** **`In + Out`** *(default)*, **`In Only`**, or **`Out Only`**.
- **`Duration (Seconds)`** (`0.2` to `10.0`, default `1.5`): length of each outline and fill animation.
- **`Outline Width`** (`1.0` to `5.0`, default `1.0`): thickness of the inside-aligned animated outline stroke with rounded tips.
- **`Outline Color`:** **`Match Original`** *(default)* traces each shape in its own color, or pick **`Custom Color`**.
- **`Remove Background`:** **`Off`** *(default)* keeps PNG or Text+ transparency. **`All Matching Color (Best for Text)`** removes any solid background color including inside letter gaps like P, B, and a. **`Outer Only (Keep Inner Shapes)`** removes only the outer background so inner shapes of the same color stay intact (such as the white play triangle inside a YouTube logo on a white JPG).
- **`Drop Shadow`:** Toggle a soft drop shadow behind both the animated outline and the filled text or logo (default ON).

</details>

<br>

### 3. Simple Showcase

<table>
  <tr>
    <td width="136" align="center" valign="middle">
      <img src="ofx_plugin/installers/assets/SimpleShowcase-icon.png" width="112" height="112" alt="Simple Showcase Icon">
    </td>
    <td valign="top">
      <b>Open FX Filter</b> (<code>Effects -> Open FX -> Newb Editor Tools</code>)<br><br>
      Turns any video clip, YouTube screen recording, article, or website screenshot placed above your main video into a polished floating showcase card. Includes 1-click templates (<b>Videos</b>, <b>Websites</b> with 3D tilt, and <b>Corner Video</b>), rounded corners, borders, soft drop shadow, slide/pop/outline animations with motion blur, slow zoom, edge cropping, and background dimming with zero keyframes.
    </td>
  </tr>
</table>

<details>
<summary><b>Inspector Controls (Simple Showcase)</b></summary>

- **`Template` + `Save Custom Preset`:** 1-click starting styles for **`Videos`** *(default)*, **`Websites`** (with `-8` degree 3D tilt), and **`Corner Video`** (compact Picture-in-Picture preview in the top right corner with space above for YouTube info cards and `0%` background dim), plus 3 persistent custom slots (**`Custom #1`**, **`Custom #2`**, **`Custom #3`**).
- **`Animation Type` + `Animation`:** Choose **`Slide Up`**, **`Slide Left`**, **`Slide Right`**, **`Pop + Scale`**, **`Outline + Fill`** (traces the rounded frame border first, then smoothly fills the card), or **`None`**, and apply it **`In + Out`**, **`In Only`**, or **`Out Only`**.
- **`Duration (Seconds)` + `Motion Blur`:** Control entrance and exit speed (`0.10` to `10.0` seconds, default `0.5`) and cinematic motion blur (`0.0` to `1.0`).
- **`Position`, `Card Size (%)`, `Rounded Corners`, `Border Width`, `Border Color`, + `Drop Shadow`:** Place the floating card in **`Center`**, **`Top Right`**, **`Top Left`**, **`Bottom Right`**, **`Bottom Left`**, or **`Top Right (Below YT Card)`**, size it from `15%` to `100%`, style its rounded corners and border (`0.0` to `20.0`, default `5.0`), and toggle the soft drop shadow on or off (default ON).
- **`Background Dim (%)`:** Darkens the video underneath (`0%` fully clear to `100%` solid black, default `75%`).
- **`3D Tilt` + `Slow Zoom`:** Add subtle left or right 3D perspective angle and toggle gentle continuous zoom-in on or off.
- **`Crop Edges`:** Collapsible top, bottom, left, and right edge trimmers to hide browser tabs, docks, or scrollbars (pre-filled automatically by the `Videos` and `Websites` templates).

</details>

<br>

### 4. Simple CTA

<table>
  <tr>
    <td width="136" align="center" valign="middle">
      <img src="ofx_plugin/installers/assets/SimpleCTA-icon.png" width="112" height="112" alt="Simple CTA Icon">
    </td>
    <td valign="top">
      <b>Standalone Timeline Generator</b> (<code>Effects -> Toolbox -> Generators -> Newb Editor Tools</code>)<br><br>
      A transparent Call To Action generator you drag straight onto Track V2 above your video (no clip or Adjustment Clip required). Includes authentic YouTube Like and Subscribe burst animations, 12 real official social brand logos, a dedicated <b>Link in Description</b> template, official YouTube Dark and Light themes, native PNG/JPG custom logo picker, permanent template saving, and slide/pop/outline animations with zero keyframes.
    </td>
  </tr>
</table>

<details>
<summary><b>Inspector Controls (Simple CTA)</b></summary>

- **`Template`, `Save Template`, + `Delete Selected Template`:** 1-click presets with real official logos for **`YouTube`**, **`X`**, **`Buy Me a Coffee`**, **`Discord`**, **`Patreon`**, **`Instagram`**, **`TikTok`**, **`Twitch`**, **`GitHub`**, **`Mastodon`**, **`Bluesky`**, **`Ko-fi`**, and **`Link in Description`**. Click **`Save Template`** on any platform to permanently save your own channel name, handle, logo, button text, and style onto that template so every new timeline drop is ready automatically, or use **`Delete Selected Template`** to remove a custom template you added.
- **`Theme`, `Name / Title`, `Handle / Subtitle`, `Button Text`, `Clicked Text`, `Accent Color`, + `Choose Logo...`:** Switch between official YouTube **`Dark Mode`** (`#0E0E0E`) and **`Light Mode`** (`#FFFFFF`), customize button text in any language, pick any **`Accent Color`**, and click **`Choose Logo...`** to pick a PNG or JPG logo directly from Finder, File Explorer, or your Linux file chooser.
- **`Animation Type`, `Animation`, + `Duration (Seconds)`:** Choose **`Slide Up`**, **`Slide Left`**, **`Slide Right`**, **`Pop + Scale`**, **`Outline + Fill`** (traces just the outer rounded frame first, then fills), or **`None`**, with **`In + Out`**, **`In Only`**, or **`Out Only`**.
- **`Position`, `Card Width (%)`, `Rounded Corners`, `Border Width`, `Motion Blur`, + `Drop Shadow`:** Place anywhere (**`Bottom Center`**, **`Top Center`**, **`Center`**, **`Top Right`**, **`Top Left`**, **`Bottom Right`**, **`Bottom Left`**) with consistent frame width across all templates and theme-matched border colors.
- **`Add A New Template`:** Expand **`Add A New Template`** at the bottom, type **`New Template Name`**, and click **`Add A New Template`** to permanently add your own custom platform to the **`Template`** dropdown.

</details>

---

## Why Newb Editor Tools

- **Works on every desktop OS:** Universal macOS (`arm64` + `x86_64`, macOS 12+), Windows 64-bit, and Linux 64-bit
- **Fast GPU rendering everywhere:** Native Apple **Metal** on macOS, **OpenCL** on Windows and Linux (NVIDIA, AMD, Intel), plus automatic multi-threaded **CPU** fallback
- **Zero external dependencies:** Self-contained OpenFX bundle with no extra DLLs, dylibs, or third-party runtimes required
- **Persistent presets across restarts:** Save your custom styles and channel info once and reuse them in every future DaVinci Resolve project
- **Free and open-source:** Released under the [MIT License](LICENSE)

---

## Uninstalling

- **macOS:** Delete `/Library/OFX/Plugins/Newb Editor Tools.ofx.bundle`.
- **Windows:** Uninstall **Newb Editor Tools** from *Settings -> Apps -> Installed apps*.
- **Linux:** Run `./uninstall_linux.sh` (or delete `/usr/OFX/Plugins/Newb Editor Tools.ofx.bundle`).
