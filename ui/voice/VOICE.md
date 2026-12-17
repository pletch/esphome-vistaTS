# Spoken phrases

The screen's spoken announcements: 16 kHz, 16-bit mono WAV files, embedded in the firmware by
`vista_ts_ui`'s `voice:` option.

## Where they come from

- **AI-generated speech, not recordings of a person.** They were synthesized with Google Cloud
  Text-to-Speech, using the prebuilt voice `en-US-Chirp3-HD-Aoede`.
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

- `tools/make_voice.py build en-US-Chirp3-HD-Aoede` remakes every clip.
- `--only N` remakes only the phrases named (1 = the first).
- `tools/make_voice.py try en-US-Chirp3-HD-Aoede "text" ...` makes test takes in `captures/` to compare wordings.

Each clip has its silence trimmed and its peak at -1 dBFS. A take can differ a little each time
it is made, so a clip may also be a hand-picked take from `try`; phrase 7, "System disarmed.",
is one.

The file number is the phrase's place in the firmware's list (`Annunciator::Phrase`), so keep the
order of `PHRASES` in the script and that enum the same.
