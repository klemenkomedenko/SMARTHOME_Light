library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;


entity pwm is
    generic (
        g_DIM_STEP : positive := 1 --! Duty counts added or removed per request, 1 to 4095
    );
    port (
        i_clk   : in std_logic; --! Clock signal
        i_rst : in std_logic; --! Reset signal, active high

        i_beat : in std_logic; --! Input beat signal for timing control
        i_init_dim : in std_logic_vector(11 downto 0); --! 12-bit initial dimming value
        i_en_pwm : in std_logic; --! Input PWM enable signal
        i_inc_pwm : in std_logic; --! Input PWM increment signal
        i_dec_pwm : in std_logic; --! Input PWM decrement signal

        o_pwm : out std_logic
       
    );
end entity pwm;

architecture rtl of pwm is

    subtype t_pwm_value is unsigned(i_init_dim'range);
    constant c_PWM_MAX : t_pwm_value := (others => '1');
    constant c_DIM_STEP : t_pwm_value := to_unsigned(g_DIM_STEP, t_pwm_value'length); --! Duty change per request
    signal r_pwm_cnt_limit : t_pwm_value; -- Requested duty, saturating
    signal r_pwm_active_limit : t_pwm_value; -- Applied at period boundaries
    signal r_pwm_cnt : t_pwm_value; -- Per-channel phase
    signal r_pwm : std_logic; --! Register for PWM output signal

begin

    assert (g_DIM_STEP <= 4095)
        report "g_DIM_STEP must fit the 12-bit duty" severity failure;

    --! Loads the initial duty while disabled, then steps it and stops at 0 and 4095.
    p_pwm_cnt_limit : process(i_clk, i_rst)
    begin
        if (i_rst = '1') then
            r_pwm_cnt_limit <= (others => '0');
        elsif rising_edge(i_clk) then
            if (i_en_pwm = '0') then -- Load initial duty while disabled
                r_pwm_cnt_limit <= unsigned(i_init_dim);
            else
                -- Simultaneous increment/decrement requests cancel each other.
                if (i_inc_pwm = '1' and i_dec_pwm = '0') then
                    if (r_pwm_cnt_limit > c_PWM_MAX - c_DIM_STEP) then
                        r_pwm_cnt_limit <= c_PWM_MAX;
                    else
                        r_pwm_cnt_limit <= r_pwm_cnt_limit + c_DIM_STEP;
                    end if;
                elsif (i_dec_pwm = '1' and i_inc_pwm = '0') then
                    if (r_pwm_cnt_limit < c_DIM_STEP) then
                        r_pwm_cnt_limit <= (others => '0');
                    else
                        r_pwm_cnt_limit <= r_pwm_cnt_limit - c_DIM_STEP;
                    end if;
                end if;
            end if;
        end if;
    end process;

    p_pwm_cnt : process(i_clk, i_rst)
    begin
        if (i_rst = '1') then
            r_pwm_cnt <= (others => '0');
        elsif rising_edge(i_clk) then
            if (i_en_pwm = '1') then
                if (i_beat = '1') then
                    if r_pwm_cnt = c_PWM_MAX then
                        r_pwm_cnt <= (others => '0');
                    else
                        r_pwm_cnt <= r_pwm_cnt + 1;
                    end if;
                else
                    r_pwm_cnt <= r_pwm_cnt;
                end if;
            else -- If PWM is disabled, reset the counter
                r_pwm_cnt <= (others => '0');
            end if;
        end if;
    end process;

    p_active_limit : process(i_clk, i_rst)
    begin
        if i_rst = '1' then
            r_pwm_active_limit <= (others => '0');
        elsif rising_edge(i_clk) then
            if i_en_pwm = '0' then
                r_pwm_active_limit <= unsigned(i_init_dim);
            elsif i_beat = '1' and r_pwm_cnt = c_PWM_MAX then
                -- A request on this same edge is applied on the next wrap.
                r_pwm_active_limit <= r_pwm_cnt_limit;
            end if;
        end if;
    end process;

    p_pwm : process(i_clk, i_rst)
    begin
        if (i_rst = '1') then
            r_pwm <= '0';
        elsif rising_edge(i_clk) then
            if (i_en_pwm = '1') then
                -- 0 = always off, 4095 = always on; 1..4094 = duty/4096.
                if r_pwm_active_limit = c_PWM_MAX or r_pwm_cnt < r_pwm_active_limit then
                    r_pwm <= '1';
                else
                    r_pwm <= '0';
                end if;
            else -- If PWM is disabled, ensure output is low
                r_pwm <= '0';
            end if;
        end if;
    end process;

    o_pwm <= r_pwm; -- Output PWM signal based on current dimming value
    

end architecture;