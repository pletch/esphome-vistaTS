#!/usr/bin/env python3
"""Phase 4 capture day: a guided session that records the vistaECP-idf debug log one action at a
time, masks the codes, and writes notes per step.

    # The step list (also in docs/CAPTURE.md):
    tools/capture.py list
    # The session: runs `esphome logs` on the vistaECP config, prompts for each step.
    tools/capture.py run --config ~/Esphome/esphome-vistaECP-idf/vista-ecp-idf.yaml
    # Notes again from a saved (already masked) log:
    tools/capture.py notes captures/2026-12-20/capture.log

Codes: at the start you type every code you will use that day (the temporary user code, and the
master code if a step needs it). They stay in this program's memory and are never written. Each
occurrence on a key line, in a packet's bytes as raw digits (00-09) or as ASCII digits (30-39), or in
decoded text is replaced with •• before anything reaches the disk. The whole log is held in memory and
rewritten, masked, after every step; if the program dies mid-step nothing unmasked is on disk. Even
so: use a temporary user code made for the day, and delete it afterwards (docs/CAPTURE.md).

Standard library only. Python 3.9+.
"""

from __future__ import annotations

import argparse
import collections
import datetime
import getpass
import pathlib
import re
import subprocess
import sys
import threading
import time

# --------------------------------------------------------------------------------------
# The steps. Each records one action so its packets can be told apart from the rest.
# --------------------------------------------------------------------------------------

# A packet line in vistaECP-idf's debug log: "(PANEL-->KPD) [...] F7 ...", "(KPD-->PANEL)", ...
BUS_LINE = "-->"
START_WAIT_S = 60

Step = collections.namedtuple("Step", "id title where do learn caution optional")

STEPS = [
    Step("idle", "Idle baseline", "Nowhere",
         "Touch nothing for 60 seconds.",
         "The traffic that is always there, so later steps show only what is new.", "", False),
    # Keypad path: the commands the touchscreen sends today.
    Step("arm-stay", "Arm Stay from a keypad", "6150/6160 keypad or the 6270 Console",
         "Code + 3. Wait for the exit delay to start, then go to the next step.",
         "Stay arming and the exit delay as the panel reports them.", "", False),
    Step("disarm", "Disarm from a keypad", "Keypad",
         "Code + 1 (Off).", "Disarm, and what clears.", "", False),
    Step("arm-away", "Arm Away, then disarm", "Keypad",
         "Code + 2. Wait 10 s. Code + 1.", "Away arming and its exit delay.", "", False),
    Step("arm-night", "Arm Night-Stay, then disarm", "Keypad",
         "Code + 3 + 3. Wait 10 s. Code + 1.",
         "Whether the 20P reports Night differently from Stay.", "", True),
    Step("arm-instant", "Arm Instant and Maximum", "Keypad",
         "Code + 7. Wait 10 s. Code + 1. Then code + 4. Wait 10 s. Code + 1.",
         "Instant (Stay, no entry delay) and Maximum (Away, no entry delay).", "", False),
    Step("chime", "Chime on and off", "Keypad",
         "Code + 9. Wait 5 s. Code + 9.", "How chime shows on the bus.", "", False),
    Step("bypass", "Bypass one zone, then disarm", "Keypad",
         "Open nothing. Code + 6 + a two-digit zone (e.g. 13). Wait 5 s. Code + 1 (clears it).",
         "The bypass command and how bypassed zones are reported.", "", False),
    Step("bypass-quick", "Quick bypass, then disarm", "Keypad",
         "Open a window. Code + 6 + #. Wait 5 s. Close the window. Code + 1.",
         "Quick bypass of every open zone.", "", True),
    Step("bypass-arm", "Bypass then arm at once", "Keypad",
         "Open a window. Code + 6 + #, then straight away code + 3. Wait 10 s. Close it. Code + 1.",
         "How soon the panel accepts an arm after a bypass (Scenes: Bypass & arm).", "", False),
    Step("entry", "Entry delay, disarmed in time", "Keypad, then the entry door",
         "Code + 2 (Away). After the exit delay ends, open and close the front door. Disarm with code + 1 "
         "within the entry delay.",
         "The entry-delay condition and countdown (the touchscreen's Disarm now screen).", "", False),
    # The 6270's own commands (AUI): what the touchscreen should send once known.
    Step("ts-arm", "Arm and disarm from the 6270's Security screen", "6270",
         "Arm Stay with the code from its screen. Wait 10 s. Disarm from its screen.",
         "The 6270's arm and disarm commands, including the partition field.", "", False),
    Step("ts-bypass", "Bypass one zone from the 6270's Zones list", "6270",
         "Zones, pick one closed zone, Bypass, code. Then disarm from the 6270.",
         "The per-zone bypass command (the touchscreen can't do per-zone bypass without it).", "", False),
    Step("ts-events", "Open the Event log", "6270",
         "Open the event log (this system asks for no code), wait 5 s, then leave.",
         "The queries a 6270 sends to show the log, for comparison with the touchscreen's.", "", False),
    Step("ts-events-filters", "Step through every Event log filter", "6270",
         "Open the log again and pick each filter in turn (All, Alarms, Troubles, Bypass, Open/Close, ...). "
         "Wait 3 s on each.", "The EJ number of each category.", "", False),
    Step("ts-master", "Open the CS setup menu with the master code", "6270",
         "Open the CS setup menu, enter the master code, wait until it opens, then leave.",
         "The code check: the request carrying the code and the panel's accept reply.",
         "Type the master code; give it to the tool at the start so it is masked.", False),
    Step("ts-master-bad", "Open the CS setup menu with a wrong code", "6270",
         "Open the CS setup menu again and enter a wrong code (e.g. 0000), then leave.",
         "The panel's refuse reply to the code check.", "", False),
    Step("ts-zones", "Step through the 6270's zone-list views", "6270",
         "Zones: show each list it offers (faulted, bypassed, all, ...). Wait 3 s on each.",
         "The EJ zone-list numbers not yet known (3, 4, 6).", "", False),
    Step("ts-keys", "Hold A, B, C and D on the 6270 Console", "6270 Console", "Skip for now: these are the panic "
         "keys on most installs. Only with the account on test.",
         "The A-D key codes.", "Central station: account on test first.", True),
    # Things that make noise or call the central station.
    Step("alarm-burg", "Burglary alarm, then silence and clear", "Keypad, then a door",
         "Call the central station: account on test. Code + 2. After the exit delay, open the front door and "
         "wait past the entry delay. Let it sound 10 s. Code + 1 to silence. Then code + 1 again to clear "
         "the memory.",
         "Alarm condition, beep codes, alarm memory, and that code + Off clears it.",
         "Central station: account on test first. The siren will sound.", False),
    Step("ac-loss", "AC power lost and restored", "Panel transformer",
         "Unplug the panel's transformer for 2 minutes, then plug it back in.",
         "The AC-loss trouble and its clearing.", "", False),
    Step("test-mode", "Test mode (walk test)", "Keypad",
         "Call the central station first. Code + 5. Open and close one door. Code + 1.",
         "Test mode on the bus (Tools → System test).", "Central station: account on test first.", True),
    Step("fire-6270", "Fire alarm from the 6270, silenced then cleared", "6270",
         "Only with the account on test. Press the 6270's fire key. Let it sound 10 s. Code + 1 "
         "(silences). Wait 20 s, then code + 1 again (clears). Note what the keypad shows after each.",
         "Fire's two code entries on the bus: what 'silenced' looks like (the touchscreen assumes the "
         "fire bits stay with the alarm bit off) and what the second entry clears.",
         "Central station: account on test first. Sounds the siren.", False),
    Step("panic-6270", "Panic key on the 6270", "6270",
         "Only with the account on test. Press the 6270's panic key, then cancel with code + 1.",
         "Which zone (95/96/99) the key raises and what the bus carries.",
         "Central station: account on test first. Sounds the siren.", True),
]

# --------------------------------------------------------------------------------------
# Masking
# --------------------------------------------------------------------------------------

HEX_LINE = re.compile(r"\((?P<src>[A-Z]+)-->(?P<dst>[A-Z]+)\) \[[0-9:.]+\] (?P<hex>(?:[0-9A-F]{2} )+)")
MASK = "••"


def _tokens(line: str):
    """Digit tokens on a line: (channel, start, end, digit). Channels keep raw bytes, ASCII bytes and
    decoded text apart, since the same keys appear once in each."""
    out = []
    m = HEX_LINE.search(line)
    if m and m.group("dst") == "PANEL":
        base = m.start("hex")
        parts = m.group("hex").split(" ")[:-1]
        for i, b in enumerate(parts):
            if i < 2 or i == len(parts) - 1:  # address, length, checksum
                continue
            v = int(b, 16)
            s = base + 3 * i
            if v <= 9:
                out.append(("raw", s, s + 2, str(v)))
            elif 0x30 <= v <= 0x39:
                out.append(("ascii", s, s + 2, chr(v)))
    elif m is None:
        for d in re.finditer(r"\d", line):
            out.append(("text", d.start(), d.end(), d.group()))
    return out


# The 6270's code check, "k 0A": 80 EC <code> F5 EC <the code again, each digit as 0x60 + d> <chk>.
# The second copy isn't digits, so the digit search misses it (Dec 2026 capture): mask by shape,
# everything after 80 EC including the checksum, whatever the encoding.
CODE_CHECK_PKT = re.compile(r"(\b6B 0A 80 EC )((?:[0-9A-F]{2}|••)(?: (?:[0-9A-F]{2}|••))*)")
CODE_CHECK_TEXT = re.compile(r"(query: k <80><EC>).*$")


def mask_shapes(line: str) -> str:
    line = CODE_CHECK_PKT.sub(lambda m: m.group(1) + " ".join([MASK] * len(m.group(2).split())), line)
    return CODE_CHECK_TEXT.sub(lambda m: m.group(1) + "(code check, masked)", line)


def mask_lines(lines: list[str], codes: list[str]) -> list[str]:
    """Masks each code wherever its digits run on in order, within a line or across lines, and
    the code-check packets by their shape."""
    lines = [mask_shapes(ln) for ln in lines]
    if not codes:
        return list(lines)
    hits: dict[int, list[tuple[int, int]]] = collections.defaultdict(list)
    streams: dict[str, list[tuple[int, int, int, str]]] = collections.defaultdict(list)
    for n, line in enumerate(lines):
        for ch, s, e, d in _tokens(line):
            streams[ch].append((n, s, e, d))
    for ch, toks in streams.items():
        digits = "".join(t[3] for t in toks)
        for code in codes:
            for m in re.finditer(re.escape(code), digits):
                for t in toks[m.start():m.end()]:
                    hits[t[0]].append((t[1], t[2]))
    out = []
    for n, line in enumerate(lines):
        for s, e in sorted(set(hits.get(n, [])), reverse=True):
            line = line[:s] + (MASK if e - s == 2 else "•") + line[e:]
        for code in codes:  # anything left, however it got there
            line = line.replace(code, "•" * len(code))
        out.append(line)
    return out


# --------------------------------------------------------------------------------------
# Notes
# --------------------------------------------------------------------------------------

MARK = re.compile(r"^### STEP (?P<id>[\w-]+) (?P<what>START|END|SKIP)")
ANSI = re.compile(r"\x1b\[[0-9;]*m")


def _signature(line: str):
    m = HEX_LINE.search(line)
    if not m:
        return None
    parts = m.group("hex").split()
    return f"{m.group('src')}->{m.group('dst')} {' '.join(parts[:3])} len {len(parts)}"


def _interesting(line: str) -> bool:
    return any(k in line for k in ("AUI ", "Prompt:", "Beeps:", "[W]", "[E]"))


def split_steps(lines: list[str]):
    steps: dict[str, list[str]] = collections.OrderedDict()
    cur = None
    for raw in lines:
        line = ANSI.sub("", raw.rstrip("\n"))
        m = MARK.match(line)
        if m:
            cur = m.group("id") if m.group("what") == "START" else None
            if cur:
                steps[cur] = []
            continue
        if cur:
            steps[cur].append(line)
    return steps


def notes(lines: list[str]) -> str:
    steps = split_steps(lines)
    by_id = {s.id: s for s in STEPS}
    base = {_signature(l) for l in steps.get("idle", [])} - {None}
    out = ["# Capture notes", "",
           "Generated by tools/capture.py. Codes are masked as ••. Packets list only shapes not seen in "
           "the idle baseline.", ""]
    for sid, body in steps.items():
        st = by_id.get(sid)
        out += [f"## {st.title if st else sid}", ""]
        if st:
            out += [f"*Did:* {st.do}", "", f"*Looking for:* {st.learn}", ""]
        new = collections.Counter()
        first = {}
        for l in body:
            sig = _signature(l)
            if sig and sig not in base:
                new[sig] += 1
                first.setdefault(sig, l[HEX_LINE.search(l).start():].strip())
        if new:
            out += ["New packet shapes (count · first seen):", "", "```"]
            out += [f"{c:4} · {first[s]}" for s, c in new.most_common()]
            out += ["```", ""]
        dec = []
        for l in body:
            if _interesting(l):
                text = re.sub(r"^.*?\]: ", "", l)
                if not dec or dec[-1][0] != text:
                    dec.append([text, 1])
                else:
                    dec[-1][1] += 1
        if dec:
            out += ["Decoded lines:", "", "```"]
            out += [t + (f"   (×{n})" if n > 1 else "") for t, n in dec]
            out += ["```", ""]
        if not new and not dec:
            out += ["Nothing new on the bus during this step.", ""]
    return "\n".join(out)


# --------------------------------------------------------------------------------------
# Commands
# --------------------------------------------------------------------------------------

def cmd_list(_args):
    for n, s in enumerate(STEPS):
        opt = " (optional)" if s.optional else ""
        print(f"{n:2}. **{s.title}**{opt} — {s.where}")
        print(f"    - Do: {s.do}")
        print(f"    - Learns: {s.learn}")
        if s.caution:
            print(f"    - ⚠ {s.caution}")


def cmd_notes(args):
    lines = pathlib.Path(args.log).read_text(encoding="utf-8").splitlines()
    print(notes(lines))


def cmd_remask(args):
    log = pathlib.Path(args.log)
    lines = log.read_text(encoding="utf-8").splitlines()
    masked = [mask_shapes(ln) for ln in lines]
    changed = sum(a != b for a, b in zip(lines, masked))
    log.write_text("\n".join(masked) + "\n", encoding="utf-8")
    (log.parent / "notes.md").write_text(notes(masked), encoding="utf-8")
    print(f"{changed} line(s) masked; notes rewritten.")
    return 0


def cmd_run(args):
    out_dir = pathlib.Path(args.out) / datetime.date.today().isoformat()
    out_dir.mkdir(parents=True, exist_ok=True)
    log_path, notes_path = out_dir / "capture.log", out_dir / "notes.md"
    print("Codes to mask: type each code you'll use today, one per prompt; an empty line ends.")
    print("They stay in memory only.")
    codes = []
    while True:
        c = getpass.getpass(f"Code {len(codes) + 1}: ").strip()
        if not c:
            break
        if not c.isdigit():
            print("Digits only.")
            continue
        codes.append(c)
    if not codes:
        print("No codes given; nothing could be masked. Stopping.")
        return 1

    lines: list[str] = []
    lock = threading.Lock()
    cmd = [args.esphome, "logs", args.config] + (["--device", args.device] if args.device else [])
    proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, bufsize=1)

    def bus_lines():
        with lock:
            return sum(1 for ln in lines if BUS_LINE in ln)

    def reader():
        for line in proc.stdout:
            with lock:
                lines.append(ANSI.sub("", line.rstrip("\n")))

    threading.Thread(target=reader, daemon=True).start()

    def save():
        with lock:
            masked = mask_lines(lines, codes)
        log_path.write_text("\n".join(masked) + "\n", encoding="utf-8")
        notes_path.write_text(notes(masked), encoding="utf-8")

    def mark(text):
        with lock:
            lines.append(f"### STEP {text}")

    print(f"\nLogging with: {' '.join(cmd)}\nSaving to {out_dir}\n")
    # Before any step: the log must be running and showing bus packets (debug_logging on).
    # A first session ran every step against a logger that had failed to start (Dec 2026).
    print(f"Waiting up to {START_WAIT_S} s for bus packets in the log ...")
    deadline = time.monotonic() + START_WAIT_S
    while bus_lines() < 2 and proc.poll() is None and time.monotonic() < deadline:
        time.sleep(0.5)
    if bus_lines() < 2:
        proc.terminate()
        time.sleep(0.5)
        with lock:
            tail = mask_lines(lines, codes)[-15:]
        print("\nNo bus packets arrived, so nothing would be recorded. Stopping before the first step.")
        if proc.poll() is not None and tail:
            print("The logger exited. Its last lines:")
        print("\n".join("  " + ln for ln in tail) or "  (no output)")
        print("\nCheck: the config loads (its secrets.yaml is beside it), the device is reachable,")
        print("and the firmware on it was built with debug_logging: \"true\".")
        return 1
    print("Bus packets are coming in.")
    try:
        for n, s in enumerate(STEPS):
            if proc.poll() is not None:
                print("\nThe logger stopped; the rest would not be recorded. Finishing here.")
                break
            print(f"\n[{n + 1}/{len(STEPS)}] {s.title}{' (optional)' if s.optional else ''} — {s.where}")
            if s.caution:
                print(f"  ⚠ {s.caution}")
            print(f"  Do: {s.do}")
            ans = input("  Enter = start, s = skip, q = finish: ").strip().lower()
            if ans == "q":
                break
            if ans == "s":
                mark(f"{s.id} SKIP")
                continue
            mark(f"{s.id} START")
            before = bus_lines()
            input("  Recording. Do it now; Enter when finished: ")
            mark(f"{s.id} END")
            save()
            added = bus_lines() - before
            print(f"  Saved ({len(lines)} lines so far, {added} bus packets in this step).")
            if added == 0:
                print("  ⚠ No bus packets during this step: is the logger still connected? Redo it if so.")
    finally:
        proc.terminate()
        save()
        print(f"\nDone. Log: {log_path}\nNotes: {notes_path}")
        print("Delete the temporary user code from the panel now (docs/CAPTURE.md).")
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("list", help="print the steps").set_defaults(fn=cmd_list)
    p = sub.add_parser("remask", help="apply the shape masks to a saved log, then rewrite its notes")
    p.add_argument("log")
    p.set_defaults(fn=cmd_remask)
    p = sub.add_parser("notes", help="notes from a saved, masked log")
    p.add_argument("log")
    p.set_defaults(fn=cmd_notes)
    p = sub.add_parser("run", help="the guided session")
    p.add_argument("--config", required=True, help="the vistaECP-idf ESPHome YAML")
    p.add_argument("--device", help="passed to esphome logs (an IP or a serial port)")
    p.add_argument("--esphome", default="esphome")
    p.add_argument("--out", default="captures")
    p.set_defaults(fn=cmd_run)
    args = ap.parse_args()
    return args.fn(args) or 0


if __name__ == "__main__":
    sys.exit(main())
