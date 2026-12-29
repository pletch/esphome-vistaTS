# esphome-vistaTS

A wall touchscreen for Honeywell Vista-20P alarm panels, built on ESPHome and LVGL. It runs on an
Elecrow CrowPanel Advanced 7" (ESP32-P4, 1024×600) and joins the panel's ECP keypad bus the way
a touchscreen keypad does.

- Arming, disarming, zones, bypass, the event log, the panel's console and emergency keys, over
  the bus. These keep working with Wi-Fi or Home Assistant down.
- Keypad sounds and spoken announcements from the screen's own speaker.
- Optional Home Assistant pages: lights, locks, scenes and cameras.
- Optional weather for your ZIP code in the header and on the screensaver, from
  [Open-Meteo.com](https://open-meteo.com/) over the internet.
- A desktop simulator (`sim/`) and desktop tests (`tests/`).

`PLAN.md` has the design and the status of each part. The bus interface board is in
`hardware/level-shifter/`.

Not affiliated with Honeywell or Resideo. Their names appear only to say which panels this works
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
