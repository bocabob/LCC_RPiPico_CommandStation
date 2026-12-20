# OpenDccCLib proposal draft — U11, a placement hook for the interrupt functions

**Posted 2026-09-26 as [PR #17](https://github.com/JimKueneman/OpenDccCLib/pull/17)** from
`bocabob:feature/isr-placement-macro` (`1c16fc8`, on upstream `main` `364ae1d`, without the `[local U11]` markers). This is the upstream form of local hook U11 (`README.md`), bench-passed 2026-09-26
(`work_plan.md` Phase 10). Everything below the `---` is the description as posted, verbatim.

**Title:** Optional DCC_ISR_FUNC placement macro for the timer ISR paths

---

## Optional DCC_ISR_FUNC placement macro for the timer ISR paths

On MCUs that run code from flash through a cache, the 58 µs timer ISR and the RailCom one-shot ISR can stall on cache misses when the other core is busy in flash. RP2040/RP2350 (XIP) and ESP32 work this way.

**What I saw.** The command station is RP2350-based; a 7" status display runs on Core 0 and DCC on Core 1. With the display on:
- the 58 µs tick's longest run was 107 µs, and about 10,000 ticks in a run took 40-58 µs;
- the RailCom cutout's DELAY step was more than 10 µs late in about 8 % of cutouts, so S-9.3.2's 32 µs cutout start was sometimes exceeded.

With the display compiled out, the 40-58 µs ticks dropped to 76. The fix is to run the ISR path from RAM, and the library has no way for a port to ask for that.

**Proposal:** a function-like macro that a port can set in `dcc_user_config.h`, defaulting to nothing.
- **`dcc_types.h`**, after the user config is included:
  ```c
  #ifndef DCC_ISR_FUNC
  #define DCC_ISR_FUNC(func_name) func_name
  #endif
  ```
- **The functions the two ISRs run** are defined as `void DCC_ISR_FUNC(name)(args) {`:
  - `DccConfig_58us_timer_isr`, `DccConfig_railcom_oneshot_timer_isr`, `DccConfig_railcom_cutout_is_active`, and the encoder hooks `_main_on_packet_complete`, `_service_on_packet_complete`, `_railcom_cutout_begin_wrapper` (`dcc_config.c`);
  - `DccBitEncoder_tick_isr` and its static helpers `_set_bit_type`, `_tick_handle_data`, `_tick_handle_end_bit`;
  - `DccScheduler_on_packet_complete`;
  - `DccServiceModeCommon_ack_sample`, its static helpers `_ack_sample_elevated` and `_ack_sample_dropout`, and `DccServiceModeCommon_on_packet_complete`;
  - `DccRailcomCutout_begin`, `DccRailcomCutout_timer_isr`.
- **A Pico SDK port** then writes:
  ```c
  #define DCC_ISR_FUNC(func_name) __not_in_flash_func(func_name)
  ```
  (or the attribute it expands to, `__attribute__((section(".time_critical." #func_name)))`, if the library's `.c` files can't see the SDK headers). An ESP32 port would use `IRAM_ATTR`.

With the default, every build is byte-for-byte what it is today. The list is what I found by walking the call graph from both ISRs in the linker output, including the interface calls. With the macro set, every function reachable from either ISR lands in RAM.

**Bench** (RP2350, display on, 371,396 ticks and 6,911 cutouts). This is the macro set as above, plus the port's own ISR code moved to RAM; the port's timer interrupt handler is in RAM too:
- longest tick 107 µs → **16 µs**;
- ticks within 3 µs of the 58 µs grid 76 % → **99.7 %**;
- cutout DELAY step more than 10 µs late: about 8 % of cutouts → **none** (worst 3 µs); the other steps' worst is 6 µs, except one CH2 at 15 µs;
- RailCom window edges within about 2 µs of nominal on every recorded cutout;
- POM read-back, JMRI throttles and service-mode reads unchanged.

🤖 Generated with [Claude Code](https://claude.com/claude-code)
