library ieee;
use ieee.std_logic_1164.all;
use std.env.all;

-- Measures the PWM rate on the pins of top with its default generics.
-- Needs sim/clk_stubs.vhd in place of the oscillator and PLL IP.
entity top_pwm_rate_tb is
end entity top_pwm_rate_tb;

architecture test of top_pwm_rate_tb is
    constant c_CLK : time := 2 * (1 sec / 45_000_000); --! Stub clock period
    constant c_BIT : time := 1 sec / 115200; --! UART bit period
    constant c_PERIOD : time := 4096 * 4 * c_CLK; --! 12-bit PWM, 4 clocks per step

    signal s_rx  : std_logic := '1'; --! UART line into top
    signal s_tx  : std_logic; --! UART line out of top
    signal s_pwm : std_logic_vector(63 downto 0); --! PWM pins
    signal done  : boolean := false; --! Set only after every check passes, for regression.do
begin
    u_top : entity work.top
        port map (
            i_rx  => s_rx,
            o_tx  => s_tx,
            o_pwm => s_pwm
        );

    --! Enables channel 0 at 50 % duty over the UART, then times its output.
    p_test : process
        procedure send(data : std_logic_vector(7 downto 0)) is
        begin
            s_rx <= '0';
            wait for c_BIT;
            for i in 0 to 7 loop
                s_rx <= data(i);
                wait for c_BIT;
            end loop;
            s_rx <= '1';
            wait for c_BIT;
        end procedure;
        procedure write_reg(addr, data : std_logic_vector(7 downto 0)) is
        begin
            send(x"4B"); send(addr); send(x"00"); send(data); send(x"0D");
        end procedure;
        variable v_rise, v_high : time;
    begin
        wait for 20 us;
        write_reg(x"01", x"08"); -- Initial duty 0x800 = 2048
        write_reg(x"02", x"01"); -- Mask channel 0
        write_reg(x"0A", x"01"); -- Enable channel 0

        -- The first period can start between beats, so time the second one.
        for i in 1 to 2 loop
            wait until rising_edge(s_pwm(0)) for 2 * c_PERIOD;
            assert s_pwm(0)'event and s_pwm(0) = '1'
                report "PWM period is longer than " & time'image(2 * c_PERIOD) severity failure;
        end loop;
        v_rise := now;
        wait until falling_edge(s_pwm(0)) for c_PERIOD;
        v_high := now - v_rise;
        wait until rising_edge(s_pwm(0)) for c_PERIOD;
        report "PWM period " & time'image(now - v_rise) & ", high time " & time'image(v_high);
        assert now - v_rise = c_PERIOD report "PWM period incorrect" severity failure;
        assert v_high = c_PERIOD / 2 report "PWM duty incorrect" severity failure;
        assert s_pwm(63 downto 1) = (63 downto 1 => '0')
            report "Disabled channel active" severity failure;
        report "TOP PWM RATE TEST PASSED";
        done <= true;
        wait for 0 ns;
        finish;
    end process;
end architecture test;
