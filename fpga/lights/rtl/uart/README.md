# uart

UART receiver and transmitter, 8 data bits, no parity, 1 stop bit.

Source: [uart.vhd](uart.vhd)

![Ports of uart](uart.svg)

## Generics

| Name | Type | Default | Description |
| --- | --- | --- | --- |
| `g_CLK_FREQ` | positive | 30_000_000 | Clock frequency in Hz |
| `g_BAUD_RATE` | positive | 1_000_000 | Baud rate |

## Ports

| Name | Direction | Type | Description |
| --- | --- | --- | --- |
| `i_clk` | in | std_logic | Clock |
| `i_rst` | in | std_logic | Asynchronous reset, active high |
| `i_rx` | in | std_logic | Serial input, 8N1, lowest bit first |
| `o_tx` | out | std_logic | Serial output, 8N1, lowest bit first |
| `o_rx_data` | out | std_logic_vector(7 downto 0) | Last received byte |
| `o_rx_vld` | out | std_logic | One-clock pulse: `o_rx_data` holds a new valid byte |
| `i_tx_data` | in | std_logic_vector(7 downto 0) | Byte to send |
| `i_tx_start` | in | std_logic | Starts sending `i_tx_data`; ignored while busy |
| `o_tx_busy` | out | std_logic | High while a byte is being sent |

## Behavior

- The input passes two synchronizer flip-flops. Keep their `syn_preserve` attributes.
- A start bit is checked again at its center, so short glitches are rejected. Each data bit
  and the stop bit are sampled at their center.
- After a wrong stop bit or a break, the receiver waits for an idle line.
- One bit must last at least 4 clocks.

## State machines

The receiver goes through `IDLE`, `WAIT_START`, `START`, `DATA`, `STOP`, and then `DONE` or
`ERROR`. The transmitter goes through `TX_IDLE`, `TX_WAIT_START`, `TX_START_BIT`, `TX_DATA`
and `TX_STOP_BIT`. The receiver diagram is older than the `WAIT_START` state.

![Receiver state machine](fsm_uart_00.svg)

![Transmitter state machine](fsm_uart_11.svg)
