library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use std.env.all;

-- Checks how pwm moves between dim commands, with the generics that top uses.
-- The beat is held high, so one PWM period is 4096 clocks. At the real rate of
-- 1373 Hz, the sender's 100 ms between dim commands is 137 periods.
entity pwm_ramp_tb is
    generic (
        g_FULL_RANGE : boolean := false --! true: only the full range; false: every other check
    );
end entity pwm_ramp_tb;

architecture test of pwm_ramp_tb is
    constant c_CLK : time := 10 ns; --! Clock period
    constant c_STEP : positive := 41; --! Duty counts per dim command
    constant c_COMMAND : positive := 137; --! PWM periods between two dim commands of a held button

    signal clk : std_logic := '0'; --! Clock
    signal rst : std_logic := '1'; --! Reset, active high
    signal s_init : std_logic_vector(11 downto 0) := (others => '0'); --! Initial duty
    signal s_en, s_inc, s_dec : std_logic := '0'; --! Enable and dim requests
    signal s_pwm : std_logic; --! PWM output
    signal done : boolean := false; --! Set only after every check passes, for regression.do
begin
    clk <= not clk after c_CLK / 2;
    rst <= '0' after 10 * c_CLK;

    u_pwm : entity work.pwm
        generic map (
            g_DIM_STEP     => c_STEP,
            g_RAMP_PERIODS => 3,
            g_MIN_DUTY     => c_STEP
        )
        port map (
            i_clk      => clk,
            i_rst      => rst,
            i_beat     => '1',
            i_init_dim => s_init,
            i_en_pwm   => s_en,
            i_inc_pwm  => s_inc,
            i_dec_pwm  => s_dec,
            o_pwm      => s_pwm
        );

    --! Drives dim commands and measures the duty of every PWM period.
    p_test : process
        variable v_duty : natural; --! Duty of the last measured period

        procedure tick is
        begin
            wait until falling_edge(clk); -- Drive and sample between the active edges
        end procedure;

        --! Runs one period. commands > 0 dims up that many times, < 0 down.
        procedure period(commands : integer := 0) is
            variable v_high : natural := 0;
        begin
            for i in 1 to 4096 loop
                s_inc <= '0'; s_dec <= '0';
                if (i <= commands) then s_inc <= '1'; end if;
                if (i <= -commands) then s_dec <= '1'; end if;
                tick;
                if (s_pwm = '1') then v_high := v_high + 1; end if;
            end loop;
            if (v_high = 4096) then v_high := 4095; end if; -- 4095 is always on
            assert abs (v_high - v_duty) <= 1
                report "Duty jumped from " & integer'image(v_duty) & " to " &
                       integer'image(v_high) severity failure;
            v_duty := v_high;
        end procedure;

        procedure periods(count : positive) is
        begin
            for i in 1 to count loop
                period;
            end loop;
        end procedure;

        procedure check(expected : natural; what : string) is
        begin
            assert v_duty = expected
                report what & ": duty " & integer'image(v_duty) & ", expected " &
                       integer'image(expected) severity failure;
        end procedure;

        --! Switches the channel off, then on at the given initial duty.
        procedure switch_on(duty : natural) is
        begin
            s_en <= '0';
            s_init <= std_logic_vector(to_unsigned(duty, s_init'length));
            tick;
            assert s_pwm = '0' report "Channel did not switch off at once" severity failure;
            tick;
            s_en <= '1';
            v_duty := duty;
            period; -- The first period must already have the initial duty
            check(duty, "Switched on");
        end procedure;

        variable v_last, v_still : natural;
    begin
        wait until rst = '0';
        tick;

        if (g_FULL_RANGE) then
            switch_on(0);
            period(99);
            periods(99 * c_STEP + 2 * c_STEP); -- The last command ramps at the normal speed
            check(99 * c_STEP, "99 commands up from 0");
            period(1);
            periods(c_COMMAND);
            check(4095, "100 commands up from 0");
        else
            -- One command: 41 single counts, done before the next command is due.
            switch_on(2048);
            period(1);
            check(2048, "Period of the command");
            period;
            check(2049, "First period after the command");
            periods(c_COMMAND - 15);
            check(2048 + c_STEP, "One command up");
            periods(20);
            check(2048 + c_STEP, "Duty kept moving after the button was released");

            -- Held button: the light moves all the time and does not fall behind.
            v_still := 0;
            for command in 1 to 3 loop
                for i in 1 to c_COMMAND loop
                    v_last := v_duty;
                    if (i = 1) then period(-1); else period; end if;
                    if (v_duty = v_last) then v_still := v_still + 1; else v_still := 0; end if;
                    assert v_still <= 20 report "Dimming paused between commands" severity failure;
                end loop;
                check(2048 + c_STEP - command * c_STEP, "Held button");
            end loop;

            -- Late commands that arrive together are caught up, still without a jump.
            switch_on(1000);
            period(3);
            periods(2 * c_STEP + c_COMMAND);
            check(1000 + 3 * c_STEP, "Three commands together");

            -- A new direction takes over at once.
            switch_on(1000);
            period(1);
            periods(30);
            check(1010, "Part of a step up");
            period(-2);
            periods(c_COMMAND);
            check(1000 - c_STEP, "Reversed");

            -- Writing the start brightness leaves a light that is on alone.
            s_init <= x"100";
            periods(5);
            check(1000 - c_STEP, "Start brightness written while on");

            -- Dimming down stops at one step: no dark light and no blinking.
            switch_on(60);
            period(-1);
            periods(c_COMMAND);
            check(c_STEP, "Lowest duty");
            for i in 1 to 2 loop
                period(-1);
                periods(10);
                check(c_STEP, "Held at the lowest duty");
            end loop;
            switch_on(20); -- A start brightness below the lowest duty stays
            period(-1);
            periods(10);
            check(20, "Dimmed down from below the lowest duty");

            switch_on(4080);
            period(2);
            periods(c_COMMAND);
            check(4095, "Highest duty");
        end if;

        report "PWM RAMP TEST PASSED";
        done <= true;
        wait for 0 ns;
        finish;
    end process;
end architecture test;
