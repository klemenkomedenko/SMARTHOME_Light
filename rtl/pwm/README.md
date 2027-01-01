
# Entity: pwm 
- **File**: pwm.vhd

## Diagram
![Diagram](pwm.svg "Diagram")
## Ports

| Port name  | Direction | Type                         | Description                          |
| ---------- | --------- | ---------------------------- | ------------------------------------ |
| i_clk      | in        | std_logic                    | Clock signal                         |
| i_rst      | in        | std_logic                    | Reset signal, active high            |
| i_beat     | in        | std_logic                    | Input beat signal for timing control |
| i_init_dim | in        | std_logic_vector(11 downto 0) | 12-bit initial dimming value          |
| i_en_pwm   | in        | std_logic                    | Input PWM enable signal              |
| i_inc_pwm  | in        | std_logic                    | Input PWM increment signal           |
| i_dec_pwm  | in        | std_logic                    | Input PWM decrement signal           |
| o_pwm      | out       | std_logic                    |                                      |

## Signals

| Name            | Type                 | Description                      |
| --------------- | -------------------- | -------------------------------- |
| r_pwm_cnt_limit | unsigned(11 downto 0) | Requested duty, saturating at 0/4095 |
| r_pwm_active_limit | unsigned(11 downto 0) | Duty applied at period boundaries |
| r_pwm_cnt       | unsigned(11 downto 0) | Phase counter, 4096 steps |
| r_pwm           | std_logic            |                                  |

## Processes
- p_active_limit: ( i_clk, i_rst )
- p_pwm_cnt_limit: ( i_clk, i_rst )
- p_pwm_cnt: ( i_clk, i_rst )
- p_pwm: ( i_clk, i_rst )

Duty 0 is off, 4095 is continuously on, and 1 through 4094 produce duty/4096
high time. At a 50 kHz beat rate the PWM frequency is 12.20703125 Hz.
