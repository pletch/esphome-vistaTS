#!/usr/bin/env python3
"""vistaTS bus level shifter: perf board layout, netlist check and drawings.

The layout is data (parts with their pads, bare underside wires).  Running the
script checks it against the netlist (every net joined, no two nets touching,
no hole used twice) and writes the drawings into level_shifter.html.

    python3 hardware/level-shifter/layout.py
"""
import html
import pathlib
import sys

HERE = pathlib.Path(__file__).resolve().parent
COLS, ROWS = 30, 9  # holes: 3.0 x 0.9 in

# ---- Parts: ref -> (kind, value, [(col, row, net, pin label)]) ---------------
PARTS = {
    "J1": ("block", "ECP bus + 12 V", [(0, 1, "YEL", "YEL"), (0, 3, "GND", "BLK"),
                                       (0, 5, "GRN", "GRN"), (0, 7, "V12", "+12V")]),
    # Red/green status LED, common cathode, with its resistors. J4 is a JST XH, B3B-XH-A: 2.5 mm
    # pitch, body 9.9 x 5.75 mm, its slotted wall 2.35 mm from the pins and the other 3.4 mm. With
    # the slots towards C2, pin 1 is at the top and it covers columns 21.7-23.9, rows 0.05-3.95.
    "R14": ("resv", "120R", [(21, 0, "LGA", ""), (20, 0, "LEDG", "")]),
    "R15": ("resv", "120R", [(21, 2, "LEDR", ""), (21, 1, "LRA", "")]),
    "J4": ("xh", "status LED", [(23, 1, "LGA", "G"), (23, 2, "LRA", "R"), (23, 3, "GND", "GND")]),
    # 2x4. The left column is the 1x4 header of the first version, so a board built to that only
    # needs a second 1x4 beside it, on the ground run already in column 20.
    "J2": ("header", "to CrowPanel", [(19, 1, "V33", "3V3"), (19, 2, "RX", "RX"),
                                      (19, 3, "GND", "GND"), (19, 4, "TX", "TX"),
                                      (20, 1, "LEDG", "LEDG"), (20, 2, "LEDR", "LEDR"),
                                      (20, 3, "GND", "GND2"), (20, 4, "GND", "GND3")]),
    "D1": ("tvs", "SA15A", [(2, 1, "YEL", "K"), (2, 3, "GND", "A")]),
    "D3": ("tvs", "SA15A", [(1, 5, "GRN", "K"), (1, 3, "GND", "A")]),
    "R4": ("res", "220k", [(3, 1, "YEL", ""), (7, 1, "Q4B", "")]),
    "R6": ("resv", "68k", [(8, 1, "Q4B", ""), (8, 3, "GND", "")]),
    "Q4": ("to92", "2N3904", [(9, 0, "RX", "C"), (9, 1, "Q4B", "B"), (9, 2, "GND", "E")]),
    "R8": ("res", "10k", [(10, 0, "RX", ""), (14, 0, "V33", "")]),
    "R12": ("res1w", "330R 1W", [(2, 5, "GRN", ""), (7, 5, "Q1C", "")]),
    "Q1": ("to92", "2N3906", [(8, 5, "Q1C", "C"), (8, 6, "Q1B", "B"), (8, 7, "V12", "E")]),
    "R10": ("resv", "22k", [(9, 6, "Q1B", ""), (9, 7, "V12", "")]),
    "R1": ("res", "10k", [(10, 6, "Q1B", ""), (14, 6, "Q3C", "")]),
    "R11": ("resv", "47k", [(14, 5, "Q3B", ""), (14, 4, "GND", "")]),
    "Q3": ("to92", "2N3904", [(15, 4, "GND", "E"), (15, 5, "Q3B", "B"), (15, 6, "Q3C", "C")]),
    "R3": ("resv", "10k", [(16, 5, "Q3B", ""), (16, 4, "TX", "")]),
    "R13": ("resv", "10k", [(17, 4, "TX", ""), (17, 3, "GND", "")]),
    # Traco TSR 2-2450 (5 V, 2 A), upright with its marked face towards row 8: pins 1-3 then read
    # +Vin, GND, +Vout left to right (datasheet, Oct 2026). Body 14.0 x 7.5 mm, pin 1 4.4 mm from
    # its left end, so it covers columns 22.3-27.8, rows 4.5-7.5. The datasheet asks for no traces
    # under it: only the three pins' own ways out are.
    "U1": ("sip3", "TSR 2-2450", [(24, 6, "V12F", "VIN"), (25, 6, "GND", "GND"), (26, 6, "V5", "VOUT")]),
    # L1 with C1 and C3 keeps U1's switching current off the supply's +12 V and Black. Q1 and R10
    # stay on the J1 side of L1. C3 is a 1206 on the underside, across U1's pins 1 and 2.
    "L1": ("ind", "10 µH", [(16, 7, "V12", "1"), (17, 7, "V12F", "2")]),
    "C1": ("cap", "47 µF", [(20, 7, "V12F", "+"), (20, 6, "GND", "-")]),
    "C3": ("smd", "4.7 µF", [(24, 6, "V12F", "1"), (25, 6, "GND", "2")]),
    # C2 is optional.
    "C2": ("cap", "47 µF", [(26, 1, "V5", "+"), (25, 1, "GND", "-")]),
    "J3": ("block2", "5 V out", [(29, 4, "GND", "GND"), (29, 6, "V5", "+5V")]),
}

# ---- Bare tinned wires on the underside: net -> list of polylines ------------
WIRES = {
    "YEL": [[(0, 1), (3, 1)]],
    "GND": [[(0, 3), (19, 3)], [(9, 2), (9, 3)], [(15, 4), (15, 3)], [(14, 4), (14, 3)],
            [(19, 3), (25, 3), (25, 6)], [(20, 3), (20, 6)],
            [(25, 3), (25, 0), (29, 0), (29, 4)]],
    "Q4B": [[(7, 1), (9, 1)]],
    "RX": [[(9, 0), (10, 0), (10, 2), (19, 2)]],
    "V33": [[(14, 0), (18, 0), (18, 1), (19, 1)]],
    "GRN": [[(0, 5), (2, 5)]],
    "Q1C": [[(7, 5), (8, 5)]],
    "V12": [[(0, 7), (9, 7), (9, 8), (16, 8), (16, 7)]],
    "V12F": [[(17, 7), (17, 8), (24, 8), (24, 6)], [(20, 7), (20, 8)]],
    "V5": [[(26, 6), (26, 1)], [(26, 3), (28, 3), (28, 6), (29, 6)]],
    "Q1B": [[(8, 6), (10, 6)]],
    "Q3C": [[(14, 6), (15, 6)]],
    "Q3B": [[(14, 5), (16, 5)]],
    "TX": [[(16, 4), (19, 4)]],
    "LEDG": [[(20, 1), (20, 0)]],
    "LGA": [[(21, 0), (23, 0), (23, 1)]],
    "LEDR": [[(20, 2), (21, 2)]],
    "LRA": [[(21, 1), (22, 1), (22, 2), (23, 2)]],
}

# The netlist the layout must realise (from the schematic).
NETLIST = {
    "YEL": {"J1.YEL", "D1.K", "R4.1"},
    "GRN": {"J1.GRN", "D3.K", "R12.1"},
    "GND": {"J1.BLK", "J2.GND", "D1.A", "D3.A", "R6.2", "Q4.E", "R11.2", "Q3.E", "R13.2",
            "U1.GND", "C1.-", "C2.-", "C3.2", "J3.GND",
            "J2.GND2", "J2.GND3", "J4.GND"},
    "V12": {"J1.+12V", "Q1.E", "R10.2", "L1.1"},
    "V12F": {"L1.2", "U1.VIN", "C1.+", "C3.1"},
    "V5": {"U1.VOUT", "C2.+", "J3.+5V"},
    "V33": {"J2.3V3", "R8.2"},
    "RX": {"J2.RX", "Q4.C", "R8.1"},
    "TX": {"J2.TX", "R3.2", "R13.1"},
    "Q4B": {"R4.2", "R6.1", "Q4.B"},
    "Q3B": {"R3.1", "R11.1", "Q3.B"},
    "Q3C": {"Q3.C", "R1.2"},
    "Q1B": {"R1.1", "R10.1", "Q1.B"},
    "Q1C": {"Q1.C", "R12.2"},
    "LEDG": {"J2.LEDG", "R14.2"},
    "LGA": {"R14.1", "J4.G"},
    "LEDR": {"J2.LEDR", "R15.1"},
    "LRA": {"R15.2", "J4.R"},
}

# Where each part's label goes: (col, row, text-anchor), in hole units.
LABEL = {
    "R14": (21.5, -0.75, "end"), "R15": (21, 2.72, "middle"),
    "R4": (5, 0.55, "middle"), "R8": (12, 0.75, "middle"), "R1": (12, 6.75, "middle"),
    "R12": (4.5, 4.55, "middle"), "Q4": (9.2, -0.75, "middle"), "Q1": (8, 8.15, "middle"),
    "Q3": (14.9, 7.3, "end"), "D1": (2.4, 2.15, "start"), "D3": (1.4, 4.15, "start"),
    "R6": (7.6, 2.15, "end"), "R10": (9.5, 8.15, "start"), "R11": (13.6, 4.65, "end"),
    "R3": (16.45, 5.6, "start"), "R13": (17.5, 5.1, "start"), "L1": (16.5, 6.6, "middle"), "C1": (20.2, 5.2, "middle"), "C3": (24.4, 8.13, "start"), "C2": (27.35, 1.15, "start"),
}

COLOR = {"YEL": "var(--yel)", "GRN": "var(--grn)", "GND": "var(--ink)", "V12": "var(--red)", "V12F": "var(--v3)",
         "V33": "var(--v3)", "RX": "var(--sig)", "TX": "var(--sig)",
         "V5": "var(--v5)", "LEDG": "var(--grn)", "LGA": "var(--grn)",
         "LEDR": "var(--red)", "LRA": "var(--red)"}


def pin_name(ref, i, label):
    return f"{ref}.{label or i + 1}"


def holes(poly):
    out = []
    for (c0, r0), (c1, r1) in zip(poly, poly[1:]):
        if c0 != c1 and r0 != r1:
            sys.exit(f"diagonal wire {poly}")
        n = max(abs(c1 - c0), abs(r1 - r0))
        dc, dr = (c1 > c0) - (c1 < c0), (r1 > r0) - (r1 < r0)
        out += [(c0 + dc * k, r0 + dr * k) for k in range(n + 1)]
    return out


def check():
    errors = []
    pad_at, pins_by_net = {}, {}
    for ref, (kind, _, pads) in PARTS.items():
        for i, (c, r, net, label) in enumerate(pads):
            if not (0 <= c < COLS and 0 <= r < ROWS):
                errors.append(f"{ref} pad off the board at {(c, r)}")
            # An underside 1206 is soldered to pads that already hold a pin of the same net.
            if kind == "smd" and pad_at.get((c, r), ("", ""))[1] != net:
                errors.append(f"{ref} at {(c, r)} has no {net} pin to solder to")
            if (c, r) in pad_at and kind != "smd":
                errors.append(f"hole {(c, r)} used by {pad_at[(c, r)][0]} and {ref}")
            pad_at.setdefault((c, r), (ref, net))
            pins_by_net.setdefault(net, set()).add(pin_name(ref, i, label))
    if pins_by_net != NETLIST:
        for net in sorted(set(pins_by_net) | set(NETLIST)):
            if pins_by_net.get(net) != NETLIST.get(net):
                errors.append(f"net {net}: layout {sorted(pins_by_net.get(net, []))} "
                              f"!= schematic {sorted(NETLIST.get(net, []))}")
    wire_at = {}
    parent = {}

    def find(x):
        parent.setdefault(x, x)
        while parent[x] != x:
            parent[x] = parent[parent[x]]
            x = parent[x]
        return x

    for net, polys in WIRES.items():
        for poly in polys:
            hs = holes(poly)
            for h in hs:
                if h in pad_at and pad_at[h][1] != net:
                    errors.append(f"{net} wire crosses {pad_at[h][0]}'s {pad_at[h][1]} pad at {h}")
                if wire_at.get(h, net) != net:
                    errors.append(f"hole {h} has wires of {wire_at[h]} and {net}")
                wire_at[h] = net
            for a, b in zip(hs, hs[1:]):
                parent[find(a)] = find(b)
    for net in NETLIST:
        groups = {find(h) for h, (_, n) in pad_at.items() if n == net}
        if len(groups) > 1:
            errors.append(f"net {net} is in {len(groups)} pieces")
    return errors


# ---- Drawing ---------------------------------------------------------------
P = 30
OX, OY = 110, 70


def X(c):
    return OX + c * P


def Y(r):
    return OY + r * P


def t(x, y, s, cls="pl", anchor="middle"):
    return f'<text class="{cls}" x="{x:.0f}" y="{y:.0f}" text-anchor="{anchor}">{html.escape(s)}</text>'


def perfboard():
    o = [f'<svg viewBox="0 0 {X(COLS) + 80} {Y(ROWS) + 30}" role="img" '
         f'aria-label="Perf board layout, {COLS} by {ROWS} holes, component side view, with the bare underside '
         'wires shown in net colours.">']
    o.append(f'<rect class="pcb" x="{X(-0.5)}" y="{Y(-0.5)}" width="{COLS * P}" height="{ROWS * P}" rx="6"/>')
    for c in range(COLS):
        o.append(t(X(c), Y(ROWS - 0.5) + 16, str(c), "pm") if c % 5 == 0 else "")
    for r in range(ROWS):
        o.append(t(X(COLS + 1.9), Y(r) + 4, str(r), "pm") if r in (0, 4, 8) else "")
    for c in range(COLS):
        for r in range(ROWS):
            o.append(f'<circle class="hole" cx="{X(c)}" cy="{Y(r)}" r="7"/>')
    # underside wires
    for net, polys in WIRES.items():
        col = COLOR.get(net, "var(--mute)")
        for poly in polys:
            pts = " ".join(f"{X(c)},{Y(r)}" for c, r in poly)
            o.append(f'<polyline class="wire" style="stroke:{col}" points="{pts}"/>')
    # parts
    for ref, (kind, val, pads) in PARTS.items():
        xs = [X(c) for c, *_ in pads]
        ys = [Y(r) for _, r, *_ in pads]
        if kind == "block":
            o.append(f'<rect class="blk" x="{X(-1.9)}" y="{Y(0.1)}" width="{X(0.45) - X(-1.9)}" height="{Y(7.9) - Y(0.1)}" rx="3"/>')
            for c, r, net, lab in pads:
                o.append(t(X(-1.2), Y(r) + 4, lab, "pw"))
            o.append(t(X(-0.9), Y(8.6) + 16, "J1", "pl"))
        elif kind == "header":
            o.append(f'<rect class="hdr" x="{X(18.6)}" y="{Y(0.55)}" width="{1.8 * P}" height="{3.9 * P}" rx="2"/>')
            for c, r, net, lab in pads:
                if c == 19:
                    o.append(t(X(18.5), Y(r) + 4, lab, "pl", "end"))
                else:
                    o.append(t(X(20.42), Y(r) + 4, {"LEDG": "G", "LEDR": "R"}.get(lab, "GND"), "pl", "start"))
            o.append(t(X(19.5), Y(0.25), "J2", "pl"))
        elif kind == "xh":
            # Shroud to scale, translucent over the wires under it; the slots are in the right wall.
            mm = P / 2.54
            x0, x1 = xs[0] - 3.4 * mm, xs[0] + 2.35 * mm
            y0, y1 = ys[1] - 4.95 * mm, ys[1] + 4.95 * mm
            o.append(f'<rect class="xh" x="{x0:.1f}" y="{y0:.1f}" width="{x1 - x0:.1f}" height="{y1 - y0:.1f}" rx="2"/>')
            for m in (-1, 1):
                y = ys[1] + m * 2.5 * mm
                o.append(f'<path class="slot" d="M{x1:.1f} {y - 0.75 * mm:.1f}v{1.5 * mm:.1f}"/>')
            for c, r, net, lab in pads:
                o.append(t(X(22.8), Y(r) + 4, lab, "pl", "end"))
            o.append(t(X(22.9), Y(-0.75), "J4 LED", "pl"))
        elif kind == "block2":
            o.append(f'<rect class="blk" x="{X(28.55)}" y="{Y(3.1)}" width="{X(31.0) - X(28.55)}" height="{Y(6.9) - Y(3.1)}" rx="3"/>')
            for c, r, net, lab in pads:
                o.append(t(X(30.2), Y(r) + 4, lab, "pw"))
            o.append(t(X(30.2), Y(2.6), "J3", "pl"))
        elif kind == "sip3":
            # Drawn over the wires and holes it covers (translucent), as it sits above them.
            x0 = X(pads[0][0]) - 4.42 / 2.54 * P
            o.append(f'<rect class="buck" x="{x0:.1f}" y="{Y(4.5)}" width="{14 / 2.54 * P:.1f}" height="{3 * P}" rx="3"/>')
            o.append(t(X(25), Y(4.9) + 4, "U1 " + val, "pl"))
            for (c, r, net, lab), n in zip(pads, ("1 IN", "2 G", "3 OUT")):
                o.append(t(X(c), Y(r) - 10, n, "pm"))
            o.append(t(X(25), Y(7.1) + 4, "marked face this side", "pm"))
        elif kind == "cap":
            cx, cy = sum(xs) / 2, sum(ys) / 2
            o.append(f'<circle class="cap" cx="{cx}" cy="{cy}" r="{3.15 / 2.54 * P:.1f}"/>')
            (c0, r0, *_), (c1, r1, *_) = pads
            dx, dy = c0 - c1, r0 - r1  # towards the + lead
            o.append(t(X(c0) + 12 * dx + 14 * abs(dy), Y(r0) + 5, "+", "pl"))

        elif kind == "ind":
            o.append(f'<circle class="cap" cx="{sum(xs) / 2}" cy="{sum(ys) / 2}" r="{3 / 2.54 * P:.1f}"/>')

        elif kind == "smd":  # on the underside: dashed
            o.append(f'<rect class="sw" style="stroke-dasharray:3 2" x="{min(xs) - 4}" y="{ys[0] - 9.5}" '
                     f'width="{max(xs) - min(xs) + 8}" height="19" rx="2"/>')

        elif kind in ("res", "res1w"):
            h = 14 if kind == "res1w" else 11
            x0, x1 = min(xs), max(xs)
            o.append(f'<line class="lead" x1="{x0}" y1="{ys[0]}" x2="{x1}" y2="{ys[0]}"/>')
            o.append(f'<rect class="{"r1w" if kind == "res1w" else "rbody"}" x="{x0 + 0.55 * P}" y="{ys[0] - h / 2}" '
                     f'width="{x1 - x0 - 1.1 * P}" height="{h}" rx="4"/>')

        elif kind in ("resv", "tvs"):
            # upright: body over the first pad, bent lead to the second
            (c0, r0, *_), (c1, r1, *_) = pads
            o.append(f'<line class="lead" x1="{X(c0)}" y1="{Y(r0)}" x2="{X(c1)}" y2="{Y(r1)}"/>')
            cls = "tvs" if kind == "tvs" else "rbody"
            o.append(f'<circle class="{cls}" cx="{X(c0)}" cy="{Y(r0)}" r="10.5"/>')
            if kind == "tvs":
                o.append(f'<path class="band" d="M{X(c0) - 10} {Y(r0) + 4 * (1 if r1 < r0 else -1)}h20"/>')

        elif kind == "to92":
            x = xs[0]
            y0, y1 = min(ys), max(ys)
            # The flat face goes where the pins read E-B-C left to right, seen facing it with the
            # legs down (2N3904/2N3906). From above, the flat face is on the left when E is the top
            # pad, and on the right when E is the bottom pad.
            e_row = next(r for c, r, net, lab in pads if lab == "E")
            h, ry = y1 - y0 + 26, (y1 - y0 + 26) / 2
            if Y(e_row) == y0:
                d = f"M{x - 7} {y0 - 13}h6a12 {ry} 0 0 1 0 {h}h-6z"
            else:
                d = f"M{x + 7} {y0 - 13}h-6a12 {ry} 0 0 0 0 {h}h6z"
            o.append(f'<path class="to92" style="opacity:.6" d="{d}"/>')
            # Pin letters to the left, clear of the body's round side when that is the left.
            lx = 15 if Y(e_row) == y0 else 21
            for c, r, net, lab in pads:
                o.append(t(X(c) - lx, Y(r) + 4, lab, "pm", "end"))

        if ref in LABEL:
            lc, lr, anc = LABEL[ref]
            o.append(t(X(lc), Y(lr), {"R14": "R14, R15 120R", "R15": "R15"}.get(ref, f"{ref} {val}"), "pl", anc))
        for c, r, net, lab in pads:
            o.append(f'<circle class="pad" cx="{X(c)}" cy="{Y(r)}" r="4.2"/>')
    o.append("</svg>")
    return "\n".join(x for x in o if x)


# ---- Schematic -------------------------------------------------------------
def schematic():
    s = []
    A = s.append

    def wire(*pts, cls="sw"):
        A(f'<polyline class="{cls}" points="{" ".join(f"{x},{y}" for x, y in pts)}"/>')

    def dot(x, y):
        A(f'<circle class="dot" cx="{x}" cy="{y}" r="3.5"/>')

    def gnd(x, y):
        A(f'<path class="sw" d="M{x} {y}v6M{x - 10} {y + 6}h20M{x - 6} {y + 11}h12M{x - 2} {y + 16}h4"/>')

    def res_h(x0, x1, y, lab):
        wire((x0, y), (x1, y))
        A(f'<rect class="rs" x="{(x0 + x1) / 2 - 26}" y="{y - 8}" width="52" height="16" rx="2"/>')
        A(t((x0 + x1) / 2, y - 14, lab, "sl"))

    def res_v(x, y0, y1, lab, left=False):
        wire((x, y0), (x, y1))
        A(f'<rect class="rs" x="{x - 8}" y="{(y0 + y1) / 2 - 22}" width="16" height="44" rx="2"/>')
        A(t(x + (-14 if left else 14), (y0 + y1) / 2 + 4, lab, "sl", "end" if left else "start"))

    def tvs(x, y0, y1, lab, left=False):  # cathode at top (y0), anode at bottom
        m = (y0 + y1) / 2
        wire((x, y0), (x, y1))
        A(f'<path class="sym" d="M{x - 10} {m + 8}h20l-10 -16z"/>')
        A(f'<path class="sw" d="M{x - 12} {m - 8}h24M{x - 12} {m - 8}l-3 -4M{x + 12} {m - 8}l3 4"/>')
        A(t(x + (-18 if left else 18), m + 4, lab, "sl", "end" if left else "start"))

    def bjt(bx, by, pnp=False, mirror=False, lab=""):
        d = -1 if mirror else 1
        bar = bx + 18 * d
        A(f'<circle class="ring" cx="{bar + 8 * d}" cy="{by}" r="24"/>')
        wire((bx, by), (bar, by))
        A(f'<path class="sw" style="stroke-width:3" d="M{bar} {by - 14}v28"/>')
        cy_, ey = (by - 22, by + 22) if not pnp else (by + 22, by - 22)
        # collector and emitter legs end at x = bar + 18d
        wire((bar, by - 6 if not pnp else by + 6), (bar + 18 * d, cy_))
        wire((bar, by + 6 if not pnp else by - 6), (bar + 18 * d, ey))
        if pnp:  # arrow into the bar on the emitter
            ax, ay = bar + 5 * d, by - 8
            A(f'<path class="arr" d="M{ax} {ay}l{9 * d} -2l-4 -7z"/>')
        else:   # arrow out of the bar on the emitter
            ax, ay = bar + 17 * d, ey
            A(f'<path class="arr" d="M{ax} {ay}l{-9 * d} -2l4 -7z"/>')
        A(t(bar + 8 * d + (34 * d), by + 4, lab, "sl", "start" if d > 0 else "end"))
        return bar + 18 * d, cy_, ey  # leg x, collector y, emitter y

    def term(x, y, lab, right=False):
        A(f'<circle class="term" cx="{x}" cy="{y}" r="6"/>')
        A(t(x + (12 if right else -12), y + 4, lab, "st", "start" if right else "end"))

    # --- RX: Yellow -> IO49 ---
    A(t(30, 34, "Receive: Yellow → IO49 (inverting: invert_rx: false)", "sh", "start"))
    y = 170
    term(150, y, "Yellow  J1")
    wire((150, y), (330, y))
    dot(200, y); tvs(200, y, 250, "D1 SA15A", left=True); gnd(200, 250)
    res_h(225, 310, y, "R4 220k")
    dot(330, y); res_v(330, y, 250, "R6 68k", left=True); gnd(330, 250)
    lx, cy, ey = bjt(330, y, lab="Q4 2N3904")
    wire((lx, ey), (lx, 250)); gnd(lx, 250)
    wire((lx, cy), (lx, 110), (640, 110))
    dot(470, 110); res_v(470, 110, 50, "R8 10k")
    A(t(470, 40, "3V3", "st"))
    term(640, 110, "J2 RX → IO49", right=True)

    # --- TX: IO50 -> Green ---
    A(t(30, 314, "Transmit: IO50 → Green (non-inverting)", "sh", "start"))
    y = 470
    term(640, y, "J2 TX ← IO50", right=True)
    wire((640, y), (510, y))
    dot(600, y); res_v(600, y, 540, "R13 10k"); gnd(600, 540)
    res_h(520, 580, y, "R3 10k")
    dot(510, y); res_v(510, y, 540, "R11 47k", left=True); gnd(510, 540)
    lx, cy, ey = bjt(510, y, mirror=True, lab="Q3 2N3904")
    wire((lx, ey), (lx, 540)); gnd(lx, 540)
    wire((lx, cy), (lx, 420), (420, 420))
    res_h(330, 420, 420, "R1 10k")
    wire((330, 420), (300, 420))
    dot(300, 420); res_v(300, 420, 350, "R10 22k")
    px, pc, pe = bjt(300, 420, pnp=True, mirror=True, lab="Q1 2N3906")
    wire((px, pe), (px, 350))
    wire((140, 350), (300, 350))
    dot(px, 350)
    term(140, 350, "+12 V  J1")
    wire((px, pc), (px, 490), (100, 490))
    res_h(140, 240, 490, "R12 330 Ω 1 W")
    dot(170 - 50, 490)
    tvs(120, 490, 560, "D3 SA15A"); gnd(120, 560)
    term(100, 490, "Green  J1")

    # --- Power: +12 V -> U1 -> 5 V to the CrowPanel ---
    A(t(30, 614, "Power: +12 V → U1 → CrowPanel 5V_IN", "sh", "start"))
    y = 660
    term(140, y, "+12 V  J1")
    wire((140, y), (160, y))
    A(f'<path class="sw" d="M160 {y}' + "a7 7 0 0 1 14 0" * 4 + '"/>')
    A(t(188, y - 14, "L1 10 µH", "sl"))
    wire((216, y), (380, y))
    def cap(x, lab, left=False):  # electrolytic, + at the top
        dot(x, y)
        wire((x, y), (x, y + 32))
        A(f'<path class="sw" d="M{x - 12} {y + 32}h24M{x - 12} {y + 44}q12 -8 24 0"/>')
        wire((x, y + 40), (x, y + 70)); gnd(x, y + 70)
        A(t(x - 10, y + 24, "+", "sl"))
        A(t(x + (-18 if left else 18), y + 42, lab, "sl", "end" if left else "start"))

    cap(245, "C1 47 µF", left=True)
    dot(345, y)  # C3, ceramic
    wire((345, y), (345, y + 33))
    A(f'<path class="sw" d="M333 {y + 33}h24M333 {y + 41}h24"/>')
    wire((345, y + 41), (345, y + 70)); gnd(345, y + 70)
    A(t(327, y + 42, "C3 4.7 µF", "sl", "end"))
    A(f'<rect class="rs" x="380" y="{y - 30}" width="170" height="80" rx="4"/>')
    A(t(465, y - 14, "U1 TSR 2-2450", "sl"))
    A(t(395, y + 4, "1 +Vin", "sl", "start")); A(t(535, y + 4, "3 +Vout", "sl", "end"))
    A(t(465, y + 34, "2 GND", "sl"))
    wire((465, y + 50), (465, y + 70)); gnd(465, y + 70)
    wire((550, y), (640, y))
    cap(595, "C2 47 µF")
    term(640, y, "J3 +5 V → CrowPanel 5V_IN", right=True)

    # --- Status LED ---
    A(t(30, 814, "Status LED: IO3 and IO2 → J4 (common cathode)", "sh", "start"))
    for y, sig, ref, pin in ((860, "J2 G ← IO3", "R14 120 Ω", "J4 G"), (930, "J2 R ← IO2", "R15 120 Ω", "J4 R")):
        term(140, y, sig)
        wire((146, y), (330, y))
        res_h(180, 290, y, ref)
        A(t(330, y - 14, pin, "st"))
        wire((336, y), (520, y))
        term(330, y, "")
        A(f'<path class="sym" d="M416 {y - 11}v22l18 -11z"/>')
        wire((435, y - 12), (435, y + 12))
        wire((428, y - 16), (436, y - 26)); wire((438, y - 16), (446, y - 26))
        A(t(425, y + 28, "green" if y == 860 else "red", "sl"))
    wire((520, 860), (520, 930))
    dot(520, 895)
    wire((520, 895), (594, 895))
    A(t(600, 881, "J4 GND", "st"))
    wire((606, 895), (680, 895))
    term(600, 895, "")
    gnd(680, 895)
    return ('<svg viewBox="0 0 860 970" role="img" aria-label="Schematic: Yellow through R4 220k and R6 68k into '
            'Q4, whose collector with R8 10k to 3V3 drives IO49; IO50 through R3 drives Q3, which turns on PNP Q1 '
            'from +12 V through R12 330 ohm onto Green. The +12 V also feeds U1, a TSR 2-2450 regulator, through L1 with C1 and C3 at its input and C2 at its output, whose 5 V goes '
            'out on J3 to the CrowPanel. IO3 (green) and IO2 (red) drive a common-cathode LED on J4 through R14 and R15, 120 ohm each.">' + "\n".join(s) + "</svg>")


def main():
    errs = check()
    if errs:
        print("\n".join(errs))
        sys.exit(1)
    print(f"netlist check: {len(NETLIST)} nets, "
          f"{sum(len(p[2]) for p in PARTS.values())} pins, all joined, no shorts")
    page = (HERE / "page.html").read_text()
    page = page.replace("<!--SCHEMATIC-->", schematic()).replace("<!--PERFBOARD-->", perfboard())
    (HERE / "level_shifter.html").write_text(page)
    print("wrote", HERE / "level_shifter.html")


if __name__ == "__main__":
    main()
