# Issue #3 — RailCom cutout is armed from the middle of the packet end bit

Posted 2026-09-19 as [issue #3](https://github.com/JimKueneman/OpenDccCLib/issues/3). Everything below the `---` is
the body as posted, verbatim. There is no patch: the right fix is a design choice, so this is written as an issue.

**Title:** RailCom cutout starts half a bit early: the packet's end bit is truncated on every packet

---

## Symptom

With the RailCom cutout enabled (`DCC_COMPILE_RAILCOM`, `railcom_cutout_begin` wired) an ESU decoder on an
RP2350 command station rejected every main-track packet: the headlight (F0) stayed off, and it came on when
the cutout was compiled out. The decoder never answered because it never accepted a packet. The decoder itself
was fine: the lamp works from LokProgrammer, and CV29 = 14 and CV1 = 100 read back as expected.

## Analysis

`_tick_handle_end_bit()` (`dcc_bit_encoder.c`) arms the cutout with `railcom_cutout_begin()`. On this port the
bit encoder's state machine runs on the tick that *begins* a bit's second half (it has to, so the next bit type
is chosen in time), so the cutout timer is armed from the **middle** of the packet end bit rather than from its
last edge.

With the default `DCC_RAILCOM_CUTOUT_START_DELAY_US` (26 us, `dcc_defines.h`) the bridge is braked 26 us into
the end bit's second half. That leaves a 26 us half-bit where S-9.1 requires 52-64 us: a malformed end bit on
every packet, which a strict decoder rejects.

## Workaround in use

```c
.railcom_cutout_start_delay_us = DCC_RAILCOM_CUTOUT_START_DELAY_US + DCC_ONE_BIT_HALF_PERIOD_US,   // 26 + 58 = 84 us
```

This lands T_CS 26 us after the end bit's real last edge. Channel 1, Channel 2 and T_CE are all measured from
the actual cutout start, so they stay per RCN-217 Table 1. With it the decoder accepts the packets, the
headlight comes on, and a real RailCom burst is visible inside the cutout (Channel 1 group about 80 us in, gap,
Channel 2 group).

## Suggested directions

1. Arm the cutout timer one half-bit later, at the end of the end bit's second half.
2. Or fold the half-bit into the default, so `DCC_RAILCOM_CUTOUT_START_DELAY_US` really is measured from the end
   bit's last edge, as its name and the spec suggest.

Which is right depends on how the reference ports time the end bit. This was only tested on an RP2350 port
(output stage braked from the timer callback, 58 us shared tick), so a port that gates the output in hardware
may not see this at all.

Related pull requests (separate): RailCom code-word / POM / begin_cutout fixes, and service-mode fixes.
