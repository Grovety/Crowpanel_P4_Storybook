# CrowPanel P4 Fairy-Tale Storybook

Interactive branching stories with offline TTS via CrowPanel tinyTTS Add-on.

This project turns the CrowPanel into a self-contained storybook device. The panel displays illustrated scenes, plays narrated text through an attached AI Add-on, accompanies the story with animations, and lets the user choose between story branches. 

Story images and narration texts are fully user-defined and can be replaced with any custom content, allowing the same firmware to be reused for different stories or applications.

All processing happens locally on the devices — no cloud, network, or external services are involved.

## Hardware

- **GRC AI Add-on**:
  - [ELECROW GRC AI Add-on](https://www.elecrow.com/grc-ai-add-on-for-crowpanel-on-hx6538.html)
  - [tinyTTS firmware](https://github.com/Grovety/grc_ai_add-on/tree/Fairy_Tale_TinyTTS/grc_ai_add-on)
- **ELECROW CrowPanel Advance 7", 9", or 10.1"**:
  - [7" panel](https://www.elecrow.com/crowpanel-advanced-7inch-esp32-p4-hmi-ai-display-1024x600-ips-touch-screen-with-wifi-6-compatible-with-arduino-lvgl-micropython.html)
  - [9" panel](https://www.elecrow.com/crowpanel-advanced-9inch-esp32-p4-hmi-ai-display-1024x600-ips-touch-screen-wifi-6-support.html)
  - [10.1" panel](https://www.elecrow.com/crowpanel-advanced-10-1inch-esp32-p4-hmi-ai-display-1024x600-ips-touch-screen-wifi-6.html)
  - [Storyteller firmware](./firmware/)
- **microSD card**
- **Speaker**

The firmware will block on boot if either of these runtime requirements is missing:

- the GRC AI Add-on in the wireless slot
- the microSD card inserted into the TF card slot

> **First-time setup note**
>
> CrowPanel Advance ESP32-P4 contains a separate ESP32-C6 controller used for Wi-Fi communication.
> If the board is new, the ESP32-C6 may come from the factory with an older Wi-Fi firmware version.
> It is recommended to update it using the flashing utility from the [`esp32c6/`](./esp32c6/) folder before running the application.

## Repository Structure

- `firmware/` — flashing utility and prebuilt binaries.
- `esp32c6/` — flashing itility and binaries.
- `main/` — application entrypoint and top-level project configuration
- `components/` — reusable firmware components: UI, runtime, media, audio, provisioning, board support extensions, add-on transport
- `spiffs_root/assets/` — asset sources: 
   - `screen_stars/` — static UI assets
   - `story_pic/` — story images
- `assets_sdcard/` — runtime assets stored on the microSD card
- `assets_src/` — editable source assets used to generate runtime media
- `python/compile_mov_to_cfa.py` — script used for preparing CFA animation assets from source material

## Features
- **Embedded device focus:** designed for 1024x600 CrowPanel Advance ESP32-P4 panels with local storage, touch interaction, and an attached speech add-on.
- **Image <-> text binding:** each story node combines a still image, reading text, question text, and two branch labels.
- **AI Add-on integration:** the CrowPanel sends narration text to the GRC AI Add-on, triggers playback, monitors narration state, receives the returned audio stream, and plays it back locally.
- **SoftAP provisioning and personalization:** the device can start a local setup flow for entering the user name, store it persistently, and reuse it in the personalized intro phrase.
- **SD-card animation pipeline:** small storyteller animations are played from GIF assets on the microSD card, while large book transitions use preprocessed CFA assets prepared specifically for efficient runtime playback.
- **Persistent settings:** user name, volume, and brightness are saved locally and restored on boot.

## How Narration Works

The CrowPanel runs the main firmware responsible for UI rendering, story logic, and user interaction. It displays each story scene on the screen, controls the overall branching flow, manages screen transitions, and decides when narration or choice states should appear.

For every story scene, the CrowPanel sends the associated narration text to the GRC AI Add-on. The add-on runs tinyTTS locally, converts the text into audio, and streams the audio back to the CrowPanel. The CrowPanel receives that stream, buffers it, and plays it through the connected speaker while keeping the storyteller and book animations responsive.

## Storage Model

This project intentionally splits assets across two storage backends:

- **SPIFFS**
  - small decorative assets used by the UI
  - story still images bundled with the firmware image set
- **microSD**
  - large animation assets accessed through `sd:/assets/...`
  - use a FAT32-formatted card

In the current repository:

- SPIFFS sources live under `spiffs_root/assets/`
- microSD sources live in `assets_sdcard/`

At runtime, the firmware expects the SD assets to be available under:

```text
<SD root>/assets/
```

That means the contents of `assets_sdcard/` should be copied into an `assets/` directory at the root of the microSD card.

## Animations and Media Pipeline

### Storyteller overlay

- The storyteller is currently rendered from GIF assets on the microSD card.
- The shipped runtime asset set uses the current filenames `bird_idle.gif`, `bird_start_talk.gif`, and `bird_talk.gif` in `assets_sdcard/`.
- At runtime, the firmware switches between idle, pre-talk, and talk-loop storyteller states according to narration state.

### Book animation

- The repository ships `book_open.cfa`, `book_swipe.cfa`, and `book_close.cfa` in `assets_sdcard/` for the large book transitions.
- The book animation path is designed around larger, more display-heavy sequences than the storyteller overlay, so the project uses dedicated CFA runtime assets for the book instead of relying on large GIF playback.
- Rendering a large animated GIF frame-by-frame is expensive on this hardware: each frame still has to be decoded, palette and transparency/disposal rules must be interpreted, the frame must be converted into the color and alpha representation expected by LVGL, and only then can it be drawn.
- For the repeated 1024x600 open, swipe, and close transitions, that per-frame GIF cost is too high, so the book assets are prepared offline into a playback-friendly format that is much closer to what the runtime and LVGL already need.
- The repository includes [`python/compile_mov_to_cfa.py`](./python/compile_mov_to_cfa.py) for converting source MOV clips into the runtime CFA assets.

## Provisioning, Wi-Fi Remote

The firmware supports local user-name onboarding through a SoftAP provisioning flow. The device starts a local SoftAP, shows the connection steps and setup URL on-screen, exposes a captive-portal-style page, stores the entered user name persistently, and injects that name into the intro phrase at runtime.

This repository currently pulls in `espressif/esp_wifi_remote` for `esp32p4` via [`components/softap_provisioning/idf_component.yml`](./components/softap_provisioning/idf_component.yml). On this target that also brings in `espressif/esp_hosted`.

## Git LFS

This repository uses Git LFS for large binary assets.

Before cloning, run:

```bash
git lfs install
```

The currently tracked groups are defined in [`.gitattributes`](./.gitattributes), including:

- `assets_src/anim_mov/*.mov`
- `assets_src/fonts_ttf/*.ttf`
- `assets_sdcard/*.cfa`

If Git LFS is not installed, these files may appear as pointer files instead of the real contents.

GitHub ZIP downloads are also not a reliable way to fetch the full asset set for this repository. Large tracked files may download as tiny pointer files instead of the real assets.

## Build and Managed Components

- **ESP-IDF version:** `v5.5.2`
- **Target:** `esp32p4`
- **Configuration baseline:** [`sdkconfig.defaults`](./sdkconfig.defaults)
- **Managed component lockfile:** [`dependencies.lock`](./dependencies.lock)

## Quick Start

### 1. Install ESP-IDF framework v5.5.2
### 2. Initialize Git LFS
```bash
git lfs install
```

### 3. Clone the repository with Git LFS assets

```bash
git clone <repository-url>
cd <repository-directory>
git lfs pull
```

### 4. Prepare the hardware

- insert the **GRC AI Add-on** into the CrowPanel wireless slot
- connect a speaker to the board speaker connector
- prepare a microSD card and copy runtime assets to: 
```text
<SD root>/assets/
```
For example, the resulting card layout should contain files such as:

```text
assets/book_open.cfa
assets/book_swipe.cfa
assets/book_close.cfa
assets/bird_idle.gif
assets/bird_start_talk.gif
assets/bird_talk.gif
```
#### USB-C ports and power

CrowPanel Advance ESP32-P4 has two USB-C ports:

- **UART0** — flashing firmware and serial logs
- **USB 2.0** — native USB port, can also provide extra 5V power

Use **UART0** as the main cable for flashing and debugging.  
If the board becomes unstable under load — resets, brownouts, lost serial logs, audio/backlight/Wi-Fi issues — connect a second USB-C cable to **USB 2.0** as supplemental **5V power**.

If one cable works reliably, the second cable is not needed.

### 5. Build

```bash
idf.py build
```

### 6. Flash

```bash
idf.py -p <PORT> flash
```

### Flashing Prebuilt Images

Use the strict flasher in [`firmware/`](./firmware/) (see [`firmware/flash_tool.md`](./firmware/flash_tool.md)).

Required files inside the selected folder:

- `bootloader.bin` @ `0x0000`
- `partition-table.bin` @ `0x8000`
- `proj.bin` @ `0x10000`
- `spiffs.bin` @ `0x110000`

## UI (SquareLine Studio / LVGL)

UI sources live in `components/ui/`. The current UI is centered around three main screens plus a settings overlay inside the story screen.

### Title screen

1. The title screen presents the decorative intro scene and visual atmosphere for the storybook.
2. Its decorations are loaded from SPIFFS assets in `spiffs_root/assets/screen_stars/`.
3. The screen acts as the visual introduction before the user continues into onboarding or the story flow.

### Provision screen

1. The provisioning screen is responsible for local onboarding and name setup.
2. It shows the SoftAP SSID and setup URL on-screen, including QR codes for faster connection.
3. The user connects to the panel's local network, opens the setup page, and submits the name that the storyteller should use.
4. That name is stored persistently and later reused in the intro line and in the settings UI.

### Story screen

1. The story screen is the main runtime screen for narration, branching, and endings.
2. The current scene illustration is loaded from SPIFFS, staged in memory, and displayed inside the book composition.
3. Once the scene image is ready, the firmware starts narration through the GRC AI Add-on using the text associated with the current story node.
4. During playback, the book transition and storyteller overlay stay active while the reading text is shown on the page.
5. After narration finishes on a non-final scene, the UI reveals the current question and two branch choices.
6. Selecting a choice starts the next book swipe transition, loads the next story scene, and starts the following narration segment.
7. On final scenes, the firmware closes the book, plays the outro phrase, and transitions into the restart state.

### Settings screen

1. The screen lets the user adjust volume and brightness, view the stored user name, clear the saved name, and restart the app.
2. Settings changes are persisted locally so the next boot restores the same values.

![](readme_images/title.png)
![](readme_images/provision.png)
![](readme_images/close.png)
![](readme_images/open_text.png)
![](readme_images/open_choice.png)
![](readme_images/settings.png)
