# blinds

Drives the up and down relays of one blind and keeps track of its position by time.

Source: [blinds.vhd](blinds.vhd)

## Generics

| Name | Type | Default | Description |
| --- | --- | --- | --- |
| `g_timer` | integer | 100 | Shortest opening after a restart, in beats |
| `g_dly_timer` | integer | 50 | Relay pause, in beats |
| `N_BASE_ADDR` | integer | 0 | First of the five registers of this blind |

## Ports

| Name | Direction | Type | Description |
| --- | --- | --- | --- |
| `i_clk` | in | std_logic | Clock |
| `i_rst` | in | std_logic | Asynchronous reset, active high |
| `i_beat` | in | std_logic | Step pulse from `beat` |
| `i_addr` | in | std_logic_vector(7 downto 0) | Register address |
| `i_we` | in | std_logic | Write enable |
| `i_wdata` | in | std_logic_vector(7 downto 0) | Write data |
| `o_rdata` | out | std_logic_vector(7 downto 0) | Read data; zero for addresses of other blocks |
| `o_relay_up` | out | std_logic | Up relay |
| `o_relay_down` | out | std_logic | Down relay |

## Behavior

1. **Setup.** The blind waits until its setup register is 1 and its relays have been off for
   `g_dly_timer` beats.
2. **Restart run.** It opens for the travel limit, or for `g_timer` beats if that is longer,
   pauses, and closes for the travel limit. Commands that arrive before the closing ends are
   dropped. After this the position is known.
3. **Commands.** The blind moves while its up or down register is 1, and stops when the
   register is cleared. It stops by itself at the end of the travel and clears the command.
4. **Pause.** Every movement is followed by a pause of `g_dly_timer` beats.

`top` sets `g_timer` to 30000 (60 s) and `g_dly_timer` to 250 (0.5 s).

Writing 0 to the setup register stops the blind. Setting it to 1 again repeats the restart
run. The position does not include movements made with the
[wall buttons](../../../../docs/wall-buttons.md).
