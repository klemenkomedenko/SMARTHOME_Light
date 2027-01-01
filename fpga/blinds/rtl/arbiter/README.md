# arbiter

Turns UART command frames into register reads and writes. The frames are described in
[the UART protocol](../../../../docs/uart-protocol.md).

Source: [arbiter.vhd](arbiter.vhd)

![Ports of arbiter](arbiter.svg)

## Generics

| Name | Type | Default | Description |
| --- | --- | --- | --- |
| `g_RX_TIMEOUT_CYCLES` | positive | 360_000 | Longest gap inside a received frame, 20 ms at 18 MHz |

## Ports

| Name | Direction | Type | Description |
| --- | --- | --- | --- |
| `i_clk` | in | std_logic | Clock |
| `i_rst` | in | std_logic | Asynchronous reset, active high |
| `o_addr` | out | std_logic_vector(7 downto 0) | Output address bus |
| `o_we` | out | std_logic | Output write enable signal |
| `o_wdata` | out | std_logic_vector(7 downto 0) | Output write data bus |
| `i_rdata` | in | std_logic_vector(7 downto 0) | Input read data bus |
| `i_uart_rx_data` | in | std_logic_vector(7 downto 0) | Input UART received data bus |
| `i_uart_rx_vld` | in | std_logic | Input UART received data valid signal |
| `o_uart_tx_data` | out | std_logic_vector(7 downto 0) | Output UART transmit data bus |
| `o_uart_tx_vld` | out | std_logic | Output UART transmit data valid signal |
| `i_uart_tx_busy` | in | std_logic | Input UART transmit busy signal |

## States

| State | What it does |
| --- | --- |
| `IDLE`, `WAIT_CMD` | Wait for `4B` (write) or `B4` (read) |
| `WADDR`, `WLEN` | Take the start address and the length of a write |
| `WDATA` | Write each byte and increment the address |
| `WEOP` | Take one closing byte; its value is not checked |
| `RADDR`, `RLEN` | Take the start address and the length of a read |
| `RRPLY` | Send the reply header `87` |
| `RDATA` | Send one register byte and increment the address |
| `REOP` | Send the closing `6D` |
| `WAIT_BUSY_ACT`, `WAIT_BUSY`, `REOP_WAIT_BUSY_ACT`, `REOP_WAIT_BUSY` | Wait until the UART has taken and sent the byte |

A frame that stops for longer than `g_RX_TIMEOUT_CYCLES` is dropped. `top` sets 20 ms (`g_RX_TIMEOUT_MS`). Bytes that
were already written stay written.

The diagram shows the main path. It is older than the `..._BUSY_ACT` and `REOP_WAIT_...` states.

![State machine of the arbiter](fsm_arbiter_00.svg)
