# reg_blinds

The five registers of one blind. The addresses are in
[the register map](../../../../docs/uart-protocol.md#blinds-fpga-registers).

Source: [reg.vhd](reg.vhd)

## Generics

| Name | Type | Default | Description |
| --- | --- | --- | --- |
| `N_BASE_ADDR` | integer | 8 | First of the five registers of this blind |

## Ports

| Name | Direction | Type | Description |
| --- | --- | --- | --- |
| `i_clk` | in | std_logic | Clock |
| `i_rst` | in | std_logic | Asynchronous reset, active high |
| `i_addr` | in | std_logic_vector(7 downto 0) | Register address |
| `i_we` | in | std_logic | Write enable |
| `i_wdata` | in | std_logic_vector(7 downto 0) | Write data |
| `o_rdata` | out | std_logic_vector(7 downto 0) | Read data; zero for addresses of other blocks |
| `o_timer_limit` | out | std_logic_vector(15 downto 0) | Travel limit in beats (2 ms) |
| `o_init_en` | out | std_logic | Blind is set up and may move |
| `o_up` | out | std_logic | Up command |
| `o_down` | out | std_logic | Down command |
| `i_up_clear` | in | std_logic | Clears the up command at the end of a movement |
| `i_down_clear` | in | std_logic | Clears the down command at the end of a movement |

Each `blinds` block holds one copy, at its own `N_BASE_ADDR`.
