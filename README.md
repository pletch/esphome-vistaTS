# esphome-vistaTS

A wall touchscreen for Honeywell Vista-20P alarm panels, built on ESPHome and LVGL. It runs on an
Elecrow CrowPanel Advanced 7" (ESP32-P4, 1024×600) and joins the panel's ECP keypad bus the way
a touchscreen keypad does.

![The Security page, disarmed and ready to arm](sim/shots/64-weather-header.png)

- **Alarm functions over the bus:** arming, disarming, zones, bypass, the event log, the panel's
  console and emergency keys. They keep working with Wi-Fi or Home Assistant down.
- **Sounds:** keypad beeps, alarm tones and spoken announcements from the screen's own speaker.
- **Home Assistant (optional):** lights, locks, covers, thermostats, sensors and scenes.
- **Weather (optional):** for your ZIP code, in the header and on the screensaver, from
  [Open-Meteo.com](https://open-meteo.com/).
- **Desktop simulator:** try the screens without any hardware.

> [!WARNING]
> This is a hobby project, **not a UL-listed or certified alarm device**. You use it at your own risk:
> see the [Disclaimer](#disclaimer). Keep at least one regular keypad on the panel. If a monitoring
> company watches your system, put the account on test before trying alarms, emergency keys or the
> system test.

**Contents:** [Where it comes from](#where-it-comes-from) · [Status](#status) · [Screens](#screens) · [Hardware](#hardware) ·
[Installation](#installation) · [Configuration](#configuration) ·
[On-screen settings](#on-screen-settings) · [Troubleshooting](#troubleshooting) ·
[Simulator and tests](#simulator-and-tests) · [Disclaimer](#disclaimer) · [License](#license)

## Where it comes from

This project was made possible by my earlier one,
[**esphome-vistaECP-idf**](https://github.com/pletch/esphome-vistaECP-idf), which I have been using
on my own alarm system for quite some time. It connects a Vista panel to Home Assistant from an ESP32
at the panel. The bus code here, and much of what is known about how touchscreens talk to the panel,
come from that work. It is in turn based on
[esphome-vistaECP](https://github.com/Dilbert66/esphome-vistaECP) by Alain Turbide.

The two projects work well together: vistaECP-idf brings the alarm into Home Assistant, and this one
is the keypad on the wall. Neither needs the other.

Both use the same ECP protocol and bus code, from a shared component,
[honeywell-ecp-bus](https://github.com/pletch/honeywell-ecp-bus). ESPHome downloads it when it builds, so
there is nothing extra to install.

## Status

In development. Tested on one Vista-20P with one CrowPanel, board version V1.1.

| Part | State |
|---|---|
| Alarm screens, zone names and event log from the panel | Working |
| Level shifter board, as drawn below | Built and working |
| Sounds, spoken announcements, weather | Working |
| Home Assistant tiles and scenes | Working in the simulator; on the device, only lights have been tried |
| Emergency buttons | Included; what each one sends is [configurable](#emergency-keys) |
| Setting the panel's clock (`set_panel_clock`) | Included; off by default |
| More than one partition | Partial: each partition's state is followed through its keypad, but arm, disarm and bypass act on the home partition set for the screen's address in `*189` |
| Cameras | Not finished: the page opens, but shows no pictures yet |
| Case | To be completed |
| CrowPanel V1.2 and V2.0, other Vista panels | Not tested |

## Screens

These come from the simulator, which runs the same screen code as the device.

| | |
|---|---|
| ![Not ready](sim/shots/01-security-not-ready.png) **Not ready:** what is open, with Bypass & arm | ![Code pad](sim/shots/03-security-arm-pad.png) **Arming:** the code pad, with an Instant switch |
| ![Exit delay](sim/shots/05-security-exit-delay.png) **Exit delay** | ![Entry delay](sim/shots/30-entry-delay.png) **Entry delay:** takes over every page |
| ![Intrusion alarm](sim/shots/07-security-alarm.png) **Alarm** | ![Fire alarm](sim/shots/46-fire.png) **Fire:** silence without a code |
| ![Zones](sim/shots/09-zones.png) **Zones:** filter, select and bypass | ![Console](sim/shots/13-console.png) **Console:** the panel's display and keys, as on a wired keypad |
| ![Events](sim/shots/24-events.png) **Events:** the panel's own log | ![Alerts](sim/shots/26-alerts.png) **Alerts:** what each trouble means and what to do |
| ![Favorites](sim/shots/36-favorites.png) **Favorites** | ![Scenes](sim/shots/39-scenes.png) **Scenes:** some can arm the panel first |
| ![Emergency](sim/shots/15-emergency.png) **Emergency:** hold a button for 3 seconds | ![Screensaver](sim/shots/65-weather-screensaver.png) **Screensaver** with weather |

All of them are in [`sim/shots/`](sim/shots/).

## Hardware

### What you need

- **Panel:** a Vista-20P with a free touchscreen (AUI) address, and its installer code. See
  [step 2](#2-give-the-screen-an-address-in-the-panel) of the installation.
- **Screen:** Elecrow CrowPanel Advanced 7" ESP32-P4 (DHE04107D). The version is printed on the
  board; [`vista-ts.yaml`](vista-ts.yaml) is set up for V1.1.
- **Level shifter:** the small interface board below, which you build yourself.
- **12 V supply:** its own, able to give at least 1 A. Don't use the panel's keypad power: see
  [Power supply](#power-supply).
- **Optional:** a two-color red/green LED, common cathode (such as Kingbright
  WP3VEGW). It plugs into J4 on the level shifter,
  which has its resistors.

### Power supply

> [!CAUTION]
> **Don't power the screen from the panel's keypad terminals (Red and Black).** A Vista-20P supplies
> about 600 mA in all for its keypads, motion detectors, sirens and other devices. The screen alone is
> estimated to need up to about 600 mA at 12 V. Overloading that output can shut down keypads and
> sensors, and it drains the panel's backup battery much sooner in a power cut.

Use a separate, regulated 12 V DC supply rated for at least 1 A. For example:

| Supply | Output | Battery backup |
|---|---|---|
| Altronix AL624 | 12 V, 1.2 A | Yes. It also needs a plug-in AC transformer, and its output **must be set to 12 V**, not 24 V |
| Mean Well DRC-60A | 13.8 V, 2.8 A | Yes. DIN rail |
| Mean Well MDR-60-12 | 12 V, 5 A | No, unless it is plugged into a UPS. DIN rail |

- **Battery backup:** worth having. Without it the screen goes dark in a power cut, while the panel
  and its own keypads carry on.
- **Connect the negatives, never the positives.** The supply's negative joins the panel's Black, as
  described under [Wiring](#wiring). Don't connect its +12 V to the panel's Red.
- **Mains wiring:** some of these have exposed mains terminals. Put them in an enclosure, and get an
  electrician if you aren't sure.

### Level shifter

The bus runs at about 12 V and the ESP32 at 3.3 V, so **never connect the bus wires straight to the
CrowPanel**. This board converts Yellow and Green with three transistors, and makes the
CrowPanel's 5 V from the 12 V supply. It fits on 30 × 9 holes of perf board (3.0 × 0.9 in).

![Level shifter schematic](hardware/level-shifter/schematic.png)

![Level shifter perf board layout, component side](hardware/level-shifter/layout.png)

The full write-up is
[`hardware/level-shifter/level_shifter.html`](hardware/level-shifter/level_shifter.html): part
orientation, design checks and step-by-step bring-up. GitHub shows its source, so download it and
open it in a browser. **Read it before soldering.**

The bus uses **IO49 (RX) and IO50 (TX)** on the CrowPanel, set by `rx_pin` and `tx_pin` in
`vista-ts.yaml`.

#### Parts list

For ordering, [`level_shifter_mouser_bom.csv`](hardware/level-shifter/level_shifter_mouser_bom.csv) has the
same parts with manufacturer part numbers and a few spares.

| Qty | Ref | Part |
|---|---|---|
| 2 | Q3, Q4 | 2N3904BU NPN transistor, TO-92 |
| 1 | Q1 | 2N3906BU PNP transistor, TO-92 |
| 4 | R1, R3, R8, R13 | 10 kΩ ¼ W |
| 1 | R4 | 220 kΩ ¼ W |
| 1 | R6 | 68 kΩ ¼ W |
| 1 | R10 | 22 kΩ ¼ W |
| 1 | R11 | 47 kΩ ¼ W |
| 2 | R14, R15 | 120 Ω ¼ W, for the status LED |
| 1 | R12 | 330 Ω **1 W**, body 10 mm or less (Yageo MFR1WSJT-52-330R) |
| 2 | D1, D3 | SA15A TVS diode |
| 1 | U1 | Traco TSR 2-2450, 5 V 2 A step-down regulator |
| 1 | L1 | 10 µH inductor, 1.5 A or more (for example Würth 7447462100) |
| 2 | C1, C2 | 47 µF 50 V low-ESR electrolytic (for example Panasonic EEU-FR1H470); C2 is optional |
| 1 | C3 | 4.7 µF 50 V X7R, 1206 (Samsung CL31B475KBHNNNE) |
| 1 | J1 | 4-way 5.08 mm terminal block (Phoenix 1729144) |
| 1 | J2 | 2×4 male header, 2.54 mm |
| 1 | J4 | 3-way JST XH header (B3B-XH-A, "XH2.54"), for the status LED, with an XHP-3 housing and crimp contacts for its cable |
| 1 | J3 | 2-way 5.08 mm terminal block (Phoenix 1729128) |
| 1 | – | Pad-per-hole perf board, at least 30 × 9 holes |
| 1 | – | 4-way XH 2.54 mm housing with crimp contacts, for the CrowPanel's 5 V input |
| 1 | – | Cable from J2 to the CrowPanel's J7: 2×4 female housing, and a 2×12 male header |
| – | – | Tinned wire, and 22 AWG wire for 12 V, 5 V and ground |

Also suggested: a 2.5 A slow-blow fuse in the 12 V feed, if the supply doesn't have one.

### Wiring

| Level shifter | Goes to |
|---|---|
| J1 YEL | Panel Yellow (data from the panel) |
| J1 GRN | Panel Green (data to the panel) |
| J1 BLK | Negative of the 12 V supply |
| J1 +12V | Positive of the 12 V supply |
| J2 3V3 | 3V3, J7 pin 5 |
| J2 RX | IO49, J7 pin 18 |
| J2 GND (three) | GND, J7 pins 7, 8 and 10 |
| J2 TX | IO50, J7 pin 16 |
| J2 G | IO3, J7 pin 11 |
| J2 R | IO2, J7 pin 9 |
| J4 | Status LED: 1 green, 2 red, 3 common (GND) |
| J3 +5V | CrowPanel J10 (`UART_5V_IN`), pin 3 |
| J3 GND | CrowPanel J10 (`UART_5V_IN`), pin 4 |

- **Ground:** join the panel's Black to the 12 V supply's negative at one point, at the supply. The
  bus doesn't work without this shared ground. Don't run a second Black from the panel to J1.
- **Red:** the panel's Red wire isn't used. Cap it off so it can't touch anything.
- **J10:** leave pins 1 and 2 empty. Find pin 1 by the board's marking.
- **J7:** one cable from J2, ending in a full 2×12 male header so it can't go in shifted along by a
  pin. These pin numbers are for the **V1.1** CrowPanel. V1.2 and V2.0 differ: the write-up has a table.
  Leave J7 pins 2, 4 and 6 unwired: they are 5 V.
- **Status LED (optional):** plug it into J4, with its common lead on pin 3. That is usually the
  LED's middle lead, so it crosses over in the plug. Its resistors are on the board.
- **Before connecting the CrowPanel:** check the polarity at J1 with a meter, then check that J3
  reads 4.9 to 5.1 V. Reversed 12 V can destroy the regulator.

USB-C can stay plugged in while the board is powered through J10.

### Case

**To be completed.** The case design is in progress.

## Installation

You need [ESPHome](https://esphome.io/guides/installing_esphome) on a computer. This project is
built with version 2026.12.3.

### 1. Get the files

```sh
git clone https://github.com/pletch/esphome-vistaTS.git
cd esphome-vistaTS
```

Create `secrets.yaml` in that folder. `openssl rand -base64 32` makes a key.

```yaml
wifi_ssid: "your network"
wifi_password: "your password"
vista_ts_api_key: "the key you made"
```

### 2. Give the screen an address in the panel

The panel talks to touchscreens at up to four addresses, which Honeywell calls AUI addresses. The
screen needs one to itself, turned on in the panel's field `*189`. Until then the screen can show the
alarm's state, but the panel won't take commands from it.

**Choose an address.** `*189` has one entry per address, in this order:

| Entry | 1st | 2nd | 3rd | 4th |
|---|---|---|---|---|
| Address | 1 | 2 | 5 | 6 |

Older Vista-20P versions have only the first two. Don't use an address that belongs to:

- another touchscreen, such as a 6270, 6280 or Tuxedo
- Total Connect or another remote service, often at address 2
- vistaECP-idf, if you run it: its `aui_addr`

Two devices on one address garble each other's messages.

**Turn it on.** You need the installer code and a regular keypad with a text display, with the system
disarmed.

1. Enter programming: installer code + `8` `0` `0`.
2. See what is set now: press `#` `1` `8` `9` and write the digits down. A 0 means that address is off.
3. Press `*` `1` `8` `9`, then enter **every** digit again, changing only the one for your address.
   Each digit is that touchscreen's **home partition**:

   | Digit | Meaning |
   |---|---|
   | `0` | Address off |
   | `1` | On, home partition 1 (the usual choice) |
   | `2` | On, home partition 2 |
   | `3` | On, the common partition |

   For example, to turn on address 2 where `*189` shows `1 0 1 1`, enter `1` `1` `1` `1`.
4. The keypad beeps three times and moves on to the next field. Press `#` `1` `8` `9` to check your entry.
5. Leave with `*` `9` `9`.

> [!CAUTION]
> Don't press `*97`: it erases the panel's programming. Don't leave with `*98`: it can block the
> installer code from getting back into programming until the panel is powered off and on.

**Tell the screen.** Set the same number as `address:` in `vista-ts.yaml`, in the next step. You can
change it later on the screen, in Tools → Panel address, once the new address is on in `*189`.

These steps follow Honeywell's Vista-20P programming guide. If your panel's own guide differs, go by
that.

### 3. Edit `vista-ts.yaml`

It is a complete, working configuration for one house. Check these first:

- `address`: the AUI address you turned on in step 2.
- `transmit: false`, for now, so the screen only listens.
- `partitions` / `keypad_address`: the address of a keypad already on that partition.
- `exit_delay` and `entry_delay`: the same as the panel's `*34` and `*35`.
- `panic_keys`: the file turns Fire and Police off for testing. See
  [Emergency keys](#emergency-keys).
- `weather`: your own ZIP code, or remove the block.
- `home_assistant`: your own entities, or an empty list.

**If your CrowPanel isn't a V1.1:** V2.0 has newer ESP32-P4 silicon (`engineering_sample: false`), a
different audio chip, and Elecrow's example gives the Wi-Fi data pins (`d0_pin` to `d3_pin`) as 14
to 17 instead of 17 to 14. V1.2 also moved some J7 pins. Check your version's schematic; neither has
been tried here.

### 4. Flash it over USB

Connect the USB-C port that shows up as a CH340 serial port, then:

```sh
esphome run vista-ts.yaml
```

On first start the screen may also update its Wi-Fi chip, once. Later updates go over Wi-Fi with the
same command.

### 5. Connect the bus, listening only

Power everything off, wire the level shifter as [above](#wiring), and power up. Within 30 seconds the
start-up page should give way to the Security page. Open a door and check that the screen follows.

### 6. Turn on sending

Set `transmit: true` and flash again. The screen signs on, then reads the zone names and event log.
Check that arming and disarming work before you rely on it.

### 7. Home Assistant (optional)

Add the device when Home Assistant finds it, using the key from `secrets.yaml`. For the tiles to
control anything, open **Settings → Devices & services → ESPHome**, configure the device, and turn on
**Allow the device to perform Home Assistant actions**.

The screen doesn't publish the alarm's state to Home Assistant. For that, use
[esphome-vistaECP-idf](https://github.com/pletch/esphome-vistaECP-idf) on its own ESP32.

## Configuration

Keep `reboot_timeout: 0s` under both `api:` and `wifi:`. ESPHome's defaults would restart the screen
every 15 minutes while Home Assistant or Wi-Fi is down.

### `vista_touchscreen`: the panel

```yaml
vista_touchscreen:
  id: vista_ts
  rx_pin: 49
  tx_pin: 50
  invert_rx: false
  address: 2
  transmit: true
  partitions:
    - partition: 1
      keypad_address: 16
  exit_delay: 45s
  entry_delay: 30s
```

| Option | Default | What it does |
|---|---|---|
| `rx_pin` | Required | GPIO for Yellow, through the level shifter |
| `tx_pin` | Required | GPIO for Green, through the level shifter |
| `address` | Required | The screen's AUI address: 1, 2, 5 or 6. Tools → Panel address overrides it |
| `invert_rx` | `true` | **Set to `false` for the level shifter above.** `true` suits a plain 33k/10k resistor divider |
| `uart_num` | `1` | Hardware UART for the bus, 1 to 4 |
| `transmit` | `false` | Send keys and queries. When off, the screen only listens |
| `partitions` | Partition 1, keypad 16 | Each partition to follow: `partition` (1–8) and `keypad_address` (16–23), a keypad on that partition |
| `exit_delay` | `60s` | The panel's exit delay, for the countdown. Up to 255 s |
| `entry_delay` | `30s` | The panel's entry delay, for the countdown. Up to 255 s |
| `zones` | None | Overrides for the panel's zone names and types (below) |
| `panic_keys` | The 6270 touchscreen's keys | What the Emergency buttons send (below) |
| `set_panel_clock` | `false` | Correct the panel's clock when it is over a minute off (below) |
| `time_id` | The only `time:` component | Where `set_panel_clock` gets the time. Required if there is more than one |
| `debug_log` | `false` | Extra bus logging |
| `raw_dump` | `false` | Wiring check: logs raw bytes and does nothing else. Needs `transmit: false`. The log can include codes typed at keypads |
| `ecp_bus_path` | None | For development: a local copy of the `honeywell-ecp-bus` code, used instead of the pinned download |

#### Zones

With `transmit: true` the names and types come from the panel. List a zone only to override it, or to
name zones while listening only:

```yaml
  zones:
    - {zone: 3, name: Back door, type: door}
```

`type` is `door`, `window`, `motion`, `glass`, `smoke`, `co` or `other` (the default). `partition`
defaults to 1.

#### Emergency keys

By default Fire and Police send the same keys as a Honeywell 6270 touchscreen's own buttons, which
are zones 95 and 99 on a Vista-20P. Medical is off. To use a function key your installer set up, or to
turn a button off:

```yaml
  panic_keys:
    fire: A       # A, B, C, D or none
    police: none
    medical: C
```

These can bring a real emergency response. Know what each one does on your panel first.

#### Panel clock

The screen shows the panel's own clock. With `set_panel_clock: true` it also corrects that clock from
the `time:` component, either `sntp` or `homeassistant`. It needs `transmit: true`. Turn it on in
**only one device** on the panel: leave it off if vistaECP already does this with
`aui_auto_clock_sync`.

### `vista_ts_ui`: the screens

| Option | Default | What it does |
|---|---|---|
| `backend` | Required | The panel: the id of `vista_touchscreen`, or of `vista_ts_sim` for a demo |
| `ha_backend` | None | The id of `vista_ts_ha`, for Home Assistant tiles |
| `home_assistant` | Empty | What to show from Home Assistant (below) |
| `partitions` | Partition 1 | Partition names: a list of `number` and `name`. The first is the home partition |
| `arm_modes` | `[away, stay, night]` | Arm buttons to show |
| `instant_modes` | `[away, stay]` | Modes that offer the Instant switch (no entry delay) |
| `weather` | None | Weather (below) |
| `backlight` | None | The display's light, for brightness, night dimming and screen off |
| `speaker` | None | Speaker for beeps, tones and speech: 16 kHz, 16-bit |
| `amplifier` | None | Switch that turns the amplifier on only while a sound plays |
| `voice` | None | Folder of spoken phrases, such as `ui/voice`. Without it the screen doesn't speak |
| `status_led` | None | `green` and `red` outputs. Green means ready to arm, red means armed |
| `save_settings` | `true` | Keep on-screen settings and favorites after a restart |
| `fonts` | From `ui/fonts.yaml` | Replaces individual fonts |

#### Home Assistant tiles

Only what you list is shown. Add an empty `vista_ts_ha:` block with an id, and name that id as
`ha_backend`:

```yaml
vista_ts_ha:
  id: ha_tiles

vista_ts_ui:
  # ...
  ha_backend: ha_tiles
  home_assistant:
    entities:
      - {entity_id: light.kitchen, name: Kitchen lights, area: Kitchen}
      - {entity_id: lock.front_door, name: Front door, area: Outside}
      - {entity_id: scene.good_night, name: Good night, icon: weather-night, arm: stay}
    favorites: [light.kitchen, lock.front_door]
```

| Entity option | Default | What it does |
|---|---|---|
| `entity_id` | Required | A `light`, `switch`, `input_boolean`, `fan`, `lock`, `cover`, `climate`, `sensor`, `binary_sensor`, `scene` or `script` |
| `name` | From the entity id | Name on the tile |
| `area` | `Other` | Group on the Devices page |
| `icon` | By type | One of the names in `HA_ICONS`, in [`vista_ts_ui/__init__.py`](components/vista_ts_ui/__init__.py) |
| `note` | None | A line of text under the name, for scenes |
| `arm` | None | Scenes and scripts only: arm `away`, `stay` or `night` first. The code goes only to the panel, never to Home Assistant |

`favorites` is the starting set; after that, change it on the screen. `cameras` is accepted too, but
shows no pictures yet. [`sim/common.yaml`](sim/common.yaml) has a full example.

#### Weather

```yaml
  weather:
    zip_code: "12345"        # keep the quotes
    units: imperial          # or metric
    update_interval: 30min   # 10min to 2h
```

Outside the US, give `latitude` and `longitude` in place of `zip_code`. The ZIP code is looked up once,
at zippopotam.us, when you build. The device sends Open-Meteo only the position, rounded to about a
mile. It doesn't need Home Assistant.

### `vista_ts_sim`: demo mode

To check the screen and touch with no panel wired, set `backend: demo_panel` under `vista_ts_ui`. The
header shows "Demo". **Change it back to `vista_ts` before real use.**

## On-screen settings

**Settings** and **Tools** are in the Menu. Both need a code, which the panel checks. Tools and the
Security section need the master code.

| Page | What's there |
|---|---|
| Settings → Display | Brightness, night dimming (10 PM to 6 AM), screensaver, clean the screen |
| Settings → Sounds | Volume, key beeps, spoken announcements, delay beeps, door chime. Alarm tones ignore the volume |
| Settings → Security | Arm without a code (the panel's quick arm), Instant by default, which pages need a code |
| Settings → Home Assistant, Network, Time, About | Connection details, 12 or 24-hour clock, versions |
| Tools | Bus diagnostics, system test, touch test, sound test, panel address, restart |

Codes are never stored or logged by the screen; `raw_dump` is the one exception (see the table above).
Damaged and unknown bus packets are logged at DEBUG level with possible code digits shown as `x`.
The first 40 since a restart are kept in memory and listed each time a log connects.

## Troubleshooting

| Problem | Check |
|---|---|
| "No data from the panel" | Yellow, and the shared ground. `invert_rx: false` for the level shifter. That `rx_pin` matches the wiring |
| Shows the alarm's state but can't arm or disarm | `transmit: true`. The address is [turned on in `*189`](#2-give-the-screen-an-address-in-the-panel) and matches the screen's. Green, and `tx_pin` |
| Odd behavior, or commands sometimes lost | Another device using the same address |
| Wrong or missing zone names | They need `transmit: true`. A zone listed in the YAML keeps that name |
| Emergency buttons grayed out | `panic_keys` is set to `none` |
| Tiles say "No response" | "Allow the device to perform Home Assistant actions" is off |
| Restarts about every 12 seconds at start-up | The Wi-Fi data pins (`d0_pin` to `d3_pin`) are in the wrong order for your board version |
| Countdown doesn't match the panel | `exit_delay` and `entry_delay` |

Tools → Bus diagnostics shows live traffic and errors. `esphome logs vista-ts.yaml` shows more.

## Simulator and tests

The simulator needs a Linux desktop with ESPHome and SDL2 (`libsdl2-dev`). In it, `1234` is the master
code and `0000` is refused.

```sh
esphome run sim/vista-ts-sim.yaml      # the screens in a window; the mouse is your finger
tools/shots_compare.py check           # compare every screen with sim/shots/
tests/run.sh                           # desktop tests
```

The tests need a C++17 compiler and a copy of the `honeywell-ecp-bus` repo beside this one (see
[Where it comes from](#where-it-comes-from)).

| Folder | Contents |
|---|---|
| `components/vista_touchscreen/` | The panel: bus, zones, event log, commands |
| `components/vista_ts_ui/` | The screens, sounds and weather |
| `components/vista_ts_ha/` | Home Assistant tiles |
| `components/vista_ts_sim/`, `sim/` | The pretend panel and the simulator |
| `hardware/level-shifter/` | The interface board |
| `ui/` | Fonts and spoken phrases |

[`PLAN.md`](PLAN.md) has the design, what is known about the protocol, and the status of each part.

## Disclaimer

- **Not certified.** Neither this software nor the hardware described here has been tested, listed or
  approved by UL or any other safety or certification body, for burglary, fire, carbon monoxide or any
  other use. Adding it to an alarm system may affect that system's own certification, and may matter to
  your insurer, your monitoring company or local codes. Check with them if it does.
- **Don't rely on it for safety.** It can fail, show the wrong state, or fail to send a command. It must
  not be your only way to arm, disarm, or learn of an alarm, and it doesn't replace listed keypads,
  smoke or carbon monoxide detectors, or professional monitoring.
- **Your responsibility.** You connect it to your alarm system at your own risk. To the extent the law
  allows, the author accepts no responsibility for any effect on your alarm system or its monitoring,
  including missed or false alarms, emergency responses and their fees, lost panel programming, damaged
  equipment, injury, or loss.
- **No warranty.** It is provided as is, without warranty of any kind. The licenses below have the full
  terms.
- **Not affiliated with Honeywell or Resideo.** Their names appear only to say which panels this works
  with.

## License

- **Everything except `components/vista_touchscreen/`** is under the MIT License (`LICENSE`).
- **`components/vista_touchscreen/`** is under the GNU Lesser General Public License v2.1
  (`COPYING.LESSER`), as is the ECP bus code it downloads when building, `honeywell-ecp-bus`. That comes from
  [esphome-vistaECP](https://github.com/Dilbert66/esphome-vistaECP), copyright (C) 2020 Alain
  Turbide, through esphome-vistaECP-idf. Each file's header
  says who holds its copyright.
- **The spoken phrases in `ui/voice/`** are AI-generated with Google Cloud Text-to-Speech;
  `ui/voice/VOICE.md` says where they come from.

The firmware is built with ESPHome, whose C++ code is under the GPLv3, so a firmware binary as a
whole falls under the GPLv3 as well.
