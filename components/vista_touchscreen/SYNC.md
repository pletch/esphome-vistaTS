# Bus code shared with esphome-vistaECP-idf

The bus code is in its own repo, `honeywell-ecp-bus`, an ESP-IDF component both projects download when they
build. Neither needs the other. `ECP_BUS_REF` in `__init__.py` pins the commit used here, so a bus
change reaches this project only when the pin is updated.

To try a bus change, set `ecp_bus_path` in the YAML to a local copy of the repo.

## Code that follows vistaECP-idf

`vista_touchscreen.{h,cpp}`, `raw_dump.{h,cpp}`, `panel_decoder.{h,cpp}`, `aui_client.{h,cpp}`,
`event_text.{h,cpp}` and `__init__.py` are this repo's own. `aui_client` uses the
request framing, sequence bytes and reply matching (the sequence's low three bits) of vistaECP-idf's `aui_manager.cpp`. `panel_decoder` follows the F7 rules of vistaECP-idf's
`packet_dispatcher.cpp` (frame layout, 3-digit zones from the text) and
`partition_manager.cpp` (which flags may open a zone, LOBAT is not a fault,
alarm held across a rotating display) in a smaller form; a fix to those rules
there should be checked against it here. `tests/run.sh` replays frames through it.

## Sync log, from when each repo had its own copy

| Date | Direction | vistaECP-idf commit | Files | Change |
|---|---|---|---|---|
| 2026-12-13 | vistaECP → vistaTS | `3a14779` | all | initial copy |
| 2026-12-14 | vistaECP → vistaTS | `beee227` | `vista_bus.*`, `ecp_prot_*.h` | `set_line_inversion()` (`invert_rx`, `invert_monitor`) for inverting interfaces (the BJT level shifter). vistaTS passes `invert_monitor` true, as it has no monitor UART. |
| 2026-12-23 | both | `6e609b1` | `ecp_protocol.cpp` | `dispatch_ext_fb()`: no reply is read when the receiver's address byte never comes, and the wait ends early once the panel has sent another poll. Was a false "FB RF packet checksum failed". |
| 2026-12-23 | vistaECP → vistaTS | `556bce4` | `ecp_protocol.cpp`, `vista_bus.*` | The path from the panel's edge to the pulse byte runs from internal RAM: `gpio_isr_handler()` no longer reads the pin, and `send_pulse_byte_on_edge()` replaces `load_pulse_byte()` (vistaTS `b7ff9a4`, vistaECP-idf `0b7ff77`). `set_baud_fast()` moved to `vista_bus.cpp`, also in internal RAM. |
| 2026-12-29 | both | `e50de8f` | all 13 | Made identical. To vistaECP: `dispatch_f6()` drops stray bytes received while sending and looks for the echo until the wait ends; `SendStats`; `send_pending()`. To vistaTS: the expander decoding of `a177e61`, `716aa09` and `8a14bed`, and `wake_receiver()`. Constants and types only vistaECP uses moved out of `constants.h`, `helper_structs.h` and `helper_enums.h`. |

Since 2026-12-29 the history is in `honeywell-ecp-bus`.
