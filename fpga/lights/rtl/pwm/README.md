
# Entity: pwm 
- **File**: pwm.vhd

## Diagram
![Diagram](pwm.svg "Diagram")
## Generics

| Generic name | Type     | Value | Description |
| ------------ | -------- | ----- | ----------- |
| g_DIM_STEP   | positive | 1     | Duty counts added or removed per request, 1 to 4095 |
| g_RAMP_PERIODS | positive | 1   | PWM periods per single count while the output follows a request |
| g_MIN_DUTY   | natural  | 0     | Lowest duty that decrement requests can reach |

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
| r_pwm_cnt_limit | unsigned(11 downto 0) | Requested duty, saturating at g_MIN_DUTY/4095 |
| r_pwm_active_limit | unsigned(11 downto 0) | Duty on the output, moves to the requested duty in single counts |
| s_distance      | unsigned(11 downto 0) | Counts left between output and requested duty |
| r_ramp_cnt      | natural              | PWM periods to wait before the next count |
| r_pwm_cnt       | unsigned(11 downto 0) | Phase counter, 4096 steps |
| r_pwm           | std_logic            |                                  |

## Processes
- p_active_limit: ( i_clk, i_rst )
- p_pwm_cnt_limit: ( i_clk, i_rst )
- p_pwm_cnt: ( i_clk, i_rst )
- p_pwm: ( i_clk, i_rst )

Duty 0 is off, 4095 is continuously on, and 1 through 4094 produce duty/4096
high time. The PWM frequency is the beat rate divided by 4096: at the
default 5.625 MHz beat rate (22.5 MHz / 4) it is 1373.291 Hz.

`top` sets g_DIM_STEP to 41. The sender sends 10 dim commands per second, so the
full range takes 100 commands, or 10 seconds.

A request does not jump the output. It moves the requested duty, and the output
follows in single counts at period boundaries, one every g_RAMP_PERIODS periods.
`top` uses 3, so 41 counts take 90 ms and end just before the next command.
When the output is more than one request behind, it moves every period to catch
up. Enabling a channel starts at the initial duty without a ramp.

`top` sets g_MIN_DUTY to one step, so dimming down stops at 1 % instead of 0.
An initial duty below that is kept until the channel is dimmed up.
