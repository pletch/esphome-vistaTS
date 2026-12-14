# Capture day (Phase 4)

One sitting with the remaining 6270, a keypad and vistaECP-idf logging everything. Each action is
recorded on its own so its packets can be picked out. Afterwards the touchscreen can send the
6270's own commands (per-zone bypass, the code check for Events and Settings) instead of guessing.

## What matters most

If time runs short, these are the steps the touchscreen is waiting on:

- **15 and 16, the code check** (the CS setup menu with the master code, then a wrong one). Until
  these are captured, Settings and Tools stay locked on the real panel. (This system's 6270 shows
  the event log without a code.)
- **12, per-zone bypass from the 6270.** Without it the touchscreen can only bypass by keypad keys.
- **11, arming from the 6270.** The 6270's own arm and disarm commands, with the partition field.
- **19 and 22, alarms.** How a cancel and a silenced fire alarm look on the bus.

## Before you start

1. **A temporary user code.** Make one for the day: master code + **8** + a free user number (two
   digits) + the new 4-digit code. Use it for everything except the one optional master-code step.
   Delete it at the end: master code + **8** + the user number + **#** + **0**.
2. **Central station.** Call and put the account **on test** before the alarm, panic and test-mode
   steps (they're near the end, and marked). Take it off test when you finish.
3. **vistaECP-idf logging.** In the config you actually flash the device from (the ESPHome
   dashboard's copy, if that's where it's built), set `debug_logging: "true"` and flash it. Keep
   `vista-aui-poll: INFO` so the routine polls stay out. Switch `debug_logging` back off afterwards.
4. **A config the tool can read.** `--config` must point at a YAML that loads on this machine, with
   its `secrets.yaml` beside it (the repo's `vista-ecp-idf.yaml` has none). Check first with
   `esphome logs <that yaml>`: bus lines like `(PANEL-->KPD) ... F7 ...` should scroll every few
   seconds. The tool also checks this and stops before the first step if none arrive.
5. **Nothing else sending codes.** Pause any Home Assistant automation that arms or disarms through
   vistaECP. If one might run, also give its code to the capture tool so it gets masked.

## Running it

```
cd ~/Esphome/esphome-vistaTS
tools/capture.py run --config ~/Esphome/esphome-vistaECP-idf/vista-ecp-idf.yaml
```

- **Codes first.** The tool asks for every code you'll type today (the temporary one, and the master
  code if you'll do that step), then an empty line. They stay in memory and are never saved.
- **Then each step.** Enter to start, do the action, Enter when it's finished. `s` skips a step and
  `q` stops.
- **Results.** It writes `captures/<date>/capture.log` and `notes.md` after every step. The folder is
  git-ignored; read the notes before sharing them.

The steps are below; `tools/capture.py list` prints the same list. Steps marked optional can be
skipped without holding anything up.

## Afterwards

- Delete the temporary user code, take the account off test, and turn `debug_logging` off.
- Run `tools/capture.py notes captures/<date>/capture.log` if you want the notes again.

## Why the codes are masked the way they are

The debug log prints every byte a keypad or touchscreen sends. That includes the code: as raw
digits in key packets, as ASCII digits in the 6270's commands, and in plain text on the decoded
`AUI n keys:` lines. The tool looks for each code's digits in order, within a packet or across
several, in each of those forms, and replaces them with `••`. The keys typed after the code (3 for
Stay, 1 for Off) stay visible.

The whole log is kept in memory and written to disk, masked, only at the end of each step. A temporary
code is still the real safeguard: masking can only catch what it recognises.

## The steps

 0. **Idle baseline** — Nowhere
    - Do: Touch nothing for 60 seconds.
    - Learns: The traffic that is always there, so later steps show only what is new.
 1. **Arm Stay from a keypad** — 6150/6160 keypad or the 6270 Console
    - Do: Code + 3. Wait for the exit delay to start, then go to the next step.
    - Learns: Stay arming and the exit delay as the panel reports them.
 2. **Disarm from a keypad** — Keypad
    - Do: Code + 1 (Off).
    - Learns: Disarm, and what clears.
 3. **Arm Away, then disarm** — Keypad
    - Do: Code + 2. Wait 10 s. Code + 1.
    - Learns: Away arming and its exit delay.
 4. **Arm Night-Stay, then disarm** (optional) — Keypad
    - Do: Code + 3 + 3. Wait 10 s. Code + 1.
    - Learns: Whether the 20P reports Night differently from Stay.
 5. **Arm Instant and Maximum** — Keypad
    - Do: Code + 7. Wait 10 s. Code + 1. Then code + 4. Wait 10 s. Code + 1.
    - Learns: Instant (Stay, no entry delay) and Maximum (Away, no entry delay).
 6. **Chime on and off** — Keypad
    - Do: Code + 9. Wait 5 s. Code + 9.
    - Learns: How chime shows on the bus.
 7. **Bypass one zone, then disarm** — Keypad
    - Do: Open nothing. Code + 6 + a two-digit zone (e.g. 13). Wait 5 s. Code + 1 (clears it).
    - Learns: The bypass command and how bypassed zones are reported.
 8. **Quick bypass, then disarm** (optional) — Keypad
    - Do: Open a window. Code + 6 + #. Wait 5 s. Close the window. Code + 1.
    - Learns: Quick bypass of every open zone.
 9. **Bypass then arm at once** — Keypad
    - Do: Open a window. Code + 6 + #, then straight away code + 3. Wait 10 s. Close it. Code + 1.
    - Learns: How soon the panel accepts an arm after a bypass (Scenes: Bypass & arm).
10. **Entry delay, disarmed in time** — Keypad, then the entry door
    - Do: Code + 2 (Away). After the exit delay ends, open and close the front door. Disarm with code + 1 within the entry delay.
    - Learns: The entry-delay condition and countdown (the touchscreen's Disarm now screen).
11. **Arm and disarm from the 6270's Security screen** — 6270
    - Do: Arm Stay with the code from its screen. Wait 10 s. Disarm from its screen.
    - Learns: The 6270's arm and disarm commands, including the partition field.
12. **Bypass one zone from the 6270's Zones list** — 6270
    - Do: Zones, pick one closed zone, Bypass, code. Then disarm from the 6270.
    - Learns: The per-zone bypass command (the touchscreen can't do per-zone bypass without it).
13. **Open the Event log** — 6270
    - Do: Open the event log (this system asks for no code), wait 5 s, then leave.
    - Learns: The queries a 6270 sends to show the log, for comparison with the touchscreen's.
14. **Step through every Event log filter** — 6270
    - Do: Open the log again and pick each filter in turn (All, Alarms, Troubles, Bypass, Open/Close, ...). Wait 3 s on each.
    - Learns: The EJ number of each category.
15. **Open the CS setup menu with the master code** — 6270
    - Do: Open the CS setup menu, enter the master code, wait until it opens, then leave.
    - Learns: The code check: the request carrying the code and the panel's accept reply.
    - ⚠ Type the master code; give it to the tool at the start so it is masked.
16. **Open the CS setup menu with a wrong code** — 6270
    - Do: Open the CS setup menu again and enter a wrong code (e.g. 0000), then leave.
    - Learns: The panel's refuse reply to the code check.
17. **Step through the 6270's zone-list views** — 6270
    - Do: Zones: show each list it offers (faulted, bypassed, all, ...). Wait 3 s on each.
    - Learns: The EJ zone-list numbers not yet known (3, 4, 6).
18. **Hold A, B, C and D on the 6270 Console** (optional) — 6270 Console
    - Do: Skip for now: these are the panic keys on most installs. Only with the account on test.
    - Learns: The A-D key codes.
    - ⚠ Central station: account on test first.
19. **Burglary alarm, then silence and clear** — Keypad, then a door
    - Do: Call the central station: account on test. Code + 2. After the exit delay, open the front door and wait past the entry delay. Let it sound 10 s. Code + 1 to silence. Then code + 1 again to clear the memory.
    - Learns: Alarm condition, beep codes, alarm memory, and that code + Off clears it.
    - ⚠ Central station: account on test first. The siren will sound.
20. **AC power lost and restored** — Panel transformer
    - Do: Unplug the panel's transformer for 2 minutes, then plug it back in.
    - Learns: The AC-loss trouble and its clearing.
21. **Test mode (walk test)** (optional) — Keypad
    - Do: Call the central station first. Code + 5. Open and close one door. Code + 1.
    - Learns: Test mode on the bus (Tools → System test).
    - ⚠ Central station: account on test first.
22. **Fire alarm from the 6270, silenced then cleared** — 6270
    - Do: Only with the account on test. Press the 6270's fire key. Let it sound 10 s. Code + 1 (silences). Wait 20 s, then code + 1 again (clears). Note what the keypad shows after each.
    - Learns: Fire's two code entries on the bus: what 'silenced' looks like (the touchscreen assumes the fire bits stay with the alarm bit off) and what the second entry clears.
    - ⚠ Central station: account on test first. Sounds the siren.
23. **Panic key on the 6270** (optional) — 6270
    - Do: Only with the account on test. Press the 6270's panic key, then cancel with code + 1.
    - Learns: Which zone (95/96/99) the key raises and what the bus carries.
    - ⚠ Central station: account on test first. Sounds the siren.
