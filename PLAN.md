# vistaTS — Plan for a DIY Vista Touchscreen on the Elecrow CrowPanel Advanced 7" ESP32-P4

Goal: a wall touchscreen that joins the Vista-20P ECP keypad bus the way a Honeywell touchscreen
does. **Its main job is the alarm system**: it reproduces the security functions of a 6270 without
depending on Wi-Fi or Home Assistant. Controlling Home Assistant entities is an added capability.

References, each for a different thing:
- **Screen structure: Honeywell's current ProSeries touchscreen (PROWLTOUCH / PROA7PLUS UI).** Its
  Security screen is home, and a Menu groups Favorites, Devices, Sensors, Cameras, Scenes, Events,
  Settings and Tools. Its Z-Wave role (Devices, Favorites, Scenes) is what Home Assistant fills here.
  It talks Wi-Fi to a ProSeries panel, not ECP, so it is a UI reference only.
- **Vista-specific features: the Tuxedo Touch,** the last Honeywell touchscreen made for Vista/ECP:
  Console mode, event-log filters, Show Zones filters, Night-Stay, Voice Chime.
- **Bus protocol: the 6270s already on the panel.** Every command is captured from them. A command
  never seen from a 6270 is not sent (no Tuxedo or ProSeries device is available to capture from).
- All three are functional references only: original look, icons and wording (see Risks).

It replaces one of the two existing 6270s. The `vista_alarm_panel` component (esphome-vistaECP-idf)
stays on its own ESP32 at the panel and keeps publishing the alarm to Home Assistant.

**Hard requirement: every alarm function works with Home Assistant and Wi-Fi down.** Status, LEDs,
tones, arming/disarming, bypass, zones, event log, panic, console and the clock all run from the ECP
bus alone. Concretely:
- `api: reboot_timeout: 0s` and `wifi: reboot_timeout: 0s`: ESPHome's defaults reboot the device
  after 15 minutes without HA or Wi-Fi, which would take the keypad down during an outage.
- No alarm screen, sound, LED or command path uses `homeassistant` sensors, HA actions, or waits on
  the API. HA data feeds only the HA pages.
- The clock comes from the panel (AUI time query), not SNTP or HA. Optionally (`set_panel_clock: true`,
  off by default) the panel's clock is itself corrected from SNTP or HA.
- Alarm UI state is cached locally (zone names in NVS), so a boot with no network shows a full UI.
- HA pages degrade to a greyed "Home Assistant unavailable" state and never block navigation.

---

## 1. Decisions already made (from the vistaECP-idf design discussion, Dec 2026)

| Topic | Decision |
|---|---|
| Board | Elecrow CrowPanel Advanced 7" ESP32-P4 (DHE04107D): 1024×600 IPS MIPI-DSI, GT911 touch, 16 MB flash / 32 MB PSRAM, ESP32-C6 Wi-Fi 6 over SDIO, onboard speaker amp |
| Bus pins | J7 header: **IO50 TX (green) / IO49 RX (yellow)**, 3.3 V, through the level shifter (in use since 18 Dec 2026; first planned on GPIO47/48, the "UART0_OUT" header). The P4 boot log goes to GPIO37/38 |
| LEDs | J7 header: **GPIO3 green (Ready), GPIO2 red (Armed)**, through R14/R15 and J4 on the level shifter, on the same J7 plug as the bus; 7 spare GPIOs remain on J7 on V1.1 (4, 5, 25, 27, 28, 51, 52) |
| Avoid | I2C header (shared with touch), 5V-IN connector UART (GPIO33/34, level-shifted) |
| Bus interface | Same level-shift / pull-down circuit as the panel-side ESP32 |
| Power | Separate 12 V keypad supply (DRC-60A or MDR-60-12 on the UPS) → Traco TSR 2-2450 switching regulator (5 V 2 A; replaces the delayed Pololu D36V28F5) mounted on the level-shifter board behind an LC input filter that keeps its ripple off +12 V and Black (Dec 2026; `hardware/level-shifter/`) → J3 → the CrowPanel's J10 "UART_5V_IN" (XH2.54 4-pin: pin 3 +5 V, pin 4 GND; pins 1–2 are UART TXD3/RXD3, left empty). Per the V1.1 schematic, J10 and both USB-C ports are diode-ORed (DSS34 each) into the board's 5 V, so USB can stay connected. Common ground with the panel; only green/yellow/black go to the bus |
| Power limits in firmware | Backlight PWM capped (~70%), dim when idle / blank at night, one speaker, alarm volume capped so the board stays ≲0.6 A @12 V |
| C6 radio | Flash ESPHome's esp-hosted image once via test pads P21/P25/P31 (+P36 IO9, P37 EN, K1 on V2.0); later updates via `update: esp32_hosted` over SDIO |
| Alarm sounding | Driven from the bus (F7 beep code), never from Wi-Fi/HA. Silencing follows the panel, not screen taps. A reboot mid-alarm resumes the tone on the next F7 frame. The panel's bell output stays the real siren |
| Protocol rule | Only send bus traffic that a real touchscreen or keypad has been seen sending. No guessing at AUI write commands |

Board facts to confirm on arrival (Elecrow's pages are inconsistent):
- **Hardware revision** printed on the PCB. V2.0 = P4 silicon v3.2, ES8311 codec + ES7210 dual mic, RTC. Earlier = NS4168 amp, pre-v3 silicon (`engineering_sample: true`), and V1.2 swapped IO53/54 with IO27/28 — re-check the J7 pin map against that revision's schematic.
- Elecrow's ESPHome example uses `mipi_dsi` model `WAVESHARE-ESP32-P4-WIFI6-TOUCH-LCD-7B`, reset GPIO41, GT911 on I2C GPIO45/46 (INT 42, RST 40), backlight LEDC on GPIO31 (GPIO29 inverted power), esp32_hosted C6 on SDIO (CLK 18, CMD 19, D0–D3 14–17, reset 32), `esp_ldo` channels 3/4 at 2.5 V. Audio I2S reportedly BCLK 22 / LRCLK 21 / DATA 23, amp enable GPIO30.
- Elecrow's example also uses GPIO48 as a demo LED — no conflict, GPIO48 isn't used here.

**The bus stays on the P4, not the C6** (decided Dec 2026). The C6 exposes only its flashing pads
(P21 RXD0, P25 TXD0, P36 IO9, P37 EN, P31 GND). Using UART0 there would put the C6's ROM boot log on
the bus TX at every C6 reset, block the only recovery path for the C6, and need custom C6 firmware
that breaks ESPHome's esp32_hosted updates; a single 160 MHz core shared with Wi-Fi is also a worse
place for the ~208 µs preamble switch. Separation comes from FreeRTOS tasks and queues on the P4.
If Phase 2's measurements show rendering disturbing the bus: first pin LVGL to one core; then an
external ESP32 running the vistaECP bus code as a co-processor on the IO49/IO50 UART; the P4's LP
core (own LP UART) is a last resort.

---

## 2. What a 6270 does, and how each piece maps to the bus

Each 6270 has **one address**, from 1, 2, 5 or 6 (enabled in `*189`); yours are **5 and 6**. It uses
that same address for everything: AUI queries and commands, and Console-mode keys, which go out as
F6 key replies when the panel polls that address (aui-re2.txt: keys answered `F6 06` from the
touchscreen at address 6).

**Address plan:**
- **Development: address 2.** Both 6270s (5, 6) stay in service until the final swap. Address 2 was
  Total Connect's (no subscription) and is currently disabled in `*189`. Before Phase 3, enable the second
  `*189` entry (value 1; what the value means beyond enabling, e.g. the console partition, is to be
  verified), then exit with `*99`. Address 1 stays the
  panel-side ESP32's `aui_addr`.
- **Final swap:** either keep the screen on 2 and set the retired 6270's `*189` entry to 0, or move the
  screen to the retired unit's address (5 or 6) and set entry 2 back to 0. Either way, only one device
  may answer any address.
- The address is a YAML option, never hard-coded. Tools → Panel address can change it on the screen (1, 2,
  5 or 6), as the 6270 sets its own: behind the master code, saved over the YAML's until a factory
  reset, and used once nothing is on its way to the panel (no restart; `VistaBus` takes the address
  with each packet). About shows the address in use.

| 6270 feature | Source on the bus | Status of our decoding |
|---|---|---|
| Status bar: Ready / Not Ready, Armed mode, top condition (exit/entry delay, alarm, fire, trouble, fault, low battery) | AUI status poll `62 02 EC=1;Cl` every ~10 s + panel push `c 02 EC=1;El=` on change; F7 lights; F8 `5A 03` partition status | Decoded. Stay/Night/Instant arming codes **not captured** |
| Green/red LEDs | F7 Ready / Armed bits | Decoded |
| Entry/exit beeps, chime, alarm, fire tones | F7 3-bit beep/tone code | Dec 2026 capture: 1/2/3 = that many beeps (disarm and chime toggle / test mode / arming accepted); 5 = slow beeps (Away exit, entry delay); 4 = fast (their last 10 s). **Alarms carry 0**: keypads sound them from the alarm state |
| Arm Away / Stay / Night / Instant | 6270 sends an AUI command (not captured) | **Not captured.** Fallback: code + arm key as F6 key replies at the device's address (already proven by `CommandWriter`) |
| Disarm | AUI `b ... 88 EC <code>;El=...` | Seen; exact framing to be confirmed from captures |
| Bypass zones | AUI `b` command; bypass list EJ=5 | Seen; list format decoded |
| Zone list with names/types | `b EI=p;Ca` count, `b EI=p;EC=n;Cl` per zone; refresh when config counter `6B 0B EC=3;Cl` changes | Decoded (aui-prg.txt); **implemented** (`aui_client`) |
| Faulted zones | `b EI=1;EJ=2;EC=1;Cl`; F8 record 03 fault map | Decoded; F8 **implemented** (`panel_decoder`), with the F7 display as the fallback |
| Event log | `k EI=p;EJ=cat;Ca` / `...;EC=n;Cl` | Decoded for EJ 14 (all) and 7 (open/close); **implemented** with EJ 14, filtered on the screen |
| Clock display | `05 02 CC` → `YYMMDDhhmmss` + weekday (0 Sunday), every 2 min as the 6270s ask | Decoded; **implemented** (`aui_client`): header clock and night dimming |
| Set the panel's clock | `05 02 EC=<EC>YYMMDDhhmmssW` → empty reply (vistaECP on the bus, captured 26 and 28 Dec 2026) | **Implemented**, off by default (`set_panel_clock`): sent when a 2-minute reading is over 60 s off, at most hourly once the panel has answered. Not yet run on the panel from this device |
| Console mode (virtual keypad) | F7 display frames + F6 key replies at the device's address | Decoded and proven (aui-re2.txt matches `ecp_protocol.cpp` encoding) |
| Panic / emergency keys | Keypad A–D (0x1C–0x1F) or key pairs | Encoding exists in `ecp_protocol.cpp`; which form the 6270 uses **not captured** |
| Chime on/off, Test, other "More choices" | Probably keypad sequences or AUI commands | **Not captured** |
| Low-battery / trouble lists | One of EJ 3/4/6 | **Not identified** |
| Setup: brightness, volume, screen clean, screen saver | Local to the device | Nothing to decode |
| Voice / message center (6270V-type features) | Local | Spoken announcements: fixed phrase list, no zone names (Tim, Dec 2026) |

The unknown items are handled by a dedicated capture phase (Phase 4) using the remaining 6270 and
the passive AUI decoder already in vistaECP-idf (`debug_log`). Until a command is captured, the UI
uses the keypad-address path for it.

---

## 2a. Screen design: ProSeries patterns, Vista functions

Reference: PROA7/PROA7PLUS User Guide 800-25080A (local copy `Pro-A7-User-Manual.pdf`, git-ignored),
whose screens the PROWLTOUCH shares. Book page n = PDF page n+8. We follow its **structure and
behaviour**; the artwork (shield glyphs, icons, colours, wording) is our own.

### Security home screen (tile style; manual p. 3, 7, 9 for behaviour)
Same Home Assistant tile look as the device pages. Mock-up approved by Tim on 2026-12-13:
https://claude.ai/artifact/81ehcys1QiwnkiwwMJAkzW#artboard-Security
- Header: weather left (optional, from Open-Meteo), "Security" centred, connection dots for **Panel** and **HA**, and
  the clock (from the panel) on the right. Bottom bar and panic keys as on every page.
- Left card: large shield badge coloured by state (green ready, orange not ready / exit delay, red
  armed), status word, one detail line, then a short zone list (open, bypassed, alarm memory, or
  "All N zones closed").
- Right side, disarmed: one large tile per enabled arm mode (Away / Stay / Night), straight to the
  code pad (the HA alarm-panel pattern, one tap fewer than the ProSeries options sheet). Below them,
  shortcut tiles: Zones, Events, Console.
- The modes offered are configurable, so unused ones never appear. Tim's house uses Away and Stay:
  ```yaml
  vista_touchscreen:
    arm_modes: [away, stay]     # any of away, stay, night; default [away, stay, night]
    instant_modes: [away, stay] # modes that show the Instant switch on the code pad
  ```
  The tiles share the row equally (two or three). Instant on Stay = code+7 (Instant); on Away =
  code+4 (Maximum); Night has no standard instant sequence, so it is off unless Phase 4 finds one.
- Not ready: the arm tiles dim and an orange bar offers **Bypass & arm** (code pad, then code+600).
- Rarely used settings stay **off the home screen** so they can't be pressed by accident:
  - **Instant** (no entry delay) is a switch on the code pad, shown only when arming; it resets to
    off on every arm.
  - **Chime** is in the Display & audio sheet (and Settings).
- Code pad: replaces the right side; its title says what the code does (arm Stay, bypass 2 zones,
  disarm, cancel arming); four dots; 3x4 keys; Cancel.
- Exit delay: large countdown of the panel's remaining seconds, **Cancel arming** (code pad, then disarm).
- Armed: red shield, a large **Disarm** tile.
- Alarm: the whole screen goes red (see below) with the code pad and no Cancel; after silencing, the
  home card shows the alarm memory.

Vista mapping (keypad path until Phase 4 captures the AUI commands), as `CommandWriter` sends them:
Away = code+2, Stay = code+3, Night-Stay = code+33, Instant (the pad switch) = code+7, disarm/cancel = code+1; with the
panel's quick arm, `#`+key and no code pad (Settings → Security → "Arm without a code", off by default).
The 6270 arms without a code the same way: its arm request (`b El= EC 01 02 01 01 01 01`) carries no
code and the panel logged "Armed STAY by user 0" (quick arm) for it, against user 2 for keypad arms
with a code (Dec 2026 capture). Disarming always needs a code. Silent exit and restart timer only if Phase 4 finds a
panel-supported way; otherwise those controls are hidden.

### Active partition (Security, Zones, Console)
- Every alarm page shows the active partition as a chip beside the page title ("Partition 1 · House",
  names from YAML). Tapping it lists each partition with a status dot and its state (green ready,
  orange not ready / arming, red armed or alarm); picking one switches the page. After 2 minutes
  untouched (Settings: 1, 2 or 5), the screen returns to its home partition's Security page from any
  page, except during an entry delay.
- Commands go to the chosen partition and need a code valid there; Zones shows only that partition's
  zones; Console keys go to it.
- Config sketch: `partitions: [{number: 1, name: House}, {number: 2, name: Workshop}]`; the first is
  home. With one partition the chip is still shown (no arrow), so the page always says which it is.
- Vista: AUI devices are **not dedicated to a partition** the way keypads are (`*190`-`*196`). The AUI
  protocol names the partition in each request (`EI=p` in the zone-name, zone-list and event-log
  queries; `EI=0` = all, as captured), so the screen reads and commands any partition. F8 `5A 03` also
  carries every partition's status. Phase 4 confirms the partition field in the arm/disarm commands.
- Console mode is the exception: its keys are plain F6 replies at the screen's address, so they act
  on whatever partition the panel gives that address (to verify: probably the `*189` value), and
  reaching another needs the keypad GOTO (code + * + partition). Console shows that partition and
  disables the chip until this is verified.
- An alarm on any partition takes over the screen whichever partition is active.

### Alarm, fire, CO, panic (p. 11–14)
- Alarm takeover: full red screen with alarm type and the zone ("Intrusion Alarm · Front Door") on
  the left, code pad on the right ("Enter code to silence"). After disarm, an "alarm cancelled"
  confirmation with **OK**. The panel decides cancel/report; the screen only shows what it says.
- Fire: Temporal-3 tone alternating with voice; CO: Temporal-4. Both shown until silenced and cleared.
- Panic, guarded against accidental presses (Tim, Dec 2026): one **Emergency** button bottom-left
  only opens a sheet; nothing sounds from the footer. The sheet's **Fire / Police / Medical** tiles
  (and Silent if programmed) must each be held **3 s**, with a bar filling; letting go or sliding off
  cancels, a tap does nothing, and the sheet closes itself after 15 s untouched. A touch that wakes
  the screen from sleep is swallowed. Then the red alarm screen → code pad.
  Tim has never used the 6270's panic or fire keys, so how the 6270 sends them and how his panel's
  panic zones (95/96/99 on a Vista-20P) are programmed, including silent or unprogrammed, are both
  unknown until Phase 4.
  Vista mapping: the panel's A/B/C panic keys (keypad codes 0x1C–0x1E) or key pairs, per Phase 4.

### Alerts / troubles (p. 15)
- A red pill bottom-right shows the newest trouble and a count; the keypad beeps until acknowledged.
- Alerts screen: **Active issues** and **Resolved issues**, with **Clear** (code pad).
- Vista sources: F7 CHECK / AC LOSS / LO BAT / comm-failure text, AUI condition codes, F8. Acknowledge =
  code + OFF, as on a Vista keypad. Beeping follows the panel's beep code, never a local timer alone.

### Zones (tile style; manual p. 5, 8, 10 for behaviour)
Mock-up: https://claude.ai/artifact/81ehcys1QiwnkiwwMJAkzW#artboard-Zones
- A 4-column grid of compact tiles (about 240x72 px): type icon (door, window, motion, glass, smoke,
  CO) tinted by state (orange open, yellow trouble, purple bypassed, grey closed), the name, and
  "Zone n · state". Grouped **Needs attention** (open, trouble, bypassed) above **Closed**; the list
  scrolls.
- Filter chips: All / Open / Bypassed / Trouble / Fire & CO, with counts.
- Bypass: a checkbox on each bypassable tile, **Select all open**, then a bar ("2 zones selected ·
  bypassed until the next disarm", **Clear**, **Bypass**) and a code pad over the page. Fire, heat
  and CO zones show a lock instead of a checkbox. While armed the checkboxes are hidden and a note
  says bypass is available only while disarmed.
- Vista: names/types from the AUI zone download. Bypass all faulted = code+600 (`CommandWriter::
  quick_bypass`); per-zone bypass follows the 6270's AUI bypass command once Phase 4 confirms its
  framing (the keypad path is code+6 then the zone, to be verified on the panel). Until then the page
  offers only "bypass all open". Bypasses clear on disarm, which the panel does itself.

### Console (keypad emulation)
Mock-up approved by Tim on 2026-12-13: https://claude.ai/artifact/81ehcys1QiwnkiwwMJAkzW#artboard-Console
- Reached from the Console tile on the Security screen (and the Menu); a **‹ Security** back button.
- Left card: the panel's 2x16 display in a large pixel font, exactly as the F7 frames send it (fault
  cycling, programming mode); **Ready**, **Armed** and **Power** lights below; a "keys sent" strip
  with every digit shown as • so codes never appear; a one-line explanation.
- Right card: the full 4x4 keypad, 1–9, *, 0, # with their function legends (OFF, AWAY, STAY, MAX,
  TEST, BYPASS, INSTANT, CODE, CHIME, READY) and A–D function keys.
- Each press is an F6 key reply at the touchscreen's address (Phase 3); beeps follow the F7 beep
  code. To check on the panel: what A–D do on Tim's panel (often panics) and display update speed in
  programming mode.

### Events (p. 16)
- Code pad, then a list newest-first with date headers and a type icon per entry; a filter menu.
- Vista: the AUI event log (100 entries), filters from the Tuxedo list (All / System / Alarms /
  Troubles / Bypasses / Open-Close), each expected to be an `EJ` category.

### Full mock-up set (Dec 2026)
All on one canvas: https://claude.ai/artifact/81ehcys1QiwnkiwwMJAkzW (one artboard per page, each
interactive). Rules the later mock-ups assume, proposed and not yet confirmed by Tim unless noted:
- **Menu** is a full page of tiles (Security / Home / This touchscreen), not a side drawer.
- **Settings** needs any user code (Tim, Dec 2026), its Security section and **Tools** the **master**
  code, **Events** any code for the partition; the panel
  validates it (Phase 4 capture). Unlocked for 5 minutes or until the page is left; three refusals
  lock the pad for a few seconds. Items set in the YAML show a padlock and can't be changed on screen.
- **Entry delay** takes over every page, wakes the screen at full brightness and counts down with the
  code pad; a refused code says so and clears. When time runs out the alarm page follows.
- **Panel lost**: after a few seconds without bus traffic, a red banner, "Status unknown" with the last
  known state, and arming/disarming/bypass switched off; nothing pressed is queued. On reconnect the
  status is read before anything can be sent. HA is told so it can notify.
- **Start-up** shows its steps; the alarm pages open as soon as the panel answers, HA is optional.
  After 30 s with nothing from the panel it says "No data from the panel" and which wires to check.
- **Partitions** page: one card per partition with status, zones, troubles, arm/disarm (the panel
  checks the code's partition access) and "Show on this screen"; Vista-20P common partition 3 shown
  read-only if used.
- **Alerts** (from the trouble count): Needs attention / Alarm memory / From Home Assistant, a plain
  "what it means / what to do" card, and Silence & clear = code + Off (to confirm in Phase 4).
- **Screensaver**: clock, date, alarm status, home row from HA; the wake touch does nothing else;
  Emergency stays usable; content shifts up to 8 px once a minute.
- **Cameras**: snapshots every 2 s from HA (JPEG, hardware-decoded), not live video; off by default.
- **Tools**: bus diagnostics (digits always •), system test (code + Test, monitoring on test first),
  touch test, sound test, clean screen, restart/update.

### Menu (p. 4)
A side drawer: **Favorites, Devices, Zones, Cameras, Scenes, Events, Settings, Tools**, plus
**Console** (Vista-only, from the Tuxedo).

### Devices, Favorites, Scenes — Home Assistant (tile style, not ProSeries)
The Home Assistant pages follow Home Assistant's own tile-card look rather than the ProSeries lists.
Concept mock-up, approved by Tim on 2026-12-13: https://claude.ai/artifact/81ehcys1QiwnkiwwMJAkzW
- Dark background; rounded tiles on a 4-column grid (about 239×128 px at 1024×600). Each tile has a
  round coloured icon badge (tap = toggle), the name, and its state line. The badge is tinted when the
  entity is on (amber light, green locked, orange open/unlocked, heat/cool colours on the thermostat).
- Each tile has its own inline control: a brightness bar for lights, Lock/Unlock or Open/Close for locks
  and covers, Open/Close for shades. The thermostat is a double-width tile with Heat/Cool/Off chips and a
  ± set-point. Sensors and scenes are short tiles (one tap runs a scene).
- Area chips across the top filter the tiles (Home Assistant areas); Favorites is the same grid.
- Every page keeps the alarm parts: a status chip in the header (tap → Security), the Emergency
  button bottom-left, a bottom bar (Security / Favorites / Devices / Zones / Menu), and a connection dot for HA.
- HA down: tiles turn grey with "Unavailable"; the alarm parts keep working.
- Scenes may also arm (an `arm:` option per scene in the YAML, e.g. Good night → Stay). Tapping one
  opens the code pad; the touchscreen arms the panel itself and the code never goes to Home
  Assistant. The panel arms first and the scene runs only once it has. Not ready (Tim, Dec 2026):
  show the open zones with **Bypass & arm**, as on the Security page; fire/CO zones are never
  bypassed. Favorites (stars on Devices tiles, Edit on Favorites) are stored on the screen.
- LVGL: `obj` tiles with radius, `slider`, `button`, labels, and icons from Material Design Icons
  compiled as an ESPHome font (the set Home Assistant uses).

### Display & audio, screensaver, clean screen (p. 10, 29)
- Pull-down sheet: **Voice** and **Chime** toggles, brightness and volume sliders, **Clean screen**.
  Volume affects voice/chime/alerts only; **alarm sounds are fixed and ignore it**.
- Clean screen: touch off with a 30 s countdown.
- Screensaver after 5 min idle: time, date, security status, optional weather; the Emergency
  button stays available (the wake touch itself is ignored). Any alarm or entry delay wakes the screen.

### LEDs (p. 3)
One **red/green LED** on GPIO3 (green) and GPIO2 (red), lit as the 6270's lights (Tim, Dec 2026): green =
ready to arm; off = not ready (a zone open); red = armed, from the exit delay through an alarm. Troubles
and alarm memory don't change it; the screen shows those. `vista_ts_ui` `status_led:`. A separate
power LED is optional (spare J7 GPIO4).

---

## 3. Architecture

```
┌──────────────────────── CrowPanel P4 ────────────────────────┐
│ highest prio, unpinned            LVGL render + touch        │
│  ecp bus task (copied VistaBus)                               │
│   │ F7/F2/F8 frames                 ▲                         │
│   ▼                                 │ state snapshots         │
│  TouchscreenDevice ── AlarmModel ───┤ (lock-free / mutex)     │
│   ├ KeypadEndpoint  (F6 replies)    │                         │
│   ├ AuiEndpoint     (AUI queries,   │ UI events → commands    │
│   │                  zone cache)    │                         │
│   └ Annunciator     (tones, voice, LEDs, backlight wake)      │
│                                                               │
│  HA bridge (ESPHome API): subscribed entity states → tiles,   │
│  tile taps → homeassistant.action                             │
└───────────────────────────────────────────────────────────────┘
```

### 3.1 Code sharing with esphome-vistaECP-idf
**Changed 2026-12-29:** the bus code is now its own ESP-IDF component, in the `honeywell-ecp-bus` repo, which both
projects pin and download when building; no YAML change for vistaECP-idf users. What follows is how it
was until then.

Decided 2026-12-13: **copy the bus code into this repo and keep the two in step by hand.** No change
to esphome-vistaECP-idf or its users. A separate shared component may come later if it proves worth it
(it would need a YAML migration for users, since ESPHome's `components: [vista_alarm_panel]` filter
hides any other component in that repo).

Done in Phase 1 (from vistaECP-idf `3a14779`): `vista_bus`, `ecp_protocol`, `protocol_base.h`,
`ecp_prot_vista20P.h`, `ecp_prot_vistaSE.h`, `helper_structs.h`, `helper_enums.h`, `helper_funcs`,
`constants.h`, `expander_map.h`. They sit at the top level of `components/vista_touchscreen/`, because
ESPHome compiles only source files directly in a component's folder. The AUI text / Contact ID
formatting will be copied when Phase 2/5 needs it.

Keeping them in step (details in `components/vista_touchscreen/SYNC.md`):
- **Copied byte-for-byte.** The expander, RF and LRR emulation stays in the copy, dormant: it only runs
  when the owner calls `add_emulated_expander()` / `emulate_rfr()` / `emulate_lrr()`, which
  `vista_touchscreen` never does. That keeps a `diff` between the repos down to real fixes.
- No local edits were needed for the P4: the baud switch already takes the P4's shared clock-controller
  lock (`SOC_PERIPH_CLK_CTRL_SHARED`). GPIO ≤ 54, UART 1–4 and the P4 variant are handled in this
  component's own validator.
- Any unavoidable local edit is marked `// vistaTS:` and listed in `SYNC.md`.
- A bus fix in either repo gets applied to the other and logged in `SYNC.md`.

### 3.2 This repo's component: `vista_touchscreen`
- **AlarmModel** — single source of truth for the UI: per-partition arming/ready/condition, zone table
  (number, name, type, faulted/bypassed/alarm/trouble), display lines, beep code, clock, event-log
  cache, bus-connected flag. Built from F7 + AUI + F8, with the same "best source wins" rules as
  vistaECP-idf.
- **KeypadEndpoint** — Console mode and the fallback command path (code + key sequences). It shares
  the device's single bus address with AuiEndpoint; the two are only a code split, and both queue
  their replies through one outgoing slot for that address.
- **AuiEndpoint** — status poll, zone-name download cached in NVS keyed on the config counter,
  fault/bypass lists, event log paging, clock; captured commands only.
- **Annunciator** — maps beep codes to tones; chime/voice clips from flash; alarm volume independent
  of (and never below) the chime volume setting; LEDs; bus-silent indicator (LEDs alternate).
- **UI layer** — see 3.3.
- **Code handling** — user codes entered on screen are used once and discarded: never logged, never
  stored, masked in any debug output.

**As built (Dec 2026), Phase 2/3 groundwork:** `VistaTouchscreen` is the `AlarmBackend`.
- The receive task copies F7 frames into a queue; `loop()` decodes them with `PanelDecoder`
  (`panel_decoder.{h,cpp}`, no ESP-IDF) into the AlarmModel: partition state, Away/Stay/Night/
  Instant, exit and entry countdowns (from the `exit_delay`/`entry_delay` options, since the panel
  doesn't send them; held at 1 s until the panel moves on), alarm with zone, alarm memory, fire,
  zone faults/bypass/check/low battery from the rotating display with a 30 s time-out, zones named
  from the display text when not listed in YAML, AC, panel battery, comm failure, display lines
  and lights, bus diagnostics. The clock comes from the panel over the AUI (below); system time
  only until the first reading, or with transmit off.
- Where the panel sends its F8 zone fault map (record 03, zones 1-80), the map alone opens and closes
  those zones, with no time-out, armed or not. The display rules above take over again when an F8 frame
  is damaged or the bus goes quiet, until the next map, and for a zone the display still names 5 s after
  a map that has it closed.
- `tests/run.sh` replays F7 and F8 frames through the decoder on the desktop. Real frames from
  Phase 2/4 should be added there as they are recorded.
- Commands (`transmit: true`, off by default): code + 1/2/3/33/7/4/6+zones/9/5 as one keypad reply
  at the device's address; Console keys; panic only through `panic_keys` set in YAML. Bypass is
  per zone on this path (code + 6 + zone numbers). "Hit * for faults" is answered automatically.
- **Zone names and the event log over the AUI (Dec 2026, groundwork for Phase 5):** `aui_client.{h,cpp}`
  sends only the read queries a 6270 was seen sending, one at a time, at least 300 ms apart, with
  `transmit: true` and never in program mode. At start it reads the config counter (`k 0B EC=3;Cl`);
  if it differs from the one the cached zone table was read under (flash), it downloads the table
  for each followed partition (`b EI=p;Ca`, then `EC=n;Cl`), and again whenever the panel broadcasts
  a new counter (`l 0B EC=3;El=n`, also re-checked hourly). Wired, expander and wireless zones (input 1, 2, 3)
  become the screens' zones with the panel's names, except zones named in YAML; fire/CO come from the
  panel's zone type (9/16, 14), the rest from the name. Then the event log: the count, the newest
  40 entries, and every minute (or 3 s after an arm, disarm or alarm) the newest entries down to
  the last one known. `event_text.cpp` turns "P1 12/11 08:03PM E401 U002" into "Disarmed · User 2 ·
  E401 · Open/close by user". `tests/test_aui_client` replays captured replies; given the capture
  logs as arguments it decodes all of them (aui-prg: 114 of 114 zone records; aui-re: 148 of 148
  events, 18 different codes).
- **Protected pages on the real panel (Tim, Dec 2026: keep them locked):** until the bus backend can
  have the panel check a code (Phase 4 capture), `can_check_codes()` is false and Events, Settings and
  Tools show "… aren't available yet" with no keypad. No bypass option. Turn it on in
  `vista_touchscreen` together with `check_code()`.
- **Sounds (Dec 2026):** `annunciator.{h,cpp}` (desktop-tested) works out what to sound from the
  model and synthesizes 16 kHz mono for an ESPHome `speaker` (`vista_ts_ui: speaker:`; on the V1.x
  board the NS4168 on I2S 21/22/23, amplifier on GPIO30). On the V1.1 board (checked 16 Dec 2026):
  GPIO30 **low** turns the amplifier on (Elecrow's `bsp_audio.c`), and it hums when idle, so
  `vista_ts_ui: amplifier:` switches it on only while a sound plays; there are **two speakers, one
  per channel**, so the samples go out as stereo with both channels the same; 400 ms are queued
  ahead (less ran dry when a tap rebuilt the page). Alarm tones at 0.9 of full scale, loud enough to
  wake (Tim). Codes 1–3 play that many beeps once per
  frame; 5 and 4 play slow and fast beeps while sent ("Entry and exit delay beeps" can turn them
  off). Burglary: a two-tone warble; fire: temporal-3; CO: temporal-4; all stop when the panel
  silences or clears. **Panic is silent at the screen**: a silent panic must stay silent, and an
  audible one sounds on the panel's siren. Alarm tones play at a fixed level; Volume covers beeps
  and key clicks. Every button clicks ("Key beeps"). The spoken phrases below aren't recorded yet.
- **Spoken announcements (Tim, Dec 2026):** only a short fixed list is spoken; zones are never
  spoken (the number and name show on the screen), so there is no text-to-speech and nothing depends
  on Home Assistant. Settings → Sounds has **Spoken announcements** on/off (default on, saved);
  the door chime stays a tone. Volume applies to it; alarm tones are fixed and sound either way.
  Clips are recorded ahead of time and stored in flash (done Dec 2026: Google Cloud TTS voice
  en-US-Chirp3-HD-Aoede, made by `tools/make_voice.py build`, in `ui/voice/`, 573 KB; `voice:` in
  vista_ts_ui). A phrase pauses the delay beeps; an alarm phrase waits for the end of a tone cycle,
  pauses the tone, and repeats about every 8 s; silencing or clearing cuts it off. Phrases:
  - Arming: "Armed away", "Armed stay", "Armed night", "Armed instant", "Armed max",
    "Exit now", "System disarmed", "Ready to arm", "Not ready".
  - Delays: "Entry delay. Disarm now".
  - Alarms (between the tone bursts): "Fire. Fire", "Carbon monoxide. Leave now",
    "Burglary alarm", "Panic alarm", "Alarm cancelled".
  - Fire/CO silenced: "Sounders silenced".
  - Played by the annunciator (Phase 3), from the same model changes the screens use. Tools →
    Sound test has "Voice: armed" and "Voice: fire".
- **Backlight follows Settings (Dec 2026):** `vista_ts_ui: backlight:` names the display's light.
  Day brightness, night brightness (10 PM–6 AM once the clock is set) and **Screensaver shows: Screen
  off** set it; off after the screensaver time, and a touch wakes it without reaching the page. An
  alarm, a delay or the code pad wakes it at day brightness. Checked in the simulator (off after
  1 min, on with a tap); on the board the light's 70% cap still applies.
- **Weather (Dec 2026):** `vista_ts_ui: weather:` with a `zip_code` (or latitude/longitude), `units` and
  `update_interval`. Fetched straight from Open-Meteo.com, not Home Assistant, so it works with HA
  down. The ZIP code is looked up once at build time (zippopotam.us) and the answer kept in
  `.esphome`; the device sends only the position, rounded to about a mile. The Security page's header
  shows the weather now. The Clock screensaver has a card left of the clock: a large colored picture
  (our own drawings, `weather_icons/*.svg`, converted at build time), the weather now, and the day's
  high, low and chance of rain; with no weather the clock is centered. Hidden during an alarm or entry delay, and once
  it is 3 hours old. The download has its own low-priority task (`weather_client`), and a failure only
  logs a warning. Parsing and wording are in `weather.{h,cpp}`, tested by `tests/run.sh`. Running on
  the board (Dec 2026).
- **Event log without a code (Tim, Dec 2026):** this system's 6270 shows the event log with no
  code; only the CS setup menu asks for the master code. "Events need a code" now defaults to off,
  so Events opens on the real panel today; Settings and Tools wait for the master-code check, which
  the capture now takes from the CS setup menu (steps 15 and 16).
- **First capture session (14 Dec 2026) recorded nothing:** `esphome logs` stopped at once (no
  `secrets.yaml` beside the vistaECP config) and the tool carried on. It now waits for bus packets
  before the first step, stops if the logger exits, and warns after a step with no packets.
- **Capture of 14 Dec 2026 (Phase 4, `captures/2026-12-14`, git-ignored; `tests/replay_capture`
  replays it through the decoder):**
  - Code check (6270): `k 0A 80 EC <4 ASCII digits> F5 EC <typed code, 0x60 + each digit, in order>`.
    The first copy is a code the 6270 sends with every check, not the typed one (a follow-up capture
    with 1234 typed showed it). Reply `"000" 00 "1"` = accepted (master code, CS setup menu), `"???"`
    = refused. **Implemented** (`AuiClient::start_code_check`, `check_code()`): the touchscreen sends
    the code being checked in both places; the code is wiped once the request is built and never
    retried; `can_check_codes()` follows `transmit`. To confirm on the board: the panel accepts that,
    and what a user code's reply looks like (the master reply's shape with other values counts as user;
    `???`, an `FD` error and anything else as refused). 18 Dec 2026, address 2: disarm and the code
    check, the two messages with a code in them, both got `FD "100"`; Arm Stay, with none, worked.
  - **Sign-on (18 Dec 2026):** when it starts, and when programming ends, a 6270 asks for its home
    partition (`k 0D CC`, reply "1") and selects it (`k 0E EC=1`, empty reply). Until this screen did the
    same, the panel left address 2 out of the F7 address mask (`60 00 31 10`); right after, it was in
    (`64 00 31 10`). Sent at start, after lost contact and when programming ends.
    With it, disarm, the code check (user code) and keys (code + 9, chime) all work at address 2. Arming with a
    typed code asks the panel to check it first (`k 0A`), then sends code + 3 or code + 2 as keys, so a
    wrong code is refused at once and the event log shows the user. Arm Stay without a code goes as the
    6270's command (quick arm, logged as user 0).
    The event log needs no code here.
  - Fire alarm screen: a **Silence** button in the middle, only while a fire alarm sounds, sends key
    `1` with no code, as the 6270's does; the pad then says "Enter code to clear".
  - Arm/disarm (6270): `b 03 El= EC 01 02 01 01 01 01` (Stay, no code) and `b 03 88 EC <code> ; El= EC
    01 01 01` (disarm); reply `01 00 01`. Per-zone bypass: `b 32 88 EC <code> ; El= EC "9"`, reply a
    bare ack. Not used yet: the keypad sequences do the same and are proven.
  - Zone lists `b 31 EI=1;EJ=n;EC=1;Cl`: 4 = in alarm, 3 = troubles; 2, 5, 6 were empty.
    Event-log filters (`k 09 EJ=`): 15 system, 1 alarms, 3 troubles, 5 bypasses, 7 open/close, 14 all.
  - Keys from the 6270: fire `0C` (zone 95), panic `0D` (zone 99) – now the touchscreen's defaults
    (medical greyed out); A `1C` = fire 95 and B `1D` = panic 99 on this panel, C `1E` and D `1F`
    unprogrammed. The 6270's Silence button (Tim confirmed) sends key `01` with no code: the fire
    bit drops (sounders off), "FIRE 95" stays, and code + Off twice then clears it.
  - Display/bits: exit delay counts down in the zone byte and "May Exit Now 45" (45 s here) – used,
    and no longer mistaken for zones 1–45; entry shows "DISARM SYSTEM / or alarm occurs" with no
    zone. Burglary: in-alarm until the first code + Off, then "ALARM 09 …" memory alternating with
    "Alarm Canceled" (zone byte CA) – one cancel per alarm. Fire: fire bit while sounding, fire-zone
    bit until cleared, never the in-alarm bit; silenced = fire bit off. Panic 99: in-alarm drops
    after ~8 s, "ALARM 99" stays until code + Off. Code + 5 asks "1=Dial, 0=Walk" (the touchscreen
    answers 0), then "Test In Progress". Bypass then arm: accepted 1.3 s after the bypass.
- **First byte at an AUI address (Dec 2026):** queries are 0x20|addr, then +0x40 per write; keys
  are the same count with bit 5 clear (6270 captures). With bit 5 set the panel echoes the keys and
  ignores them.
- **To confirm in Phase 3:** which keypad's F7 bits to follow; the in-alarm bit during alarm
  memory. `check_code` still answers NO_ANSWER, so Events/Settings/Tools stay closed on the real
  backend until the Phase 4 code-check capture.

### 3.2a FreeRTOS task layout
Same model as vistaECP-idf: dedicated FreeRTOS tasks for everything time-critical, joined by queues
and task notifications; the ESPHome main loop only publishes and renders.

| Task | Priority | Role | Status |
|---|---|---|---|
| `uart_rx_tx_task` (copied `VistaBus`) | `configMAX_PRIORITIES - 1`, unpinned | ECP timing: frame receive, 2400-baud switch, address pulse, F6 replies | Phase 1 |
| `vista_ts_rx` | 10 | Drains `receiveQueue`; decodes F7/F2/F8 into AlarmModel; AUI tick (poll timing, zone-name download, request timeouts), like vistaECP's `pRQtask` | Phase 1 (counts only) → Phase 2/5 |
| `vista_ts_annunciator` | ~8 | Beep/tone cadence from the F7 beep code, chime/voice sequencing, LED blink patterns. Own task so tones keep time while LVGL is busy | Phase 3 |
| ESPHome main loop | 1 | LVGL rendering and touch, HA API, publishing. Woken by the tasks when state changes (vistaECP's `LoopPublisher` pattern) | Phase 6 |
| ESPHome `speaker` / audio tasks | ESPHome's own | I2S output for tones and clips | Phase 3/8 |

Rules carried over from vistaECP-idf:
- AlarmModel is written by `vista_ts_rx` only and read through a mutex-protected snapshot (or
  atomics for single flags); the UI never touches bus state directly.
- UI actions reach the bus through `VistaBus::write()` / `writedirect()` (its `sendQueue`), never by
  calling into the bus task.
- All tasks are suspended around OTA flash writes (`OTAGuard`, done in Phase 1).
- Measure before moving anything between cores or changing priorities, as with the bus task.

### 3.3 UI technology
Recommendation: **ESPHome `lvgl:` for display/touch/page plumbing, with the 6270 screens built in C++**
by the component (alarm screens are logic-heavy and must work with no HA), and **HA pages generated
from a YAML entity list** by the component's Python codegen. ESPHome-YAML-only would get unwieldy for
~15 alarm screens; pure ESP-IDF LVGL would lose ESPHome's API, OTA and HA integration.

**As built (Dec 2026):**
- `components/vista_ts_ui/`: the alarm screens (Security, Zones, Console, header, bottom bar, code
  pads, partition menu) in C++ on LVGL 9, plus `alarm_model.h`: the platform-neutral model and the
  `AlarmBackend` interface (arm, disarm, bypass, console key, panic). No ESP-IDF dependency.
- `components/vista_ts_sim/`: a pretend panel implementing `AlarmBackend`. On the desktop it drives
  the simulator; on the P4 it is a bring-up stand-in with "Demo" in the header. Phase 2 makes
  vista_touchscreen the backend and drops it from the device config.
- `ui/fonts.yaml`: Roboto, VT323 and Material Design Icons glyphs, shared by device and simulator.
- `sim/`: the same screens on the desktop with ESPHome's host platform and SDL display.
  `vista-ts-sim.yaml` opens a window (mouse = touch); `vista-ts-shots.yaml` runs headless, taps
  through a script and saves a screenshot of every state (no display needed, usable in CI).
- `components/vista_ts_ui/pages_more.cpp`: the pages behind Menu (Partitions, Events, Alerts,
  Settings, Tools) and the screen-wide layers: entry-delay takeover, panel start-up and lost
  contact, screensaver, clean screen, and a code pad for one-off actions. `ui_common.h` holds the
  palette, icons and layout shared by both page files.
- Code gate as proposed in "Full mock-up set": Events need any user code, Settings and Tools the
  master code. `AlarmBackend::check_code()` asks the panel; the screen remembers only the answer
  (master or user) for 5 minutes, never the code. Three refusals lock the gate for 60 s. Both rules
  can be switched off in Settings → Security. How a 6270 asks the panel is a Phase 4 capture.
- The model gained: `ENTRY_DELAY` with a countdown and entry zone, AC loss, communication failure,
  panel battery, the event log, bus statistics, chime and test mode, and a refused-code counter.
  Clear on Alerts sends code + Off and is offered only while the partition is disarmed.
- The simulator: 1234 is the master code, 0000 a wrong code, any other 4 digits a user code; new
  scenarios `entry` and `alerts`; `set_panel_connected(false)` for lost contact.
- Settings and Favorites are saved to flash (ESPHome preferences) 5 s after the last change, so a
  run of taps is one write; favorites are kept as entity-id hashes, and ids no longer in the YAML
  drop out. `save_settings: false` turns it off (the screenshot run does, to stay repeatable).
- Fire and CO alarms take two code entries, as on the panel: the first silences ("Sounders ·
  Silenced", pad says "Enter code again to clear"), the second clears. The alarm card says what to do
  first (get out / fresh air, then call 911). A burglary or panic alarm is "silence and disarm" in
  one. When the panel reports an alarm cancelled by a disarm, an "Alarm cancelled" sheet says the
  monitoring company may still call (OK, or gone after a minute). Simulator scenarios `fire` and `co`.
  On the bus, silenced = fire bits still set with the in-alarm bit off, and a cancel = display text
  containing CANCEL: both to be confirmed by the Phase 4 alarm captures.
- **Screenshot check:** `tools/shots_compare.py check` runs the 67 shots with the simulator's clock
  fixed at 9:41 PM (`fixed_time`) and compares them pixel by pixel with `sim/shots/`; two runs
  of the same code match exactly. A changed screen gets a `.diff.png` with the changed pixels in
  magenta. After a deliberate change, `--update` makes the new shots the reference (commit them
  with the change). `tests/run.sh` covers the decoder and the HA state parsing.
- `components/vista_ts_ui/pages_ha.cpp` and `ha_model.h`: Favorites, Devices, Scenes and Cameras.
  **Only what `vista_ts_ui: home_assistant:` lists is shown** (Tim, Dec 2026): `entities` (light,
  switch, input_boolean, fan, lock, cover, climate, sensor, binary_sensor, scene, script; each with
  name, area, optional icon, and `arm:` for scenes), `favorites` (the starting set; changed on the
  screen), and `cameras` (with the entities shown beside each picture). The screen never asks Home
  Assistant for everything. `HaBackend` is the interface; the simulator implements it for exactly
  the listed entities, and Phase 7 adds the real one over the native API.
- Unlocking a lock takes a second tap. Arming scenes: code pad, the panel arms, then the scene runs;
  not ready shows the open zones and Bypass & arm (fire/CO never bypassed). The bypass and the arm
  are sent back to back; Phase 4 must check how long the panel needs between them.
- Camera pictures are stand-in drawings until Phase 7 fetches JPEG snapshots from Home Assistant.

Performance targets: touch feedback <50 ms, page change <100 ms (P4 PPA/2D helps), bus task never
delayed by rendering. The bus task runs at the highest priority and is **deliberately not pinned**:
`vista_bus.cpp` records that pinning it away from the core where the UART ISR was installed made frame
corruption much worse. LVGL runs below it; ISRs are in IRAM. Re-measure the 2400-baud switch latency
on the P4 (budget ~208 µs; S3 measured ~23 µs), and the checksum-failure rate with LVGL busy.

### 3.4 Home Assistant entities (Tuxedo "Automation" and "Scenes")
```yaml
vista_touchscreen:
  ha_pages:
    - name: Lights
      entities:
        - { entity: light.kitchen,     type: light }      # on/off + brightness slider
        - { entity: switch.porch,      type: switch }
        - { entity: lock.front_door,   type: lock }       # confirm before unlock
        - { entity: cover.garage_door, type: cover }
        - { entity: climate.downstairs,type: climate }
        - { entity: scene.goodnight,   type: scene }
        - { entity: sensor.outdoor_temp, type: sensor }    # read-only tile
```
- State via ESPHome API subscriptions (`homeassistant` import); actions via `homeassistant.action`
  (requires "Allow the device to perform Home Assistant actions" on the device in HA).
- When the API is disconnected, HA tiles grey out with "Home Assistant unavailable"; alarm screens
  are unaffected.
- **As built (Dec 2026):** the `vista_ts_ha` component is the real `HaBackend`. It watches only
  the entities listed under `vista_ts_ui: home_assistant:` (state plus brightness, cover position,
  climate set point and indoor temperature, sensor unit) and sends Home Assistant actions (toggle,
  `light.turn_on` with `brightness_pct`, `cover.set_cover_position`, lock/unlock, open/close,
  `climate.set_hvac_mode`/`set_temperature`, `scene`/`script.turn_on`). Lights, switches and climate
  change on screen at once, and go back with "No response" if HA reports nothing within 5 s (as when
  "Allow the device to perform Home Assistant actions" is off); locks and covers change only when HA
  reports the new state, so a jammed lock never looks locked. A scene's last run comes from its state (a timestamp). "Connected" means HA
  itself is subscribed, not any API client. Parsing is in `ha_state.{h,cpp}` and tested by
  `tests/run.sh`. Camera pictures are not fetched yet: a camera tile says "No picture yet" (the
  stand-in pictures are the simulator's only).
- The touchscreen does **not** republish alarm state to HA (the panel-side ESP32 already does — avoid
  two sources). It exposes only its own entities: backlight, volume, screen on/off, bus-connected,
  restart button, firmware/C6 update.

### 3.5 Wireless remote screens (later, Dec 2026 idea)

Extra screens with no bus wiring, anywhere with power and Wi-Fi. They go through the wired vistaTS,
which acts as the hub, and share its AUI address.

- **The link carries the alarm model and commands, not ECP frames.** The panel matches AUI replies
  by target address only, so two devices sending raw requests at one address would collide on
  replies and sequence numbers. The hub stays the only device on the bus: it reads the zone table,
  event log and config counter once, as now, and the remotes get them from it. No extra bus
  traffic per screen, no AUI address used per remote, and nothing changes in vistaECP-idf.
- **The split is `AlarmBackend`** (`alarm_model.h`). A remote runs the same `vista_ts_ui` with a
  `RemoteBackend`: `model()` returns a mirrored `AlarmModel`, and each method (arm, disarm, bypass,
  console_key, panic, check_code, chime, ...) becomes a request to the hub. The hub runs it on its
  own `VistaTouchscreen`. A remote has no bus code, no level shifter and no AUI client.
- **Transport: TCP on the LAN.** ESP-NOW was considered and rejected: it has to share the access
  point's channel and breaks during reconnect scans, and the only thing it gains is working with the
  router down. TCP delivers reliably and in order, so a full snapshot when a remote connects and
  small updates after it (`model.version` says when) need no chunking or resending.
  Encryption uses a pre-shared key in YAML, like `api: encryption: key`: TLS-PSK on mbedTLS, or the
  Noise setup the API already builds, if it can be reused. Remotes find the hub by hostname in YAML
  (`hub: vista-ts-kitchen.local`, mDNS).
- **The hub's server runs in its own FreeRTOS task**, alongside the bus tasks, and only ever reads a
  copy of the model. A slow or stuck remote must never hold up the bus or the hub's own screen.
- **Commands have ids and acks.** A remote shows "Sent", then the panel's confirmation, or
  "Failed". A command resent after a reconnect never runs twice. Replays are rejected.
- **One console at a time.** Console keys go to the panel at the one address, so two people typing
  at once would mix their keys. One screen holds the console, and the others show "In use on
  <name>" until it's released or times out.
- **Code checks are queued.** `AuiClient` runs one check at a time. The hub queues them and sends
  each answer only to the screen that asked. Codes travel encrypted and are wiped after use, and are
  never logged, as now.
- **One partition per screen.** Keys at the hub's address go to that address's partition. Remotes
  can display every partition, since the panel's F7s for all of them are visible, but command only
  the hub's.
- **Offline behaviour.** A remote depends on the router and the hub. Alarm functions still survive
  through the wired screen and the panel's keypads, which is what section 1 requires. When the hub
  stops sending heartbeats, the remote shows "Hub offline", marks its data stale, and disables
  arming and disarming. It never shows old state as current. A hub reboot or OTA takes every remote
  offline with it.

### 3.6 Spoken zone names (on hold, Tim, Dec 2026)

A voice chime that says the zone's name ("Front door"), as the Tuxedo's does. Possible later, not
planned yet.

- **Vista zone names are built from a fixed list of 197 words** (FRONT, DOOR, GARAGE, ...), plus
  the installer's custom words. The Tuxedo stores one recording per word and joins them. The list
  is in heidrickla/tuxedo-touch-firmware (`tuxedo_zone_tables.json`); only the list would be
  used, with recordings made the same way as `ui/voice/` (`tools/make_voice.py`).
- **Space.** Each app slot is 7.75 MB and the firmware about 3.55 MB; both slots plus NVS fill the
  16 MB flash, so the clips have to go in the firmware. All 197 words as the current clips are
  stored (16 kHz, 16-bit) come to about 3.5 MB: too much. Compressed with IMA ADPCM (4:1, a small
  decoder) they come to about 0.9 MB. Or a YAML list of only the words this panel's zone names use
  (around 40 words, about 0.7 MB before compressing), rebuilt when zones are renamed.
- **Sound.** Words joined one by one sound choppy, like Honeywell's voice modules. A recorded
  phrase per zone sounds better but needs a rebuild whenever a zone name changes.
- **Custom words** aren't in the list: those zones get the plain chime tone.

---

## 4. Phases

Each phase ends with something testable on real hardware.

**Phase 0 — Board bring-up (no bus).** Confirm revision; flash ESPHome esp-hosted on the C6; display,
GT911 touch, backlight PWM, speaker tone, Wi-Fi/API/OTA, `update: esp32_hosted`. Measure 5 V current
at idle / dimmed / full brightness / loud tone.
*Exit:* stable 24 h soak, OTA works, current numbers recorded.

**Phase 1 — Bus code copy.** Copy the bus files verbatim from vistaECP-idf into
`components/vista_touchscreen/`, start `SYNC.md`, add the P4-aware validator and a listen-only
component that counts received frames. No change to vistaECP-idf.
*Exit:* touchscreen build compiles; on the board, the bus task starts and the 30 s frame summary shows
F7/F2/F6 traffic with few checksum failures (nothing transmitted).

**Phase 2 — Passive listener.** Wire the interface to IO49/IO50 and LEDs to GPIO2/3. Receive only:
decode F7, F2 broadcasts, F8; show a debug page (display lines, lights, beep code, zone map) and drive
the LEDs. No transmissions. *Exit:* screen and LEDs track the real 6270 through arm/disarm and a fault.

**Phase 3 — Keypad endpoint (Console mode).** Enable address 2 in `*189`; send F6
key replies; Console page mirroring the 2×16 display; beeps from the F7 code; arm/disarm via
code + key. *Exit:* full arm/disarm and chime from the touchscreen; entry/exit beeps play.

**Phase 4 — Capture campaign (with the remaining 6270, vistaECP-idf `debug_log` on).** Capture, one
action at a time: arm Stay / Away / Night / Instant, disarm, chime toggle, bypass + unbypass, each
event-log filter, each zone-list category (find EJ 3/4/6), panic and fire keys on the 6270 (account on test with the monitoring company first; also read
the panel's programming for panic zones 95/96/99), an
AC-loss test, and burglary + fire alarms for the higher beep codes. Also the code check the 6270 does
before privileged screens (event log, settings): the request carrying the code, and the panel's
accept/refuse reply and what it says about the user's authority (user vs master vs installer), with
one good and one wrong code. The touchscreen gates Events and Settings on that reply, so it never
needs to know a code. Never enter the real code in a
capture you keep. *Exit:* updated protocol notes; list of commands safe to send.
The session is scripted: `docs/CAPTURE.md` (preparation, temporary code, central station on test)
and `tools/capture.py` (step prompts, codes masked before anything is saved, notes per step).

**Phase 5 — AUI endpoint.** AUI traffic on the same address. Status poll, zone-name download
with NVS cache, fault/bypass lists, event log, clock. Then captured commands (disarm, bypass, arming)
replace the keypad fallback one at a time. *Exit:* panel shows no trouble for the AUI; zone names and
event log match the 6270.

**Phase 6 — Security screens (ProSeries structure, 6270 functions).** Layout from 2a: Security home (status, clock, big Arm/Disarm), Menu, Security (Away/Stay/Night/Instant
with exit countdown), code pad, Zones (live list with names and states), Bypass, Event log, Alarm and
Fire full-screen takeovers with zone names, Trouble/Check, Panic, Chime, Console, Setup (brightness,
volume, screen clean, idle timeout, night blanking). Local feedback on tap ("Arming…") before the panel
confirms. *Exit:* every 6270 function you use day to day works from the new screen.

**Phase 7 — Automation and Scenes (Home Assistant).** Codegen for `ha_pages`, tile types above,
scene/script buttons, unavailable state, confirmation for locks/garage. *Exit:* control of the chosen entities; graceful behaviour with HA down.

**Phase 8 — Voice and polish.** Pre-recorded status phrases in flash (spoken zone names and the
voice chime, "Front door open", are on hold: 3.6); screensaver/dimming; watchdogs (task WDT, bus-silent alarm on screen);
power re-measurement during a test alarm; 3D-printed case with speaker back-chamber, LED light pipes,
reset plunger. *Exit:* install in place of the 6270.

**Phase 9 — Wireless remote screens (3.5).** On the desktop first: a hub backed by `vista_ts_sim`
serving a remote over localhost. Then, in order: model sync with no commands, so a remote only
shows state; commands with ids and acks; console sharing; queued code checks; encryption and
pairing; heartbeat and "Hub offline". Then on hardware: the wired screen as hub, a second board as
remote. *Exit:* a remote arms and disarms through the hub, shows the same zones and events, and
goes offline cleanly when the hub reboots or the router is down.

---

## 5. Risks and how they're handled

| Risk | Mitigation |
|---|---|
| ESPHome P4 support is young (`mipi_dsi`, `esp32_hosted`, IDF 6) | Phase 0 first; pin ESPHome version; Elecrow's example as baseline |
| C6 firmware mismatch breaks Wi-Fi | One-time pad flash; keep the esp32_hosted image in step with ESPHome; device works without Wi-Fi |
| Unknown AUI commands | Capture phase; keypad fallback; never send uncaptured writes |
| Panel rejects the new AUI, or reports trouble for address 2 while the dev board is unplugged | Watch keypads and the CID/LRR log after enabling address 2 and while the board is off; if supervision trouble appears, disable entry 2 in `*189` whenever the board is off the bus |
| Bus timing under LVGL load | Pinned high-priority bus task; measure 2400-baud switch on P4 |
| Power budget during alarm | Firmware caps; measure in Phase 0 and Phase 8 |
| Codes in logs | Mask in all logging; never persist |
| Remote screens (3.5) let the LAN arm or disarm the panel | Pre-shared key with mutual authentication, replay protection, command ids; codes encrypted and never logged; remotes show "Hub offline" rather than stale state |
| Not UL-listed | Accepted for residential use; keep the remaining 6270 |
| Honeywell / Resideo intellectual property | Tuxedo and 6270 are functional references only. Use original icons, artwork, colors and wording; never copy screenshots, graphics or manual text. Use no Honeywell/Resideo/Tuxedo names or logos on the device, its UI, or a product name; describe it only as "compatible with Vista panels". Distribute no Honeywell firmware or documents. Personal use, not sold |

---

## 5a. To investigate: glitches on Yellow while we send (Tim, Dec 2026)

Tim finds this concerning; the cause is not known. `dispatch_f6()` works around it and doesn't remove it.

**Final BJT board (20 Dec 2026): none.** `dispatch_f6()` now counts them (`SendStats`, logged with the 30 s
summary). 46 sends, 1119 bytes: 0 stray events or bytes during the sends, 0 bytes between the send and the
echo, and the panel echoed every send. The temporary board gave about two events per byte. So they came with
the temporary board or its wiring; which part of it was never isolated. One event is already queued before
each send, so it isn't caused by sending. The software fix and the counter stay in.

**Seen (18 Dec 2026, temporary non-isolated 4N35 board, 33k/10k divider on IO49, 180 ohm and 4N35 on
IO50, USB power):** while the screen drives Green, IO49 picks up about two events per byte sent, read as
stray 00, 80, FE or C0 bytes. The last one ends up to 2 ms after the send; the panel's echo follows at
about 6.4 ms. Receiving while not sending was clean: no checksum failures in 90 s.

**vistaECP doesn't see them (18 Dec 2026, Tim's observation, then a 7-minute log):** it takes the first byte
on Yellow after a touchscreen's reply, and that was the panel's echo all 7 times address 2 sent (and 64 of 64
for each 6270), with no unknown bytes or checksum failures. So they are most likely local to this screen: the
temporary board, its wiring or ground, or IO49. Not proof: a small sample, and vistaECP's input may pass
over very short pulses. Check 2 would settle it.

**Not old buffered traffic (checked against the 18 Dec trace):** events received during a send followed its
length (33 for 20 bytes, 43 mostly for 25, 45 mostly for 26). After the driver's buffer and event queue
were both emptied, another stray still came 0.3-1.9 ms later in 18 of 23 sends, then the echo at 6.4 ms.
The last stray tends to repeat with the bytes sent. Not recorded: how many events were already queued
before each send. A plain upside-down copy of our own transmission doesn't predict the values
(simulated), so the mechanism is still open.

**Bench test, no panel:** Green and Yellow off the panel, send a fixed pattern on IO50 and record IO49. Strays
then can only come from the board, its wiring or the ESP32.

**Open question that matters most:** are the glitches only at IO49, or on the bus's Yellow wire too,
where other keypads and the 6270s would see them?

**Possible causes, none tested:**
- Coupling from Green to Yellow: wires side by side, IO49 and IO50 adjacent on J7, and a divider with
  about 7.7k source impedance and no capacitor, so IO49 is easy to disturb.
- Ground shift: the 4N35 drive, the bus current and USB power share a thin or long ground wire.
- The panel itself: Yellow moves when Green is driven. Then every device would see it.
- Yellow idles at the UART's break level, so even a very short pulse reads as a byte. This would explain
  why small glitches show up at all, not where they come from.

**Checks, in order:**
1. `raw_dump` (receive only) while a 6270 sends: stray bytes then mean the bus or the panel, not our
   transmitter.
2. Scope on Yellow at the panel terminal and on IO49 together, triggered by IO50, while the screen sends.
   Note width, height and whether they line up with Green's edges. Also the ground at the board against
   the panel's.
3. One change at a time, counting strays per byte sent (a counter in `dispatch_f6()` would show it):
   Green and Yellow wires apart; a shorter, heavier ground; 1 nF from IO49 to ground (about 8 us with the
   divider, against 208 us per bit at 4800 baud).
4. The same count on the final BJT level shifter, before it goes into service.

**Done when** the cause is known, or the final board shows none. Keep the software fix either way.

## 6. Open questions for Tim

1. ~~Address~~ Decided: develop on address 2; at the swap, choose between keeping 2 or moving to 5/6.
2. ~~Shared bus library~~ Decided 2026-12-29: a shared component in its own repo, `honeywell-ecp-bus` (see 3.1).
3. UI approach in 3.3 (ESPHome `lvgl:` + C++ alarm screens + generated HA pages) — agree?
4. Which 6270 features do you actually use (messages/voice, panic, multiple partitions, user-code
   management, automation outputs)? Anything to drop?
5. Which HA entities / page groupings do you want first?
6. Board revision: **V1.1** ("ESP32-P4-Advance HMI Display 7.0 V1.1", Dec 2026). So pre-v3 P4 silicon
   (`engineering_sample: true`; the build is checked), NS4168 amplifier and one microphone, no RTC.
   First boot (16 Dec 2026): chip revision v1.3, 16 MB flash. SDIO D0–D3 must be on **17–14** (Elecrow's
   "version 1.1" note): with 14–17 the setup blocked waiting for the C6 and the task watchdog reset
   the board every 12 s. The C6 came with esp-hosted 2.12.3 ("major version mismatch" against the
   host's 3.1.0); `update: esp32_hosted` (embedded 3.1.0 image, installed at boot when newer) updated
   it over SDIO in 6 s, and the mismatch is gone. The display and backlight dimming on GPIO31 work
   (Tim). Still to check: the backlight off for "Screen off" and the touch test; the backlight on GPIO31 (the backlight circuit changed in V1.2, where PWM dimming was reportedly
   fixed).
