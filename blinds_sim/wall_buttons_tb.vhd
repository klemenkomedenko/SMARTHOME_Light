-- Wall buttons through the complete top level. Uses the clock models of
-- top_regression_tb.vhd, so compile that file first.
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity wall_buttons_tb is end;
architecture test of wall_buttons_tb is
    constant n : positive := 9;
    constant bit_time : time := 160 ns; -- 16 clocks
    constant beat : time := 1 us; -- 100 clocks
    constant off : std_logic_vector(n-1 downto 0) := (others => '0');
    signal rx, tx : std_logic := '1';
    signal up, down : std_logic_vector(n-1 downto 0);
    signal up_n, down_n : std_logic_vector(n-1 downto 0) := (others => '1');
    signal lights : std_logic_vector(9 downto 0);

    function one(i : natural) return std_logic_vector is
        variable v : std_logic_vector(n-1 downto 0) := (others => '0');
    begin
        v(i) := '1';
        return v;
    end function;
begin
    dut : entity work.top
        generic map (
            g_CLK_FREQ => 1000000, g_BAUD_RATE => 62500, g_BEAT_FREQ => 10000,
            g_N_BLINDS => n, g_timer => 200, g_dly_timer => 20, g_RX_TIMEOUT_MS => 1)
        port map (
            i_rx => rx, o_tx => tx, o_relay_up => up, o_relay_down => down, o_on_off => lights,
            i_btn_up_n => up_n, i_btn_down_n => down_n);

    process
        procedure check(u, d : std_logic_vector(n-1 downto 0); msg : string) is
        begin
            wait for 1 ns;
            assert up = u and down = d
                report msg & ": up " & to_string(up) & " down " & to_string(down) severity failure;
        end procedure;
        procedure send(d : natural) is
            variable v : std_logic_vector(7 downto 0);
        begin
            v := std_logic_vector(to_unsigned(d, 8));
            rx <= '0'; wait for bit_time;
            for b in 0 to 7 loop rx <= v(b); wait for bit_time; end loop;
            rx <= '1'; wait for 2 * bit_time;
        end procedure;
        procedure wr(a, d : natural) is
        begin
            send(16#4B#); send(a); send(0); send(d); send(16#0D#);
        end procedure;
    begin
        wait for 50 * beat;
        check(off, off, "Blinds must stay off after a restart without UART setup");
        for i in 0 to n-1 loop
            up_n(i) <= '0';
            check(one(i), off, "Up button " & integer'image(i));
            down_n(i) <= '0';
            check(one(i), one(i), "Both buttons");
            up_n(i) <= '1';
            check(off, one(i), "Down button " & integer'image(i));
            down_n(i) <= '1';
            check(off, off, "Released");
        end loop;

        -- UART setup moves blind 2 up. Buttons are ORed in.
        wr(5, 200); wr(5 + 2, 1);
        wait until up = one(1) for 40 * beat;
        check(one(1), off, "UART control");
        up_n(1) <= '0';
        check(one(1), off, "Same direction");
        up_n(1) <= '1';
        check(one(1), off, "UART control continues");
        down_n(1) <= '0'; up_n(3) <= '0';
        check(one(1) or one(3), one(1), "Opposite button on blind 2, up button on blind 4");
        down_n(1) <= '1'; up_n(3) <= '1';
        check(one(1), off, "UART control after release");
        wait until down = one(1) for 300 * beat;
        check(off, one(1), "UART closing");
        up_n(1) <= '0';
        check(one(1), one(1), "Opposite button while closing");
        up_n(1) <= '1';
        check(off, one(1), "UART closing after release");
        report "PASS: wall buttons";
        std.env.finish;
    end process;
    process begin wait for 10 ms; assert false report "Wall button watchdog" severity failure; end process;
end;
