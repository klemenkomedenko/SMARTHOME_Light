# RTL review and regression results

Validated on 2026-11-29 with Questa Lattice OEM Edition 2025.2, supplied with
Radiant 2026.1. Existing local edits and vendor-project deletions were preserved.

## Update 2027-01-01

Checked with GHDL (`--std=08`; the RTL also compiles as VHDL-93), not with Questa
or Radiant. All five suites below pass.

- Blinds: relays stay off for `g_dly_timer` beats (1.6 s) before homing starts, so
  re-initialising a blind that is moving down no longer reverses it at once. This
  pause also applies after reset.
- Arbiter: an unfinished frame is dropped after `g_RX_TIMEOUT_MS` (20 ms) without a
  byte. Before, the next frames were read as its data and could write other blinds
  and relays. This replaces the "no packet timeout" remark at the end of this file.

## Wall buttons, 2027-01-01

Checked with GHDL only; all six suites pass and the RTL also compiles as VHDL-93.
Not built in Radiant and not tried on a board.

[wall_buttons_tb.vhd](wall_buttons_tb.vhd) checks every button on its own relay, and the OR with
UART control. Up and down of one blind can be on together; there is no interlock.

## Opening after a restart, 2027-01-02

Checked with GHDL only; all six suites pass. Not built in Radiant and not tried on a board.

- The opening lasted `g_timer` (60 s) even when the travel limit was longer, so a slow blind
  stopped before it was open. It now lasts for the longer of the two.
- A command sent during the opening and closing was kept and started the blind afterwards.
  It is now dropped.

## Shorter motor pause, 2027-01-02

`g_dly_timer` in `top.vhd` went from 800 to 250 beats, so the pause after a stop is 0.5 s, not
1.6 s; the sections above give the old time. Checked with GHDL only; all six suites pass.
Time from a command in the `blinds` registers to the relay, with the real pause lengths:

| Command | 800 beats | 250 beats |
| --- | --- | --- |
| Blind standing for 2 s | under 1 ms | under 1 ms |
| 0.3 s after a stop, same or other direction | 1.3 s | 0.2 s |
| 0.1 s after the restart run | 1.5 s | 0.4 s |

Not built in Radiant and not tried with a motor.

## Wrong circuit from LSE, 2027-01-02

On the board the blinds only closed: the opening after a restart was skipped and UP did
nothing. The RTL simulated correctly, but the netlist from Radiant 2026.2 LSE cleared the travel
timer outside the moving states. `blinds.vhd` now assigns the timer in a single case statement.

Checked with Icarus Verilog and simple models of the Lattice cells, with one timer step per
clock: the old netlist fails like the board (blind 1), the new one opens and closes fully and
follows UP and DOWN on all nine blinds. The RTL suites cannot find this kind of fault, so after
a change to `blinds.vhd` also check the board or the netlist (`impl_1/blinds_impl_1.vm`).

## Fixes

- [Top-level read decode](../rtl/top.vhd): replaced the fixed 11-blind/4-relay
  mapping with a mapping derived from the instance-count generics. The old
  mapping returned incorrect relay data with the current 9/10 defaults and
  failed elaboration with smaller arrays. Added address-map bounds checking.
- [Arbiter](../rtl/arbiter/arbiter.vhd): increment the address for each read byte,
  extend read count/length to nine bits for 256-byte transfers, and capture
  address/length only on valid RX data. Removed duplicate sensitivity entries.
- [Blinds](../rtl/blinds/blinds.vhd): prevent travel timer wraparound and endpoint
  relay pulses, handle a lowered travel limit with `>=`, count movement beats
  in the initial command states, and suppress new relay activation when disabled.
  Added timer/address bounds and the missing timer-limit sensitivity entry.
- [UART](../rtl/uart/uart.vhd): corrected inclusive RX countdown and start-bit
  center timing; added explicit two-flop synchronization, false-start validation,
  center-of-stop validation, and idle recovery after a framing error/break.
  Completed RX sensitivity list. Requests during TX no longer restart its counter.
  The supported minimum is now explicitly 16 system clocks per bit.

No relay protocol change: writing bit 0 as one **toggles** a light; zero does
nothing. Blinds command writes remain set/clear, including endpoint auto-clear.

## Running the tests

Run [run_regression.ps1](run_regression.ps1) in PowerShell. Its `SimulatorBin`
parameter selects the directory containing the Questa executables; the default
is the installed Radiant 2026.1 simulator. Local script execution must be permitted
by the terminal's execution policy. A valid simulator license is required.

The runner creates a unique temporary build directory, prints its path, retains
transcripts there, and leaves the existing simulation library/waveforms untouched.
Compilation failures, assertion failures, or missing PASS messages fail the run.
[regression.do](regression.do) supplies failure-aware simulator control.

**Do not add the behavioral clock models in
[top_regression_tb.vhd](top_regression_tb.vhd) to the synthesis project.**

## Results

All seven RTL sources and the new testbenches compile with **0 errors, 0 warnings**.
All five simulation suites pass:

| Suite | Checked behavior |
| --- | --- |
| Beat | Exact divide-by-10 period, pulse width, reset |
| Arbiter | Three-byte write; 1-, 3-, 256-byte reads; busy handshake; address wrap |
| Blinds | Initialization/open/close sequence, endpoint command clearing, release, changed limit, zero limit, consecutive beats, disable/reset, no simultaneous direction outputs during tested scenarios |
| UART | All 256 values independently driven/decoded at divisors 16, 30, 156; back-to-back RX; false start; invalid stop/break recovery; requests while TX busy |
| Top | 9-blind/10-relay and 2-blind/3-relay configurations; every relay with one-hot readback; timer-byte readback; unmapped read; bursts across all register blocks |

The initial RTL failed burst-read, endpoint-relay, and UART tests; the small
top-level configuration failed elaboration due to out-of-range array accesses.
The final run passes all of these checks.

Top-level simulation still reports 22 numeric comparison metavalue warnings at
time zero, before reset propagates to the address bus. They do not recur after
initialization. The other four suites report no runtime warnings.

## Not hardware sign-off

- No fresh synthesis, place-and-route, timing closure, resource comparison, formal
  proof, CDC report, or physical motor test was performed. Simulator compilation
  is not synthesis. Synchronizer recognition/placement must be checked in Radiant.
- The user confirmed the hardware system clock is **18 MHz**, matching the
  `g_CLK_FREQ` default. At 115200 baud the UART uses 156 clocks per bit, or about
  115385 baud (+0.16%); the 500 Hz beat divides evenly at 36000 clocks. This
  resolves the frequency assumption for this review. However, the saved
  PLL of this project (`radiant/clk_pll`) specifies 18 MHz while the PLL of an older
  `radiant_2` project, which is not in this repository, specifies 45 MHz, and the
  newest generated project references missing clock IP. Ensure the actual
  selected Radiant project/PLL is the 18 MHz configuration before deployment.
- The newest generated project references missing clock IP and older generated
  lists contain paths to another workspace. Existing build reports cannot certify
  the current RTL. Select/repair the intended Radiant project before deployment.
- The top test uses ideal behavioral clock/lock models. It does not validate PLL
  primitives, lock loss, external oscillator accuracy, baud mismatch, or jitter.
- Existing zero-threshold `UP_WAIT`/`DOWN_WAIT` behavior is preserved. These are
  effectively immediate command states, not a configurable press-duration delay.
  Confirm desired short-press/long-press semantics and physical reversal dead-time.
  The stop-delay and homing-delay states remain, but relay mechanics are untested.
- Commands retained through disable/re-enable, mid-frame reset, malformed or
  truncated UART commands, write terminator validation, and exhaustive FSM paths
  are not covered. The arbiter consumes a write
  terminator without checking its value.
- Timer limits are written as two independent bytes: configure while disabled;
  this change does not introduce atomic live timer updates.