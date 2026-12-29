# Bus code shared with esphome-vistaECP-idf

These files are copies of `components/vista_alarm_panel/` in
[esphome-vistaECP-idf](https://github.com/pletch/esphome-vistaECP-idf). The two
repos are kept in step **by hand**: a bus fix made in either repo is applied to the
other and recorded below.

They live at the top level of this component, not in a subfolder, because ESPHome
only compiles source files directly in a component's folder.

## Copied files

All 13 are identical in both repos, with no local changes, since 2026-12-29:
`vista_bus.{h,cpp}`, `ecp_protocol.{h,cpp}`, `protocol_base.h`,
`ecp_prot_vista20P.h`, `ecp_prot_vistaSE.h` (not compiled unless
`LEGACY_SE_PROTOCOL` is defined), `helper_structs.h`, `helper_enums.h`,
`helper_funcs.{h,cpp}`, `constants.h` and `expander_map.h`.

vistaECP-idf keeps the constants and types only it uses in `app_constants.h` and
`app_structs.h`. Those are not copied.

This is the first step toward one shared bus component, kept in its own folder
in the vistaECP-idf repo, which would replace these copies.

## This repo's own files

`vista_touchscreen.{h,cpp}`, `raw_dump.{h,cpp}`, `panel_decoder.{h,cpp}`, `aui_client.{h,cpp}`,
`event_text.{h,cpp}` and `__init__.py` are not copies. `aui_client` uses the
request framing, sequence bytes and reply matching (the sequence's low three bits) of vistaECP-idf's `aui_manager.cpp`. `panel_decoder` follows the F7 rules of vistaECP-idf's
`packet_dispatcher.cpp` (frame layout, 3-digit zones from the text) and
`partition_manager.cpp` (which flags may open a zone, LOBAT is not a fault,
alarm held across a rotating display) in a smaller form; a fix to those rules
there should be checked against it here. `tests/run.sh` replays frames through it.

## Policy

- **Copy byte-for-byte.** The expander, RF receiver and LRR emulation in these
  files stay in, dormant: they run only when the owning component enables them
  (`add_emulated_expander()`, `emulate_rfr()`, `emulate_lrr()`), and
  `vista_touchscreen` never does. Leaving them in keeps `diff` between the repos
  down to real fixes.
- **No local changes.** What only one project needs goes in the shared files too
  if it is harmless to the other, or in that project's own files if not.
- **Checking for drift:**
  ```sh
  cd components/vista_touchscreen
  for f in vista_bus.h vista_bus.cpp ecp_protocol.h ecp_protocol.cpp protocol_base.h \
           ecp_prot_vista20P.h ecp_prot_vistaSE.h helper_structs.h helper_enums.h \
           helper_funcs.h helper_funcs.cpp constants.h expander_map.h; do
    diff -q "$f" ../../../esphome-vistaECP-idf/components/vista_alarm_panel/"$f"
  done
  ```
  No output means the copies match.

## Sync log

| Date | Direction | vistaECP-idf commit | Files | Change |
|---|---|---|---|---|
| 2026-12-13 | vistaECP → vistaTS | `3a14779` | all | initial copy |
| 2026-12-14 | vistaECP → vistaTS | `beee227` | `vista_bus.*`, `ecp_prot_*.h` | `set_line_inversion()` (`invert_rx`, `invert_monitor`) for inverting interfaces (the BJT level shifter). vistaTS passes `invert_monitor` true, as it has no monitor UART. |
| 2026-12-23 | both | `6e609b1` | `ecp_protocol.cpp` | `dispatch_ext_fb()`: no reply is read when the receiver's address byte never comes, and the wait ends early once the panel has sent another poll. Was a false "FB RF packet checksum failed". |
| 2026-12-23 | vistaECP → vistaTS | `556bce4` | `ecp_protocol.cpp`, `vista_bus.*` | The path from the panel's edge to the pulse byte runs from internal RAM: `gpio_isr_handler()` no longer reads the pin, and `send_pulse_byte_on_edge()` replaces `load_pulse_byte()` (vistaTS `b7ff9a4`, vistaECP-idf `0b7ff77`). `set_baud_fast()` moved to `vista_bus.cpp`, also in internal RAM. |
| 2026-12-29 | both | `e50de8f` | all 13 | Made identical. To vistaECP: `dispatch_f6()` drops stray bytes received while sending and looks for the echo until the wait ends; `SendStats`; `send_pending()`. To vistaTS: the expander decoding of `a177e61`, `716aa09` and `8a14bed`, and `wake_receiver()`. Constants and types only vistaECP uses moved out of `constants.h`, `helper_structs.h` and `helper_enums.h`. |
