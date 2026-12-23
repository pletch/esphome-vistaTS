# Bus code shared with esphome-vistaECP-idf

These files are copies of `components/vista_alarm_panel/` in
[esphome-vistaECP-idf](https://github.com/pletch/esphome-vistaECP-idf). The two
repos are kept in step **by hand**: a bus fix made in either repo is applied to the
other and recorded below.

They live at the top level of this component, not in a subfolder, because ESPHome
only compiles source files directly in a component's folder.

## Copied files

Source commit: `beee227` (idf branch, "Add invert_rx and invert_monitor options
for inverting interfaces"), synced 2026-12-14: `vista_bus.*` and `ecp_prot_*.h`.
Previously `500392a` and `3a14779`.

| File | Local changes |
|---|---|
| `vista_bus.h` / `vista_bus.cpp` | `vista_bus.h`: `SendStats`, counters filled by `dispatch_f6()`; `send_pending()` (`// vistaTS:`). Not needed in vistaECP-idf. |
| `ecp_protocol.h` | none |
| `ecp_protocol.cpp` | `dispatch_f6()`: stray bytes received while sending are dropped, and the echo is looked for until the wait ends; they are counted in `SendStats` (`// vistaTS:`). Safe for vistaECP-idf too; not applied there. |
| `protocol_base.h` | none |
| `ecp_prot_vista20P.h` | `check_send_q_impl()`: only keys merge with keys, never an AUI query with keys or another query (`// vistaTS:`). Safe for vistaECP-idf too, and needed there if it sends keys from its AUI address; not applied there. |
| `ecp_prot_vistaSE.h` | none (not compiled unless `LEGACY_SE_PROTOCOL` is defined) |
| `helper_structs.h`, `helper_enums.h` | none |
| `helper_funcs.h` / `helper_funcs.cpp` | none |
| `constants.h` | none |
| `expander_map.h` | none |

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
- **If a local change is unavoidable,** keep it minimal, mark it with a
  `// vistaTS:` comment, and list it in the table above.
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
| 2026-12-23 | both | uncommitted | `ecp_protocol.cpp` | `dispatch_ext_fb()`: no reply is read when the receiver's address byte never comes, and the wait ends early once the panel has sent another poll. Was a false "FB RF packet checksum failed". |
| 2026-12-23 | vistaECP → vistaTS | `556bce4` | `ecp_protocol.cpp`, `vista_bus.*` | The path from the panel's edge to the pulse byte runs from internal RAM: `gpio_isr_handler()` no longer reads the pin, and `send_pulse_byte_on_edge()` replaces `load_pulse_byte()` (vistaTS `b7ff9a4`, vistaECP-idf `0b7ff77`). `set_baud_fast()` moved to `vista_bus.cpp`, also in internal RAM. |
