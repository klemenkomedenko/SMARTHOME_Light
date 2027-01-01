
# Entity: pwm 
- **File**: pwm.vhd

## Diagram
![Diagram](pwm.svg "Diagram")
## Generics

| Generic name | Type     | Value | Description |
| ------------ | -------- | ----- | ----------- |
| g_DIM_STEP   | positive | 1     | Duty counts added or removed per request, 1 to 4095 |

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
high time. The PWM frequency is the beat rate divided by 4096: at the
default 5.625 MHz beat rate (22.5 MHz / 4) it is 1373.291 Hz.

`top` sets g_DIM_STEP to 41. The sender sends 10 dim commands per second, so the
full range takes 100 commands, or 10 seconds.
