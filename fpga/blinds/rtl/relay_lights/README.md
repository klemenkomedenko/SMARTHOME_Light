# relay_lights

One on/off relay. Writing a byte with bit 0 set to 1 toggles it; writing 0 does nothing.

Source: [relay_lights.vhd](relay_lights.vhd)

## Generics

| Name | Type | Default | Description |
| --- | --- | --- | --- |
| `g_BASE_ADDR` | integer | 0 | Address of this relay |

## Ports

| Name | Direction | Type | Description |
| --- | --- | --- | --- |
| `i_clk` | in | std_logic | Clock |
| `i_rst` | in | std_logic | Asynchronous reset, active high |
| `i_addr` | in | std_logic_vector(7 downto 0) | Register address |
| `i_we` | in | std_logic | Write enable |
| `i_wdata` | in | std_logic_vector(7 downto 0) | Write data |
| `o_rdata` | out | std_logic_vector(7 downto 0) | Read data; zero for addresses of other blocks |
| `o_on_off` | out | std_logic | Relay output |

After a reset the relay is off. A read returns the state in bit 0.
