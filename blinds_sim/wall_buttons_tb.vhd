-- Wall buttons through the complete top level. Uses the clock models of
-- top_regression_tb.vhd, so compile that file first.
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity wall_buttons_tb is end;
architecture test of wall_buttons_tb is
    constant n : positive := 9;
    constant clk_time : time := 10 ns;
    constant beat : time := 100 * clk_time;
    constant bit_time : time := 16 * clk_time;
    constant travel : positive := 200; -- Beats
    constant pause : positive := 20; -- Beats
    -- 10 beats per "ms": press 10, release 10, hold 40 beats
    constant short_press : time := 20 * beat;
    constant long_press : time := 70 * beat;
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
            g_N_BLINDS => n, g_timer => travel, g_dly_timer => pause, g_RX_TIMEOUT_MS => 1,
            g_BTN_PRESS_MS => 1, g_BTN_RELEASE_MS => 1, g_BTN_HOLD_MS => 4)
        port map (
            i_rx => rx, o_tx => tx, o_relay_up => up, o_relay_down => down, o_on_off => lights,
            i_btn_up_n => up_n, i_btn_down_n => down_n);

    -- Both relays must never be on, and a reversal needs the relay pause.
    monitors : for i in 0 to n-1 generate
        process
            variable up_off, down_off : time := 0 ns;
        begin
            wait on up(i), down(i);
            wait for 1 ps;
            assert not (up(i) = '1' and down(i) = '1') report "Both relays on" severity failure;
            if up(i)'last_event <= 1 ps then
                if up(i) = '0' then up_off := now;
                elsif down_off > 0 ns then
                    assert now - down_off >= (pause - 1) * beat report "Reversed up without pause" severity failure;
                end if;
            end if;
            if down(i)'last_event <= 1 ps then
                if down(i) = '0' then down_off := now;
                elsif up_off > 0 ns then
                    assert now - up_off >= (pause - 1) * beat report "Reversed down without pause" severity failure;
                end if;
            end if;
        end process;
    end generate;

    process
        procedure check(u, d : std_logic_vector(n-1 downto 0); msg : string) is
        begin
            assert up = u and down = d
                report msg & ": up " & to_string(up) & " down " & to_string(down) severity failure;
        end procedure;
        procedure press(i : natural; is_up : boolean; t : time) is
        begin
            if is_up then up_n(i) <= '0'; else down_n(i) <= '0'; end if;
            wait for t;
            if is_up then up_n(i) <= '1'; else down_n(i) <= '1'; end if;
            wait for 15 * beat;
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
        constant rest : time := (pause + 10) * beat;
    begin
        -- Restart: every blind opens and closes fully without UART, buttons are ignored.
        wait for (pause + 20) * beat;
        check(not off, off, "Opening after restart");
        press(0, true, short_press);
        press(0, false, short_press);
        wr(5 + 4, 1);
        check(not off, off, "Commands during opening");
        wait until up = off for travel * beat;
        check(off, off, "Opening did not end");
        wait until down = not off for 3 * pause * beat;
        check(off, not off, "Closing after restart");
        wr(5 + 3, 1);
        -- A button held through the end must not start the blind either.
        up_n(1) <= '0';
        press(0, true, long_press);
        wait until down = off for travel * beat;
        wait for 2 * rest;
        check(off, off, "Command during restart was kept");
        up_n(1) <= '1';
        wait for 15 * beat;
        check(off, off, "Release after restart");

        -- Each button moves only its own blind in its own direction.
        for i in 0 to n-1 loop
            press(i, true, short_press);
            check(one(i), off, "Up button " & integer'image(i));
            wait for 50 * beat;
            check(one(i), off, "Tap must keep moving");
            press(i, true, short_press);
            check(off, off, "Same button must stop");
            wait for rest;
            press(i, false, short_press);
            check(off, one(i), "Down button " & integer'image(i));
            press(i, true, short_press);
            check(off, off, "Other button must stop");
            wait for rest;
            check(off, off, "Stop press must not start the other direction");
        end loop;

        -- Bounce and short pulses do nothing.
        for k in 1 to 10 loop
            up_n(0) <= '0'; wait for 5 * beat; up_n(0) <= '1'; wait for 2 * beat;
        end loop;
        check(off, off, "Bounce started a blind");

        -- Hold: moves while held, stops on release.
        up_n(0) <= '0'; wait for long_press;
        check(one(0), off, "Hold must move");
        up_n(0) <= '1'; wait for 15 * beat;
        check(off, off, "Hold release must stop");
        wait for rest;

        -- Both buttons pressed in the same clock, then the second while the first is held.
        up_n(0) <= '0'; down_n(0) <= '0'; wait for short_press;
        check(off, off, "Both buttons together");
        up_n(0) <= '1'; down_n(0) <= '1'; wait for short_press;
        down_n(0) <= '0'; wait for short_press;
        check(off, one(0), "Down before both");
        up_n(0) <= '0'; wait for long_press;
        check(off, off, "Second button must stop");
        up_n(0) <= '1'; down_n(0) <= '1'; wait for rest;
        check(off, off, "Releasing both must do nothing");

        -- Full travel ends by itself; the next press then starts, it does not stop.
        press(0, true, short_press);
        wait for (travel + 10) * beat;
        check(off, off, "Top end");
        wait for rest;
        press(0, false, short_press);
        check(off, one(0), "First press after the end");
        wait for (travel + 10) * beat;
        check(off, off, "Bottom end");
        wait for rest;

        -- UART and wall buttons together.
        wr(5 + 3, 1); wait for 2 * beat;
        check(one(1), off, "UART up");
        press(1, false, short_press);
        check(off, off, "Wall button must stop a UART movement");
        wait for rest;
        press(1, true, short_press);
        wr(5 + 3, 0); wr(5 + 4, 0); wait for 2 * beat;
        check(off, off, "UART must stop a wall button movement");
        wait for rest;
        press(1, true, short_press);
        check(one(1), off, "Wall up before UART down");
        wr(5 + 4, 1); wait for 2 * beat;
        check(off, off, "Opposite UART command must stop first");
        wait for rest;
        check(off, one(1), "Opposite UART command must then move");
        wr(5 + 4, 0); wait for rest;

        -- A new setup restarts one blind; its buttons are ignored, the others work.
        wr(10 + 2, 0); wr(10 + 2, 1);
        wait for rest;
        press(2, false, short_press);
        check(one(2), off, "Restarted blind must ignore its button");
        press(3, true, short_press);
        check(one(2) or one(3), off, "Other blinds keep working");
        press(3, true, short_press);

        -- Stop and release at every moment around the end of the relay pause.
        wait for (3 * travel + 5 * pause) * beat;
        for k in 0 to 24 loop
            press(4, true, short_press);
            press(4, true, short_press);
            check(off, off, "Sweep stop");
            wr(20 + 3, 1);
            wait for k * beat;
            press(4, true, 12 * beat);
            wait for 5 * beat;
            check(off, off, "Withdrawn command still moves");
            wait for rest;
        end loop;
        report "PASS: wall buttons";
        std.env.finish;
    end process;
    process begin wait for 100 ms; assert false report "Wall button watchdog" severity failure; end process;
end;
