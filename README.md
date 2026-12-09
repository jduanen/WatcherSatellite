# WatcherSatellite
SenseCAP Watcher hardware used as a Home Assistant Voice Satellite

ESPHome firmware that turns a SeeedStudio SenseCAP Watcher into a push-to-talk
Home Assistant voice satellite (chatting with an LLM via HA's Ollama
integration), with a wheel/touch UI.

![SeeedStudio SenseCAP Watcher](./assets/SeeedStudioSenseCapWatcher.png)

## TBD

* Phase 6B: figure out what other App to add
* Phase 8: wireless charging back
  - test out circuit
  - make model of back and print it
* keep image content and allow for follow-up queries
* add text input entities for (both the text and multi-modal models) so that the context added to queries can be modified in the HA GUI

## Operation

![SeeedStudio SenseCAP Watcher](./assets/SeeedStudioSenseCapWatcher.png)

### App Launcher

The top-level display page for this device provides a menu containing all
of the available apps and the Settings page.

![Apps Launcher](./screenshots/launcher.gif)

* long-press the home screen to open the launcher: **Assistant**,
  **Camera**, **Aircraft** or **Settings** (wheel: turn and press; or tap)
* the chosen app becomes the home screen, which every other page returns to;
  it is remembered across reboots
* double-click the wheel button in any app (including its listening,
  thinking and reply pages) to leave it: a voice request, reply,
  announcement or picture description in progress is cancelled and the
  launcher opens. Pages that finish later return to the launcher until an
  app is chosen. Not on the launcher or Settings pages.
  - the second press must start within 350 ms (`double_click_ms` in
    `packages/input.yaml`) of releasing a short first click
  - so a single click on the Aircraft and Camera pages acts 350 ms after
    release; in the Assistant the first press starts a request as usual,
    and the second cancels it
* **Aircraft**: radar of nearby aircraft, see below
* **Camera**: take pictures and talk to a multimodal assistant, see below

### LLM Assistant App

This device doesn't use a wake-word, but rather, a tap on the touchscreen
or a (single) click of the scroll wheel is used to signal the start of a
(speech-based) query to be issued to the currently selected LLM.

![Assist Ready](./screenshots/assistant_ready.gif)
![Assist Listening](./screenshots/assistant_listening.gif)
![Assist Thinking](./screenshots/assistant_thinking.gif)
![Assist Speaking](./screenshots/assistant_speaking.gif)
![Assist Error](./screenshots/assistant_error.gif)

* hold the wheel button, speak, release
  - release mutes the mic; HA's speech detection then ends the request
    (about a second) and the reply is spoken
  - `voice_assistant.stop` is not used on release because HA treats a stop
    request as an abort and gives no reply
* or tap the idle screen to talk; HA's speech detection ends the request
* the idle page shows "Not connected" until HA is ready to take voice
  requests (e.g. for ~30 s after boot or an update); talking does nothing until
  it shows "Ready"
* press the button while a request or reply is in progress to cancel it;
  on screen, tap while listening/thinking, or long-press while speaking
  - replies play through the media player, so cancel stops them at once
    (with a plain speaker HA streams the reply at real-time pace and only a
    new request can stop it, so a reply couldn't be cancelled)
* the screen shows what was heard while thinking and the reply text while
  speaking (turn the wheel to scroll a long reply)
  - ESPHome's voice_assistant cuts the reply text to 500 characters (497 +
    "...") before the display gets it; the spoken reply is complete
  - after the reply finishes, its text stays on screen for 60 s; long-press
    to close it sooner, or press the button to ask the next question
  - short taps are ignored on the reply page: the SPD2010 touch driver can
    split a drag into several taps
* follow-up questions within 5 minutes of the last one continue the same chat
* status LED: off = idle, blue = listening, pulsing amber = thinking,
  green = speaking, red (3 s) = error
* HA-side settings on the device page
  - **Assistant**: the pipeline that uses the Ollama conversation agent
  - **Finished speaking detection**: `Relaxed`, so a pause while still holding
    the button is less likely to end the request early
* in the Ollama integration options, "Max history messages" limits how much of
  the chat the LLM sees
* **Status LED Indicator** switch (device page, Configuration): turns the
  status LED colours on/off

### Camera App

In addition to making speech input queries on the selected LLM, this app
takes a snapshot with the device's camera and sends that as a query to the
defined multi-modal model. In response, the device prints a description of
the given image, as well as generating speech output.

![Example Camera Picture](./screenshots/camera_picture.gif)
![Description of Example Camera Picture](./screenshots/camera_description.gif)

* click the wheel (or tap the screen) to take a picture; it is shown on
  screen (cropped to a circle) and becomes HA's **Camera** entity. Then it
  is described: "Describing...", and the description appears on the reply
  page and is spoken. Hold the wheel to talk; long-press the screen for the
  launcher.
* description: HA's `ai_task.generate_data` with the picture attached
  (`ai_task_entity`, default `ai_task.ollama_multi_modal_ai_task`: an AI
  Task using a vision model; override under `substitutions:` in the stub),
  spoken with `assist_satellite.announce` on this device (uses the current
  pipeline's TTS). The device's own camera and assist satellite entities
  are found in HA from its assistant select (`assistant_select`), so their
  names don't matter. Gives up after 90 s.
* detail: HA's **Description Detail** select or Settings -> **Description**
  (the same setting): Brief (one sentence), Normal (two or three) or
  Detailed (under 120 words); kept across reboots
* instructions: the text sent with the picture for each detail level is
  HA's **Description Instructions Brief / Normal / Detailed** (device
  configuration, up to 255 characters; "Answer in plain sentences..." is
  always appended). Edits apply to the next description; every reboot
  puts back the defaults
* follow-up questions (hold to talk) about a described picture: the Assist
  pipeline only turns speech into text. The device then stops that request
  and ignores its reply. The question goes to the same AI Task, with the
  picture attached again and the conversation so far (the description and
  earlier questions and answers, about the last 3000 characters). The answer
  is shown and spoken like the description. A new picture starts a new
  conversation.
  - before the first description, talking goes to the Assistant 2 pipeline,
    whose conversation agent does not see the picture
* resolution: HA's **Camera Resolution** select (device configuration):
  416x416 (default) or 640x480; kept across reboots
* assistant: the Camera app talks to the pipeline chosen in HA's
  **Assistant 2** select (e.g. one with a multimodal model); the other apps
  use **Assistant**. HA only picks Assistant 2 by wake word, which this
  device doesn't use, so while the Camera app is the home app the device
  sets its **Assistant** select to Assistant 2's pipeline, and puts the
  previous one back when you pick another app. (Changing Settings ->
  Assistant while in the Camera app changes it only until you leave.)
* requires **Allow the device to perform Home Assistant actions** (as for
  Settings -> Assistant). The select's entity ID must be
  `select.sensecap_watcher_assistant_2`; otherwise set `assistant2_select`
  under `substitutions:` in the stub
* "Take Picture" (HA, diagnostic) also takes a picture

### Aircraft app

In addition to the Apps that interact with an LLM, this device includes an
App that shows the current state of the local airspace as given by a local
ADS-B receiver.

![Aircraft Situation Display](./screenshots/aircraft_radar.gif)
![Information for Selected Aircraft](./screenshots/aircraft_detail.gif)

* data: your ADS-B receiver's `aircraft.json` (readsb / dump1090 / tar1090),
  set as `adsb_url` in the stub's `substitutions:`; polled every 5 s while the
  radar is showing and the assistant is idle
* centred on HA's home zone (`zone.home`); north is up
* range rings at 1/3, 2/3 and full range, labelled in miles; set the range
  in Settings -> **Radar range** (2-30 mi, default 8)
* each aircraft: a dot coloured by altitude (orange < 3,000 ft, yellow
  < 10,000, green < 20,000, light blue < 30,000, violet above; grey on the
  ground, white unknown), sized by category (small = light/unknown,
  medium = large, big = heavy; square = helicopter), with a line showing its
  direction (longer = faster); the nearest 6 show their callsign
* controls on the radar and details pages:
  - turn the wheel: select the next farther / nearer aircraft (white ring)
  - click the wheel button (or tap the screen): radar -> details of the
    selection (the nearest if none); details -> back to the radar
  - hold the wheel button (0.5 s or more): push-to-talk, as on the
    Assistant page
  - long-press the screen: app launcher
* details: callsign, type, registration and operator, route (airport codes
  and cities), altitude and climb/descent, speed and track, distance and
  direction from home, squawk; turning the wheel steps through aircraft
  - type, registration, operator and route come from
    [adsbdb](https://www.adsbdb.com) (free, no key), looked up once per
    aircraft
* the `adsb` component is pulled from this repo on GitHub
  (`adsb_source`), so push `components/` before building in HA; `dev.yaml`
  uses the local copy

### Settings

The final item on the top page's App list is the Settings App which allows
options for all of the apps to be selected.

![Example Settings Screen](./screenshots/settings.gif)
![All of the Settings Options](./screenshots/settings_full.gif)

* open from the launcher; "Done" returns to the home screen
* turn the wheel to move between items; press to select. On a slider or the
  assistant list, press to start editing, turn to change, press to finish.
  Touch works too.
* the selected item has a cyan ring, which turns orange while editing
* items
  - **Assistant**: the HA pipeline (LLM) to talk to; "Default" is HA's
    preferred pipeline. Applied 1.5 s after the selection stops changing.
  - **Volume**: 0-100 %, the same as the **Media Player** entity's volume in
    HA (kept across reboots); 0 % is silent, 1-100 % spans -48..+16 dB on the
    DAC (0 dB is at 75 %; above that is digital gain, which can clip loud
    speech)
  - **Brightness**: backlight, 10-100 % (kept across reboots)
  - **Screen off**: turn the backlight off after 30 s, or 1, 3 or 5 min, with no
    input, or **Never** (the default; kept across reboots). Any touch, wheel
    turn or button press turns it back on, and also acts as usual (e.g. a
    turn on the idle page changes the volume; holding the button talks). The
    screen stays on while the assistant is running.
  - **Description**: Camera app picture description length (Brief /
    Normal / Detailed), the same as HA's **Description Detail**
  - **Status LED**: same as the Status LED Indicator switch
  - **New chat**: forget the current conversation now
  - **Reboot**: press, then press again within 3 s (also a **Reboot** button
    in HA)
  - **Power off**: press, then press again within 3 s
* on the idle page, turning the wheel changes the volume
* touchscreen: HA's **Touchscreen** switch (device configuration, kept across
  reboots; on by default). When off, touches are ignored, including tap to
  talk and waking the screen; the wheel works as usual.
* HA requirements for **Assistant**
  - ESPHome integration → device → Configure: enable **Allow the device to
    perform Home Assistant actions**
  - the device's assistant select must be `select.sensecap_watcher_assistant`;
    if HA named it differently, set `assistant_select` under `substitutions:`
    in the stub

### Battery and power

**TBD**

![Low Battery Page](./screenshots/power_notice.gif)

* battery level (and a charge symbol while charging) shows at the bottom of
  the screen; HA gets **Battery Level**, **Battery Voltage** and **Charging**
  - level uses Seeed's voltage curve; voltage is read every 10 s and
    averaged, so it lags changes by about 30 s
* power off: **Power Off** button in HA, or Settings → Power off
  - only works on battery: on USB power the ESP32 stays on but the display
    loses power, so the device reboots and then shows "On USB power: unplug
    to power off"
* power on: hold the wheel button about 3 s
* low battery (only while not charging):
  - at 15 % the battery level turns red, and if the device is idle a
    "Battery low" notice shows once
  - at 5 % for about 90 s it powers itself off, so the battery is never run
    flat (a flat battery can't power the device on; plug in USB to recover)
  - levels are `battery_warn_level` / `battery_off_level` substitutions in
    `packages/power.yaml`; override them in the stub's `substitutions:`

## Seeedstudio SenseCAP Watcher Hardware Overview

* ESP32-S3, 32MB Flash, 8MB PSRAM
* Camera OV5647, 120deg FOV, fixed focus at 3m, connected to Himax NPU
* Mic connected to ES7243E ADC
  - I2C Address 0x14 (not default 0x10)
  - on the Right I2S channel
* Speaker connected to ES83211 DAC with 1W amplifier
  - on the Left I2S channel
  - must turn on expander pin 12 to power amp
* 1.45" 412x412 round touch display
* rotary wheel with push button
* WS2812 RGB status LED
* 400mAh Li-ion battery
* Grove I2C connector
* WiFi bgn, 2.4GHz
* BTLE 5
* reset button
* USB-C
  - back: power input only
  - bottom: power, i/o, and programming
* uSD slot
* Himax HX6538 NPU with 16MB Flash
  - connected to camera
* comes with mounting HW that attaches to the case

### Hardware pin map

From SeeedStudio's BSP in `SenseCAP-Watcher-Firmware/components/sensecap-watcher`.

| Function | Pin |
|---|---|
| Main I2C (expander, codecs, RTC) | SDA GPIO47, SCL GPIO48 |
| Touch I2C | SDA GPIO39, SCL GPIO38 |
| IO expander | PCA9535 (TCA9555-compatible) @ 0x21, INT GPIO2 |
| LCD QSPI | CLK GPIO7, D0-D3 GPIO9/1/14/13, CS GPIO45, backlight GPIO8 |
| Wheel | A GPIO41, B GPIO42, button = expander pin 3 |
| RGB LED | GPIO40 |
| Himax AI chip | SPI2: CLK GPIO4, MOSI GPIO5, MISO GPIO6, CS GPIO21 (SD card CS GPIO46 on the same bus, held high); sync = expander pin 6, reset = 7, power = 11. Its console/AT UART is the USB port's second serial interface (921600 baud); GPIO17/18 did not reach it |
| I2S | MCLK 10, BCLK 11, LRCLK 12, DIN (mic) 15, DOUT (spk) 16 |
| Codecs | ES8311 @ 0x18 (7-bit), ES7243E @ 0x14 |
| Expander outputs | 8 SD power, 9 LCD power, 10 system power, 11 Himax power, 12 speaker amp, 14 Grove power, 15 battery ADC enable |
| Expander inputs | 0 charging, 1 standby, 2 VBUS present, 3 wheel button, 4 SD detect, 5 touch INT |
| Battery ADC | GPIO3 (divider 62k/20k), enabled by expander pin 15 |

## Objectives, Features, and Development Approach

* Objectives
  - use a SenseCAP Watcher device as a Home Assistant Voice Satellite

* Features
  - don't use a wake word, just push-to-talk
  - initially, just send queries to LLM via HA's Ollama integration, and get back responses
    * make it do a full chat -- i.e., retain context between queries until no query is given for more than some amount of time

* Approach
  - use ESPHome and follow implementation approach of other HA Voice Satellites
    * use HA's ESPHome Builder to manage the device's firmware
  - start with generic ESP32-S3 and add voice components
    * i2s_audio, microphone, speaker, voice_assistant, and (optionally) micro_wake_word
  - initially, don't use the Himax chip and the camera
    * see if we can use the Watcher binaries to add support for the camera
  - make the WS2812 LED act as the led ring on other satellite types
  - use the scroll wheel and touch display to navigate the UI
  - make a UI that supports more than one top-level functions
    * menu-based screens that allow navigation into nested pages, make selections, and return back up to the previous level
  - the initial Top-Level Function is LLM chat (initially, the only function implemented)
    * settings page for changing parameters
      - select model to interact with
      - set speaker volume output volume
  - additional Top-Level Functions are TBD (with Aircraft Tracker as the first one)

## Directory Layout

| Path | Purpose |
|---|---|
| `stub/sensecap-watcher.yaml` | Config to paste into HA's ESPHome Device Builder; pulls `packages/` from this git repo |
| `dev.yaml` | Same as the stub but includes `packages/` from the local checkout (local validate/flash) |
| `packages/watcher.yaml` | Includes all the packages below; the only file the stub and `dev.yaml` reference |
| `packages/board.yaml` | ESP32-S3, PSRAM, I2C/SPI buses, IO expander, power rails, backlight |
| `packages/display.yaml` | Round QSPI display, SPD2010 touch (HA **Touchscreen** switch), LVGL |
| `packages/input.yaml` | Rotary wheel (`wheel` sensor) and wheel button (`wheel_button`) |
| `packages/led.yaml` | WS2812 status LED (`status_led`), "Status LED Indicator" enable switch, `led_show` script |
| `packages/audio.yaml` | ES7243E mic ADC, ES8311 speaker DAC, shared I2S bus, mic (`va_mic`), speaker (`va_speaker`), amp power, "Media Player" (`va_media`) that plays replies and owns the volume |
| `packages/voice.yaml` | Push-to-talk `voice_assistant` (`va`), `va_talk`/`va_cancel` scripts, 5 min conversation timeout; drives LED and UI pages |
| `packages/ui.yaml` | LVGL status pages (idle, listening, thinking, speaking, error) and clock |
| `packages/settings.yaml` | Settings page (assistant, volume, brightness, screen off, status LED, new chat, power off), wheel as LVGL encoder |
| `packages/power.yaml` | Battery voltage/level, charging status, power off (HA button and settings item), battery label |
| `packages/launcher.yaml` | App launcher (Assistant / Camera / Aircraft / Settings) and the remembered home app |
| `packages/aircraft.yaml` | Aircraft tracker app: polls the ADS-B receiver, radar page |
| `components/adsb/` | ESPHome external component: parses `aircraft.json`, distances/bearings, draws the radar blips |
| `packages/camera.yaml` | Camera app; Himax AI chip + camera on SPI2: power/reset/sync pins, HA **Camera** entity, **Take Picture** button, **Camera Resolution** select, **Description Instructions** texts, Assistant 2 pipeline switching (Phase 7A) |
| `components/sscma/` | ESPHome external component: Seeed SSCMA AT protocol over SPI to the Himax (>= 4 ms between transfers); each picture takes two frames and drops the first, which the chip buffered after the previous request; still JPEG pictures as an ESPHome camera, shown in LVGL via the ESP32-S3 ROM JPEG decoder |
| `secrets.yaml.example` | Template for a local, git-ignored `secrets.yaml` |
| `snapshot.yaml` | `dev.yaml` plus the screenshot sequence: dumps every display page over USB |
| `tools/snapshot/` | Screenshot tooling: `lvsnap` external component, page sequence, capture (`recv.py`) and GIF (`togif.py`) scripts; see its README |
| `screenshots/` | GIF screenshots of the display pages, made with `tools/snapshot` |

## Setup

### In Home Assistant (ESPHome Device Builder)

1. make sure the Device Builder's `secrets.yaml` defines `api_encryption_key`,
   `ota_password`, `wifi_ssid`, `wifi_password`
2. create a new device and replace its YAML with `stub/sensecap-watcher.yaml`
  * the repo must be reachable by HA (public, or add credentials to the
   package `url`)
3. first install: connect the **bottom** USB-C port and use "Plug into this
   computer"
  * after that, updates go over the air

* N.B. the stub uses `refresh: 0s`, so every validate/compile re-pulls the
   packages from git; a larger value (e.g. `1d`) caches the clone, and new
   commits won't be seen until it expires
* N.B. after an update that first adds `voice_assistant`, reload the device in
   HA (Settings → Devices & services → ESPHome → device → ⋮ → Reload);
   until then HA doesn't serve voice requests and `voice_assistant.start` does nothing

### Local (optional)
```bash
python3 -m venv venv
./venv/bin/pip install esphome
cp secrets.yaml.example secrets.yaml   # then fill in real values
./venv/bin/esphome config dev.yaml     # validate
./venv/bin/esphome run dev.yaml        # compile + flash (USB or OTA)
```

### Screenshots (optional)
`snapshot.yaml` builds firmware that renders every display page and sends
it over the USB log; `tools/snapshot/README.md` has the steps. The results
are in `screenshots/`.

## Development Process

### Phase 0: Basic Hardware Verification

* Check every pin and expander number against the OSHW repo schematic (github.com/Seeed-Studio/OSHW-SenseCAP-Watcher) and the Seeed wiki:
  - wheel A/B,
  - wheel button
  - LED GPIO
  - I2S pins
  - codec addresses
  - amp-enable pin 12
  - power-hold pin 10
  - LCD power pin 9
  - battery ADC
* Also look for an existing community/ESPHome Watcher config (the SEEED-SENSECAP-WATCHER mipi_spi model means that upstream support exists) and reuse it where it matches
* Create the repo layout and the initial stub
* Verify that the stub passes validation in the HA ESPHome Device Builder

### Phase 1: Board Bring-Up (without Audio)

* create config yaml files
  - board.yaml, display.yaml (one "Hello" label), input.yaml, led.yaml.
* first time, flash over the bottom USB-C
  - Device Builder → "Plug into this computer"/web serial
  - use ESPHome's OTA to do updates after this
* verify the following
  - the device stays powered off USB (power-hold)
  - the device connects with HA
  - the display and backlight work properly
  - touch events show in the logs
  - wheel turns and button presses show in the logs and as HA entities
  - the LED can be set from HA

### Phase 2: Bring-Up Audio Features

* implement and check configs
  - audio.yaml
    * ES7243E (@0x14): mic on the right channel
    * ES8311 (@0x18): speaker on the left/mono channel
    * amp power on expander pin 12
    * mic and speaker share one I2S bus at 16 kHz/16-bit
* verify function of
  - speaker: send a TTS announcement/test tone to the device from HA
    * if needed, add a temporary media_player or use a voice_assistant TT reply)
  - mic: check that a voice_assistant run with an STT-only pipeline returns sensible text
  - check that full-duplex on the shared bus works
    * if it doesn't, fallback to splitting into separate I2S ports if the pins allow

### Phase 3: Push-to-Talk LLM Chat

* on the HA side
  - install the Ollama integration
  - create a conversation agent and an Assist pipeline (STT, e.g. Whisper/cloud; TTS, e.g. Piper)
  - assign the conversation agent to the device
* on the device
  - check voice.yaml
    * voice_assistant function: mic, speaker, noise suppression, auto gain, volume multiplier, conversation_timeout
    * no micro_wake_word
    * wheel button hold-to-talk
    * LED state mapping like a satellite LED ring
      - idle: off, listening: blue, thinking: pulsing amber, speaking: green, error: red
  - verify
    * hold → speak → release gets a spoken LLM reply
    * a follow-up question (within the timeout period) uses the earlier context
      - (e.g., "what did I just ask?").
      - and after the timeout, context is gone

### Phase 4: Status Display

* ui.yaml:
  - round-ring pages from the snippets (idle/listening/thinking + heard text/speaking + reply text/error)
  - top-layer clock from time:homeassistant
  - a 30 sec interval update
  - change the idle text to "Hold button or tap to talk"
    * remove the wake-word wording
* verify that each pipeline phase shows the right page and text
  - long replies wrap or scroll within the circle
  - the clock updates

### Phase 5: Settings UI (Wheel and Touchscreen)

* settings page will have sections for each of the top-level functions, starting with the LLM Chat function
* settings pages opened from idle by a long press or swipe
  - with an LVGL roller/list driven by the wheel (rotate = move, short press = select) and by touch
* LLM Chat settings pages
  - assistant/LLM: options list the HA pipeline names
      - selecting one runs homeassistant.action select.select_option on the device's own pipeline
  - volume: arc/slider mapped to speaker.volume_set
    * on the idle page, the wheel adjusts volume directly, with a brief on-screen arc
  - brightness: backlight
  - conversation timeout and new chat (reset the conversation now) -- only if cheap to do
* initially, keep it to these items
* settings should persist (restore_value globals/number entities) and be mirrored as HA entities
* verify that:
  - switching the LLM on the device changes which agent answers
    * the HA debug view shows the pipeline
  - volume and brightness persist across reboots

### Phase 6: Add Additional Top-Level Functions

#### Phase 6A: Aircraft Tracker

* show "radar" screen with range rings and aircraft icons
  - icons provide indication of things like the type, direction, altitude, and speed of each ADS-B vehicle along with it's callsign
* use thumbwheel to allow selection among the displayed vehicles and navigation
  - e.g., highlight icons starting with closest vehicle, and move among them with the scroll wheel, selecting the next closest/further vehicle depending on the direction of the wheel movement
  - select the highlighted vehicle with a click of the scroll wheel and display it's data in tablular form
  - allow popping back up to the higher level page

#### Phase 6B: TBD

**TBD**

### Phase 7: Camera and Associated Features

The SenseCap Watcher device has a Himax accelerator that is connected to the device's camera that I would like to make use of in this project.

#### Phase 7A: Image-based Assistant Queries

The first thing I'd like to be able to do is to click on the wheel to take a picture and then send that picture to a (multi-modal) LLM and get back a (written and spoken) description of what the image contains. I'd like to be able to modify the context for these queries so that I can get more or less detailed descriptions

### Phase 8: Wireless Charging Add-On

I want to put a new back on the SenseCap Watcher device that includes a larger battery and with wireless charging capability.

This is a hardware-only task and shouldn't require any changes (or even awareness) to the device's software.

## Links
* open-source HW documentation and firmware binaries
  - https://github.com/Seeed-Studio/OSHW-SenseCAP-Watcher
* SeeedStudio documentation
  - https://wiki.seeedstudio.com/watcher
* SeeedStudio github repo
  - https://github.com/Seeed-Studio/SenseCAP-Watcher-Firmware
