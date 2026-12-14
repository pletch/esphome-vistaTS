# Project handoff: isolated Honeywell Vista ECP interface + CC1101 + T-ETH-Lite S3

Paste this file into a new Claude conversation to continue. It summarises the design, the decisions and
their reasons, the calculations, the files produced, and what is still open.

## 1. Goal

Connect a Honeywell Vista-20P alarm panel's 4-wire ECP keypad bus to an ESP32-S3 with:

- **Galvanic isolation** between the alarm bus and the ESP32 side. The user powers the ESP32 separately, uses
  wired Ethernet, and wants surges on alarm wiring kept off the network.
- A **CC1101 receiver at 345 MHz** for Honeywell 5800-series wireless sensors, using the user's own dipole antenna (SMA).
- **USB-C** for 5 V power and native-USB programming of the ESP32-S3.
- Everything on **one board**: the T-ETH-Lite S3 plugs in through female headers, and the RJ45, SMA and USB-C all sit at board edges.

ECP bus wiring: Yellow = data from panel, Red = +12 V (up to ~13.8-14.5 V while charging),
Black = ground (GND_B), Green = data to panel. 4800 baud (about 208 us per bit).

## 2. History of the design

1. **User's original board (non-isolated BJT):** Black tied directly to ESP32 GND, so not isolated.
2. **Optocoupler board (aselle design, 4N35 + 2N3904, Wemos D1 mini):** isolated, and the user's
   current working board. A later variant added a series resistor and TVS diodes (the "third option").
3. **ISO7731F digital-isolator design (Rev 2, from the user's PDF):** chosen as the build. It was reviewed,
   calculated, and revised to Rev 3.
4. **Rev 4:** added the T-ETH-Lite S3 on female headers, the CC1101 module and a right-angle SMA.
5. **Rev 5 (current):** added the USB-C breakout for power and programming.

## 3. Current circuit (Rev 5)

### Bus side (GND_B = Black)
| Ref | Part | Function |
|---|---|---|
| J1 | Phoenix 1729144, 4-pos 5.08 mm | ECP bus: Yellow / Red / Black / Green |
| D1, D2, D3 | SA15A TVS, unidirectional (through-hole stand-in for SMBJ15A) | Yellow, Red and Green each to Black. Unidirectional so negative surges can't exceed Q2/Q4 base-emitter reverse limits (~6 V) |
| D4 | 1N4148 | Reverse-polarity protection, Red to U1 input (net RED_D) |
| U1, C1, C2 | 78L05, 0.33 uF, 0.1 uF | +5V_B for the isolator's bus side |
| C3 | 0.1 uF | U3 VCC1 decoupling |
| R4 220k / R6 68k, Q4 2N3904, R8 10k | | Yellow in -> RX_B (inverting) |
| R5 100k / R7 100k, Q2 2N3904, R9 10k | | Green monitor -> MON_B (inverting) |
| R3 10k / R11 47k, Q3 2N3904, R1 10k, R10 22k, Q1 2N3906, R12 330 ohm **1 W** | | TX_B -> Green driver (non-inverting; Q1 high-side PNP from Red) |

### Isolator
- **U3: TI ISO7731FDW**, SOIC-16 wide. It must be the **F (fail-safe LOW)** variant, so Q3/Q1 stay off and the
  Green line isn't driven when the ESP32 is unpowered or resetting.
  - Pinout (checked against TI's datasheet): 1 VCC1, 2 GND1, 3 INA, 4 INB, 5 OUTC, 6 NC, 7 EN1, 8 GND1, 9 GND2, 10 EN2,
    11 NC, 12 INC, 13 OUTB, 14 OUTA, 15 GND2, 16 VCC2.
  - Channels: INA = RX_B -> OUTA = RX; INB = MON_B -> OUTB = MON; INC = TX -> OUTC = TX_B. EN1 and EN2 are tied high.
- **On the PCB** U3 solders directly. **On the perf board** it sits on a Chip Quik DIP600-SOIC-16W adapter;
  the 0.6 in row spacing gives about 13 mm between the two sides.
- The PCB has an Edge.Cuts slot under U3. Closest copper across the barrier is 7.25 mm (U3's own pad rows).

### Isolated side (GND_ISO)
| Ref | Part | Function |
|---|---|---|
| J4 / J5 | 1x15 / 1x16 female headers (Sullins PPTC151LFBN-RC / PPTC161LFBN-RC) | Sockets for the T-ETH-Lite S3 (component side up, RJ45 overhanging the bottom edge) |
| C4 | 0.1 uF | U3 VCC2 decoupling |
| R13 | 10k | Pull-down on TX (holds the Green driver off during ESP32 boot) |
| U4 | DWM-HC215 CC1101 module, **315 MHz version** (dwmzone.com) | 20.65 x 12.1 mm, castellated 1.27 mm pads. Mounted rotated 90 deg CCW: pins 1-8 along its bottom edge, pin 9 ANT and pin 10 GND on its top edge. Pin 7 (GDO2) unused |
| C6 0.1 uF, C5 4.7 uF | KEMET C320 series | CC1101 supply decoupling |
| J3 | Amphenol 132136, right-angle SMA jack (female), 4 legs | On the top edge, directly above U4 pin 9. Short fixed RF trace on the PCB |
| J6 | Soldered 333011 USB-C breakout (22 x 22 mm) | Bottom-right corner, USB-C on the right edge |
| F1 | Bourns MF-R050 PTC, 0.5 A | VBUS -> +5V_ISO |
| D5 | SA5.0A TVS | +5V_ISO clamp |
| C7 | 4.7 uF | +5V_ISO bulk |
| R14, R15 | 5.1k | USB-C CC1/CC2 pull-downs. **Omit if the breakout already has them** (measure CC1 to GND: about 5.1k means present) |

Power: USB-C VBUS -> F1 -> T-ETH 5V IN (J5 pin 1). The T-ETH's regulator makes 3.3 V, which feeds U3 VCC2,
the CC1101 and the pull-ups via J4 pin 1. T-ETH 5V OUT and the second 3V3/GND header pins are not used.

### ESP32-S3 pin map (T-ETH-Lite S3; matches the user's existing firmware)
| Function | GPIO | Header pin |
|---|---|---|
| RX (Yellow, inverted) | 15 | J4.6 |
| TX (Green out, non-inverting) | 16 | J4.7 |
| MON (Green monitor, inverted) | 17 | J4.8 |
| CC1101 MOSI | 4 | J4.2 |
| CC1101 MISO (module pin 6, "GDO01" = SO/GDO1) | 5 | J4.3 |
| CC1101 SCK | 6 | J4.4 |
| CC1101 CSN | 7 | J4.5 |
| CC1101 GDO0 | 21 | J5.13 |
| USB D- / D+ (native USB) | 19 / 20 | J4.11 / J4.12 |
| 3V3 / GND | | J4.1 / J4.14, J5.2 |
| 5V IN | | J5.1 |

T-ETH-Lite S3 facts:
- W5500 Ethernet on SPI: SCLK 10, MISO 11, MOSI 12, CS 9, INT 13 (confirmed from the pin diagram), RST 14.
- The TF card slot uses 5, 6, 7 and 42. **Keep the TF slot empty**, because GPIO 5/6/7 carry the CC1101 bus.
- The left header row has 15 pins: 3V3, IO4, IO5, IO6, IO7, IO15, IO16, IO17, IO18, IO8, IO19, IO20, IO3, GND, 3V3.
- The right header row has 16 pins: 5V IN, GND, TXD, RXD, RST, IO0, IO1, IO2, IO41, IO40, IO39, IO38, IO21, IO46, GND, 5V OUT.
- The rows are 1.0 in (25.4 mm) apart. The board is about 28 x 59 mm and has no USB port of its own.
- The kit ships with 2 x 15-pin male headers. A 15-pin header in the 16-pin row fills pins 1-15, which covers everything used.

Firmware polarity: RX and MON inverted, TX non-inverting. This is the same as the user's original board, so the
YAML flags (invert_rx "false", invert_mon "false", invert_tx "true" in that library's convention) should carry over.
Verify on the bench.

## 4. Calculations (Rev 3 review, worst-case corners)

Corners checked: Red 11-14.5 V, V_BE 0.60-0.75 V, 5% resistors, ISO7731 output high 4.5-4.9 V.

- **Yellow input:** Q4 saturated at every corner (forced beta about 16 at worst). Bus threshold about 2.4-3.4 V. Load about 50 uA.
- **Green monitor:** Q2 saturated with a large margin. Threshold about 1.1-1.6 V. Load about 70 uA.
- **Green driver:**
  - Q3 saturates when TX is high, and is off when OUTC is low (base 0.34 V at OUTC = 0.4 V).
  - Q1 stays saturated even into a dead short.
  - **R12 into a shorted Green:** 0.44 W at 12 V, 0.59 W at 13.8 V, 0.65 W at 14.5 V. So R12 changed from 1/2 W to **1 W** (330 ohm kept for drive strength).
- **78L05 load:** about 12 mA worst case, about 0.15 W dissipation at 14.5 V.
- **Timing:** total edge delay under about 5 us, less than 3% of a 208 us bit.
- **SA15A TVS:** 15 V standoff (above 14.5 V), 16.7 V minimum breakdown, 24.4 V clamp. Fine for the 2N3904/2N3906 (40 V) and 78L05.
- **2N3904 / 2N3906:** "40 V vs 60 V" listings are V_CEO vs V_CBO of the same part. Suffixes BU/TA/TF are packaging
  only (bulk / ammo / reel); taped versions often have kinked 0.1 in leads.

## 5. Files generated (all in the outputs folder)

| File | What it is | Status |
|---|---|---|
| `ecp_iso_pcb.zip` | **KiCad project** (.kicad_pcb, .kicad_pro, README.md, top/bottom previews) | **Current, Rev 5**, 117.6 x 59.2 mm, 2 layers |
| `ecp_iso_pcb/preview_top.png`, `preview_bottom.png` | Renders of the PCB (U4 pads numbered) | Current |
| `ecp_iso_perfboard_compact.pdf` / `.png` | Perf board layout, 43 x 22 holes (~109 x 56 mm), 23 insulated wires | **Current, Rev 5** |
| `ecp_iso_mouser_bom.csv` | Parts list for Mouser's BOM tool (non-Mouser items noted) | **Current, Rev 5** |
| `ecp_interface_bjt_iso_rev3_wired.pdf` / `.png` | Schematic redrawn with wires | **Rev 3 only**: no T-ETH, CC1101 or USB-C yet |
| `ecp_wired_schematic.py` | Script that draws the Rev 3 wired schematic (matplotlib) | Rev 3 |
| `ecp_interface_bjt_iso_rev3_redline.pdf` / `.png` | Rev 2 PDF marked up with the Rev 3 changes | Historical |
| `ecp_calc.py` | Worst-case calculation script for the Rev 3 bus-side values | Current for the bus side |
| `ecp_iso_perfboard_layout.pdf` / `.png` | First, larger perf board layout (Rev 3, 34 x 23 holes) | Superseded |
| `ecp_iso_pcb_alt_tmr.zip` | **Rev 6A KiCad project**: Rev 5 + 12 V Mean Well input via Traco TMR 3-1211HI (see section 8) | Current alternative |
| `ecp_iso_perfboard_alt_tmr.pdf` / `.png` | Rev 6A perf board, 43 x 22 holes, 24 insulated wires | Current alternative |
| `ecp_iso_mouser_bom_alt_tmr.csv` | Rev 6A parts list | Current alternative |
| `ecp_iso_rev6a_generator.zip` | **Generator scripts** (design data, perf router, PCB router, DRC, KiCad writer, file re-check/render) | Rebuilt for Rev 6A |

How the PCB and perf board were produced:
- A grid router script placed the parts and routed them. A netlist check confirmed all nets connected,
  no shorts and nothing in the isolation gap.
- For the PCB, a geometric design-rule check found 0 violations at 0.2 mm clearance (0.3 mm tracks, 0.6/0.3 mm vias).
- GND_ISO is fully routed **and** has a B.Cu pour on the isolated side (press B in KiCad to fill it).
- The saved .kicad_pcb was re-parsed and its connectivity re-checked from the file.
- KiCad itself was **not** available, so open the project in KiCad 7+, fill the zones and run KiCad's DRC before ordering.
- There is **no .kicad_sch**: don't run "Update PCB from Schematic". Footprints are embedded in the board (library `ecp_local`).
- The original Rev 5 generator scripts were lost when the workspace reset. They were rebuilt for Rev 6A and saved in
  `ecp_iso_rev6a_generator.zip`. Run order: `perf_route.py`, `perf_draw.py`, `pcb_route.py`, `pcb_drc.py`,
  `kicad_write.py`, `kicad_check_render.py` (paths inside point to /home/claude/alt and /mnt/user-data/outputs).
  `design.py` holds every part, hole position and the expected netlist, and Rev 5 is Rev 6A minus J7/F2/D6/C8/PS1/L1/C9/D7/D8.

## 6. Open items / verify before ordering

1. **T-ETH-Lite S3 outline:** its silkscreen outline is estimated from LILYGO's drawing. Print the PCB 1:1 and lay the board on it.
2. **J3 footprint:** generic 4-leg SMA pattern. Check it against the Amphenol 132136 drawing.
3. **Antenna connector:** the user said the dipole has a "female SMA plug". If it's truly SMA female (outside threads,
   centre hole), add an SMA male-to-male adapter; the board jack stays female. If it's RP-SMA, change J3 to an RP-SMA part
   with the same footprint. Still unconfirmed.
4. **U4 pads 9 and 10:** positions inferred from the vendor dimension drawing (pin 9 at 1.61 mm, pin 10 at 4.06 mm
   from the module's antenna-edge corner). Check on the printout.
5. **J6 breakout:** pin order (GND, CC2, SBU2, D-, D+, SBU1, CC1, VUSB) taken from the order the datasheet lists the pins, and
   the outline is assumed. Check both. Measure CC1 to GND to decide whether to fit R14/R15.
6. **TO-92 pinouts:** E-B-C for the transistors, and 78L05 order 1 OUT / 2 GND / 3 IN. Check the actual parts.
7. **Schematic drawing:** not yet updated for Rev 4/5. A natural next step is to redraw it with the T-ETH sockets, U4, J3 and the USB-C block.
8. **PCB cost:** at JLCPCB, 5 boards are usually about $2 plus shipping and US tariffs (but the board is now over 100 mm on
   one side, so check the quote). At OSH Park it's about $5/sq in for 3 boards historically, roughly 10.8 sq in, so about $54.
9. **Hand assembly:** U3 (SOIC-16W) and U4 (castellated, 1.27 mm) are the only SMD parts. Tack one corner, align,
   solder, then check for bridges with a magnifier.
10. **After assembly:** with nothing connected, confirm Black (GND_B) to GND_ISO reads open (megohms or more). Then
    scope Green while transmitting, and power-cycle the ESP32 on the bus to confirm it doesn't put junk on the bus at boot.

## 7. Key reasoning to keep

- **Why isolate:** the ESP32 has its own supply plus wired Ethernet. Isolation gives a second barrier in series with the
  Ethernet magnetics (~1.5 kV) and avoids ground loops through earthed supplies. It isn't worth it if the ESP32 is powered
  from the panel and uses only Wi-Fi.
- **Keep the 78L05 (linear),** not a DC-DC converter, to avoid switching noise near the 345 MHz receiver.
- **Never** place a capacitor or resistor across the barrier, or let the T-ETH-Lite overhang the bus side.
- **Use pad-per-hole perf board only.** Stripboard would bridge the gap.
- **CC1101 band:** 300-348 MHz covers 345 MHz. The 315 MHz-matched module is closer than 433 MHz modules.

## 8. Rev 6A alternative: powered from the 12 V Mean Well (Traco TMR 3-1211HI)

Context: the user is adding a 12 V Mean Well to power this board and some AUI keypads. The AUIs tie the Mean Well's
negative to panel ground, so a non-isolated buck (e.g. Pololu D36V28F5) would bypass the isolator. Rev 6A uses an
isolated converter instead. **The user's stated preference is still USB-C from a separate charger (Rev 5);** Rev 6A is the
single-supply option.

- **J7** 2-pos 5.08 mm (Phoenix 1729128): +12V / 0V from the Mean Well.
- **F2** MF-R075 PTC, **D6** SA15A TVS, **C8** 4.7 uF. These are on the panel-ground side (nets +12V_MW, GND_MW, +12V_F).
- **PS1 Traco TMR 3-1211HI:** 9-18 V in, 5 V 600 mA out, 3000 VDC isolation, SIP-8.
  - Pins: 1 -Vin, 2 +Vin, 3 Remote (open = on), 6 +Vout, 7 -Vout, 8 NC; pins 4 and 5 absent.
  - It straddles the barrier with a second Edge.Cuts slot between pins 3 and 6, and no foreign copper under its body.
- **Output filter:** L1 10 uH (Bourns 78F100J-RC, axial, low profile) and C9 4.7 uF, then **D7** 1N5819 into +5V_ISO.
- **USB-C path:** F1 -> **D8** 1N5819 -> +5V_ISO, a diode-OR so the two supplies never back-feed each other.
  T-ETH 5V IN sees about 4.5-4.7 V.
- **PCB:** same 117.6 x 59.2 mm outline as Rev 5, 14 vias. Checks: netlist from the saved file matches the schematic,
  0 clearance violations, all nets connected, closest copper across the barrier 7.25 mm. The B.Cu GND_ISO pour is notched around PS1.
- **Extra check:** verify PS1's footprint against the TMR 3HI drawing (body about 21.8 x 9.1 mm).
- **Power budget:** the isolated side draws about 1-1.25 W, so about 110-150 mA from the Mean Well at 12 V.
  Size the Mean Well for the AUIs plus this, and add battery backup if it must run through outages.
- **Never join GND_MW and GND_ISO.** Don't feed the Mean Well into USB-C or J5 directly.
