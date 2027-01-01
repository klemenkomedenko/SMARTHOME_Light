# reg

Register bank of the lights FPGA. The addresses are in
[the register map](../../../../docs/uart-protocol.md#lights-fpga-registers).

Source: [reg.vhd](reg.vhd)

![Ports of reg](reg.svg)

## Ports

| Name | Direction | Type | Description |
| --- | --- | --- | --- |
| `i_clk` | in | std_logic | Clock |
| `i_rst` | in | std_logic | Asynchronous reset, active high |
| `i_addr` | in | std_logic_vector(7 downto 0) | Register address |
| `i_we` | in | std_logic | Write enable |
| `i_wdata` | in | std_logic_vector(7 downto 0) | Write data |
| `o_rdata` | out | std_logic_vector(7 downto 0) | Read data; zero for addresses of other blocks |
| `o_init_dim` | out | std_logic_vector(15 downto 0) | Output initial dimming value |
| `o_en_pwm` | out | std_logic_vector(63 downto 0) | Output PWM enable signals |
| `o_inc_pwm` | out | std_logic_vector(63 downto 0) | Output PWM increment signals |
| `o_dec_pwm` | out | std_logic_vector(63 downto 0) | Output PWM decrement signals |

## Behavior

- Enable, increment and decrement each have a mask. A write changes only the channels whose
  mask bit is 1, so write the mask first.
- Increment and decrement bits are one-clock pulses. They normally read back as 0.
- Unmapped addresses read as 0 and ignore writes.
