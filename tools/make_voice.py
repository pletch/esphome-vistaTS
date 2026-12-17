#!/usr/bin/env python3
"""Speak the screen's fixed phrase list with Google Cloud Text-to-Speech.

The phrases are generated once, here, and stored on the screen; the screen never needs the
internet to speak (PLAN.md, spoken announcements). Each phrase becomes a 16 kHz, 16-bit mono WAV,
the format the screen plays.

The credential is read from a file (default ~/.config/vista-ts/google-tts-key), never printed or
written anywhere else. Either:
  - an API key ("AIza..."), sent in the X-Goog-Api-Key header, never in the URL; or
  - a service account JSON file, as Home Assistant's Google Cloud integration uses. That needs the
    google-auth package (pip install google-auth requests) in the Python that runs this.

  tools/make_voice.py voices [--filter en-US]          list voice names
  tools/make_voice.py speak VOICE [VOICE ...] [--out DIR]
                                                     every phrase in each voice, plus ALL-<voice>.wav
                                                     with all of them in a row for listening
  tools/make_voice.py try VOICE TEXT [TEXT ...] [--rate R] [--out DIR]
                                                     other wordings, to hear how they come out:
                                                     01.wav, 02.wav, ... and ALL.wav, in that order
  tools/make_voice.py build VOICE [--only N ...]     the screen's clips, in ui/voice/: silence trimmed,
                                                     peaks evened out; the firmware embeds them.
                                                     --only remakes just those phrases (1 = the first),
                                                     leaving the other clips as they are
"""

import argparse
import array
import base64
import io
import json
import os
import re
import sys
import urllib.error
import urllib.request
import wave

API = "https://texttospeech.googleapis.com/v1"
RATE = 16000

# The plan's list (PLAN.md, "Spoken announcements"). Zones are never spoken.
PHRASES = [
    "Armed away",
    "Armed stay",
    "Armed night",
    "Armed instant",
    "Armed max",
    "Exit now",
    "System disarmed.",
    "Ready to arm",
    "Not ready",
    "Entry delay. Disarm now.",
    "Fire. Fire.",
    "Carbon monoxide. Leave now.",
    "Burglary alarm",
    "Panic alarm",
    "Alarm cancelled",
    "Sounders silenced",
]


def read_key(path):
    """The request headers that authenticate: an API key's, or a service account's token."""
    path = os.path.expanduser(path)
    try:
        with open(path, encoding="utf-8") as f:
            key = f.read().strip()
    except OSError as e:
        sys.exit(f"Can't read the credential file {path}: {e.strerror}")
    if not key:
        sys.exit(f"The credential file {path} is empty")
    if not key.startswith("{"):
        return {"X-Goog-Api-Key": key}
    try:
        from google.auth.transport.requests import Request
        from google.oauth2 import service_account
    except ImportError:
        sys.exit("A service account file needs google-auth: pip install google-auth requests")
    try:
        creds = service_account.Credentials.from_service_account_info(
            json.loads(key), scopes=["https://www.googleapis.com/auth/cloud-platform"]
        )
        creds.refresh(Request())
    except Exception as e:  # noqa: BLE001 - say why, without the file's contents
        sys.exit(f"The service account couldn't sign in: {type(e).__name__}: {e}")
    return {"Authorization": f"Bearer {creds.token}"}


def call(key, path, body=None):
    req = urllib.request.Request(
        f"{API}/{path}",
        data=None if body is None else json.dumps(body).encode(),
        headers={**key, "Content-Type": "application/json"},
        method="GET" if body is None else "POST",
    )
    try:
        with urllib.request.urlopen(req, timeout=30) as r:
            return json.load(r)
    except urllib.error.HTTPError as e:
        # Google's error text says what is wrong (API not enabled, key restricted); it never
        # contains the key.
        try:
            msg = json.load(e).get("error", {}).get("message", "")
        except ValueError:
            msg = ""
        sys.exit(f"Google answered {e.code}: {msg or e.reason}")


def slug(i, text):
    return f"{i:02d}-" + re.sub(r"[^a-z]+", "_", text.lower()).strip("_")


def speak_one(key, voice, text, rate=1.0):
    lang = "-".join(voice.split("-")[:2])
    out = call(
        key,
        "text:synthesize",
        {
            "input": {"text": text},
            "voice": {"languageCode": lang, "name": voice},
            "audioConfig": {"audioEncoding": "LINEAR16", "sampleRateHertz": RATE, "speakingRate": rate},
        },
    )
    data = base64.b64decode(out["audioContent"])
    # LINEAR16 comes back as a WAV file; keep only its samples.
    with wave.open(io.BytesIO(data)) as w:
        if w.getframerate() != RATE or w.getnchannels() != 1 or w.getsampwidth() != 2:
            sys.exit(f"Unexpected audio from Google: {w.getframerate()} Hz, {w.getnchannels()} ch")
        return w.readframes(w.getnframes())


def write_wav(path, frames):
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(frames)


def tidy(frames):
    """Trim leading and trailing silence (30 ms kept) and scale the peak to -1 dBFS."""
    s = array.array("h")
    s.frombytes(frames)
    peak = max(abs(x) for x in s) or 1
    loud = [i for i, x in enumerate(s) if abs(x) > peak * 0.02]
    pad = RATE * 30 // 1000
    s = s[max(0, loud[0] - pad) : min(len(s), loud[-1] + pad)]
    gain = 0.89 * 32767 / peak
    return array.array("h", (max(-32768, min(32767, int(x * gain))) for x in s)).tobytes()


VOICE_MD = """# Spoken phrases

The screen's spoken announcements: 16 kHz, 16-bit mono WAV files, embedded in the firmware by
`vista_ts_ui`'s `voice:` option.

## Where they come from

- **AI-generated speech, not recordings of a person.** They were synthesized with Google Cloud
  Text-to-Speech, using the prebuilt voice `{voice}`.
- Google's terms treat generated output as the customer's ("Generated Output is Customer Data";
  Google "does not assert any ownership rights" in it, Service Specific Terms, section 20(a)). The
  clips are distributed under the same terms as the rest of this repository. The voice itself, the
  model that spoke them, remains Google's; nothing here is that model.
- They aren't meant as training data for a speech model. Google's terms don't allow generated
  output to be used that way.
- Honeywell and Resideo keypads aren't the source of any of this audio.

## Remaking them

`tools/make_voice.py` makes them again with your own Google Cloud credentials, in this voice or
another one:

- `tools/make_voice.py build {voice}` remakes every clip.
- `--only N` remakes only the phrases named (1 = the first).
- `tools/make_voice.py try {voice} "text" ...` makes test takes in `captures/` to compare wordings.

Each clip has its silence trimmed and its peak at -1 dBFS. A take can differ a little each time
it is made, so a clip may also be a hand-picked take from `try`; phrase 7, "System disarmed.",
is one.

The file number is the phrase's place in the firmware's list (`Annunciator::Phrase`), so keep the
order of `PHRASES` in the script and that enum the same.
"""


def build(key, voice, out, only=None):
    os.makedirs(out, exist_ok=True)
    for f in os.listdir(out):
        if f.endswith(".wav") and (not only or int(f[:2]) in only):
            os.remove(os.path.join(out, f))
    total = 0
    for i, text in enumerate(PHRASES, 1):
        if only and i not in only:
            continue
        frames = tidy(speak_one(key, voice, text))
        write_wav(os.path.join(out, slug(i, text) + ".wav"), frames)
        total += len(frames)
    with open(os.path.join(out, "VOICE.md"), "w", encoding="utf-8") as f:
        f.write(VOICE_MD.format(voice=voice))
    print(f"{voice}: {len(PHRASES)} clips in {out}, {total / 2 / RATE:.1f} s, {total // 1024} KB")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--key-file", default="~/.config/vista-ts/google-tts-key")
    sub = ap.add_subparsers(dest="cmd", required=True)
    v = sub.add_parser("voices")
    v.add_argument("--filter", default="en-US")
    s = sub.add_parser("speak")
    s.add_argument("voice", nargs="+")
    here = os.path.dirname(os.path.abspath(__file__))
    s.add_argument("--out", default=os.path.join(here, "..", "captures", "voice-samples", "google"))
    t = sub.add_parser("try")
    t.add_argument("voice")
    t.add_argument("text", nargs="+")
    t.add_argument("--rate", type=float, default=1.0, help="speaking rate, 0.25 to 2.0")
    t.add_argument("--out", default=os.path.join(here, "..", "captures", "voice-samples", "try"))
    b = sub.add_parser("build")
    b.add_argument("voice")
    b.add_argument("--out", default=os.path.join(here, "..", "ui", "voice"))
    b.add_argument("--only", type=int, nargs="+", help="phrase numbers to remake (1 = the first)")
    args = ap.parse_args()
    key = read_key(args.key_file)

    if args.cmd == "voices":
        for vo in sorted(call(key, "voices")["voices"], key=lambda x: x["name"]):
            if args.filter in vo["name"]:
                print(f'{vo["name"]:32} {vo["ssmlGender"].lower()}')
        return

    if args.cmd == "try":
        os.makedirs(args.out, exist_ok=True)
        gap = b"\0\0" * int(RATE * 0.8)
        allframes = b""
        for i, text in enumerate(args.text, 1):
            frames = tidy(speak_one(key, args.voice, text, args.rate))
            write_wav(os.path.join(args.out, f"{i:02d}.wav"), frames)
            allframes += frames + gap
            print(f"{i:02d}.wav  {text!r}")
        write_wav(os.path.join(args.out, "ALL.wav"), allframes)
        return

    if args.cmd == "build":
        build(key, args.voice, os.path.abspath(args.out), set(args.only or []))
        return

    gap = b"\0\0" * int(RATE * 0.7)
    os.makedirs(args.out, exist_ok=True)
    for voice in args.voice:
        d = os.path.join(args.out, voice)
        os.makedirs(d, exist_ok=True)
        allframes = b""
        for i, text in enumerate(PHRASES, 1):
            frames = speak_one(key, voice, text)
            write_wav(os.path.join(d, slug(i, text) + ".wav"), frames)
            allframes += frames + gap
        write_wav(os.path.join(args.out, f"ALL-{voice}.wav"), allframes)
        print(f"{voice}: {len(PHRASES)} phrases, {len(allframes) / 2 / RATE:.1f} s")


if __name__ == "__main__":
    main()
