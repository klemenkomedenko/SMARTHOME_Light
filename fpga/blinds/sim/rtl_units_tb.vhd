library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

package regression_support is
    procedure tick(signal clk : in std_logic; n : positive := 1);
    procedure write_reg(signal clk : in std_logic;
                        signal addr : out std_logic_vector(7 downto 0);
                        signal data : out std_logic_vector(7 downto 0);
                        signal we : out std_logic; a, d : natural);
end package;

package body regression_support is
    procedure tick(signal clk : in std_logic; n : positive := 1) is
    begin
        for i in 1 to n loop
            wait until rising_edge(clk);
            wait for 1 ns;
        end loop;
    end procedure;
    procedure write_reg(signal clk : in std_logic;
                        signal addr : out std_logic_vector(7 downto 0);
                        signal data : out std_logic_vector(7 downto 0);
                        signal we : out std_logic; a, d : natural) is
    begin
        wait until falling_edge(clk);
        addr <= std_logic_vector(to_unsigned(a, 8));
        data <= std_logic_vector(to_unsigned(d, 8));
        we <= '1';
        tick(clk);
        we <= '0';
    end procedure;
end package body;

library ieee;
use ieee.std_logic_1164.all;
use work.regression_support.all;

entity beat_regression_tb is end;
architecture test of beat_regression_tb is
    signal clk : std_logic := '0';
    signal rst : std_logic := '1';
    signal beat : std_logic;
begin
    clk <= not clk after 5 ns;
    dut : entity work.beat generic map (100, 10) port map (clk, rst, beat);
    process
    begin
        tick(clk, 3);
        assert beat = '0' report "Beat active during reset" severity failure;
        rst <= '0';
        for i in 1 to 100 loop
            tick(clk);
            if i mod 10 = 0 then
                assert beat = '1' report "Missing beat" severity failure;
            else
                assert beat = '0' report "Beat period/width incorrect" severity failure;
            end if;
        end loop;
        report "PASS: beat period, pulse width and reset";
        std.env.finish;
        wait;
    end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use work.regression_support.all;

entity arbiter_regression_tb is end;
architecture test of arbiter_regression_tb is
    signal clk : std_logic := '0';
    signal rst : std_logic := '1';
    signal addr, wdata, rdata, rxdata, txdata : std_logic_vector(7 downto 0) := x"00";
    signal we, rxvalid, txvalid, busy : std_logic := '0';
    signal writes : natural := 0;
begin
    clk <= not clk after 5 ns;
    rdata <= addr xor x"A5";
    dut : entity work.arbiter generic map (50) port map (clk, rst, addr, we, wdata, rdata,
                                       rxdata, rxvalid, txdata, txvalid, busy);
    process(clk)
    begin
        if rising_edge(clk) and we = '1' then
            assert unsigned(addr) = 16 + writes report "Write address mismatch" severity failure;
            assert unsigned(wdata) = 64 + writes report "Write data mismatch" severity failure;
            writes <= writes + 1;
        end if;
    end process;
    process
        procedure send(d : natural) is
        begin
            wait until falling_edge(clk);
            rxdata <= std_logic_vector(to_unsigned(d, 8));
            rxvalid <= '1';
            tick(clk);
            rxvalid <= '0';
            tick(clk, 2);
        end procedure;
        procedure receive(expected : std_logic_vector(7 downto 0)) is
        begin
            if txvalid /= '1' then
                wait until txvalid = '1' for 1 us;
            end if;
            assert txvalid = '1' report "Read response timed out" severity failure;
            wait for 1 ns;
            assert txdata = expected
                report "Read response mismatch: expected " & to_hstring(expected) &
                       ", received " & to_hstring(txdata) severity failure;
            tick(clk);
            busy <= '1';
            tick(clk, 3);
            busy <= '0';
        end procedure;
        procedure read_bytes(a, n : natural) is
        begin
            send(16#B4#);
            send(a);
            -- Do not advance past the one-cycle reply strobe.
            wait until falling_edge(clk);
            rxdata <= std_logic_vector(to_unsigned(n - 1, 8));
            rxvalid <= '1';
            tick(clk);
            rxvalid <= '0';
            receive(x"87");
            for i in 0 to n - 1 loop
                receive(std_logic_vector(to_unsigned((a + i) mod 256, 8)) xor x"A5");
            end loop;
            receive(x"6D");
            tick(clk, 5);
        end procedure;
    begin
        tick(clk, 3);
        rst <= '0';
        tick(clk, 3);
        send(16#4B#); send(16); send(2);
        send(64); send(65); send(66); send(16#0D#);
        assert writes = 3 report "Incorrect write burst length" severity failure;
        read_bytes(16, 1);
        read_bytes(16, 3);
        read_bytes(250, 256);
        -- A truncated frame must be dropped, wherever it stopped.
        for stage in 1 to 5 loop
            case stage is
                when 1 => send(16#4B#);
                when 2 => send(16#4B#); send(99);
                when 3 => send(16#4B#); send(99); send(2);
                when 4 => send(16#B4#);
                when others => send(16#B4#); send(99);
            end case;
            tick(clk, 60);
            send(16#4B#); send(16 + writes); send(0); send(64 + writes); send(16#0D#);
            assert writes = 3 + stage report "Write after truncated frame was lost" severity failure;
        end loop;
        -- A missing terminator must not swallow the next frame.
        send(16#4B#); send(16 + writes); send(0); send(64 + writes);
        tick(clk, 60);
        -- Gaps shorter than the timeout are allowed inside a frame.
        send(16#4B#); tick(clk, 35); send(16 + writes); tick(clk, 35); send(0);
        tick(clk, 35); send(64 + writes); tick(clk, 35); send(16#0D#);
        assert writes = 10 report "Frame with short gaps was lost" severity failure;
        read_bytes(16, 1);
        report "PASS: arbiter writes, truncated frame recovery, single/burst/256-byte reads and address wrap";
        std.env.finish;
    end process;
    process begin wait for 1 ms; assert false report "Arbiter watchdog" severity failure; end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use work.regression_support.all;

entity blinds_regression_tb is end;
architecture test of blinds_regression_tb is
    signal clk : std_logic := '0';
    signal rst : std_logic := '1';
    signal beat, we, relay_up, relay_down : std_logic := '0';
    signal addr, data, rdata : std_logic_vector(7 downto 0) := x"00";
begin
    clk <= not clk after 5 ns;
    dut : entity work.blinds generic map (4, 2, 0)
        port map (clk, rst, beat, addr, we, data, rdata, relay_up, relay_down);
    process
    begin
        wait until rising_edge(clk);
        wait for 1 ns;
        assert not (relay_up = '1' and relay_down = '1')
            report "Both direction relays energized" severity failure;
    end process;
    process
        procedure wr(a, d : natural) is
        begin
            write_reg(clk, addr, data, we, a, d);
        end procedure;
        procedure pulse is
        begin
            beat <= '1'; tick(clk); beat <= '0'; tick(clk, 4);
        end procedure;
        procedure idle_cycles(n : positive) is
        begin
            for i in 1 to n loop
                tick(clk);
                assert relay_up = '0' and relay_down = '0'
                    report "Relay energized while stopped/at endpoint" severity failure;
            end loop;
        end procedure;
    begin
        tick(clk, 3); rst <= '0'; tick(clk, 3);
        idle_cycles(3);
        wr(0, 6); wr(1, 0); wr(2, 1);
        -- Homing waits for the relay pause, also directly after reset.
        for i in 1 to 2 loop idle_cycles(4); pulse; end loop;
        assert relay_up = '1' and relay_down = '0' report "Homing did not start" severity failure;
        -- The travel limit (6) is longer than g_timer (4), so homing opens for the limit.
        for i in 1 to 5 loop
            pulse;
            assert relay_up = '1' report "Homing opening ended before the travel limit" severity failure;
        end loop;
        pulse;
        idle_cycles(2);
        for i in 1 to 4 loop pulse; end loop;
        assert relay_down = '1' report "Calibration closing did not start" severity failure;
        -- Commands during homing are dropped, not carried out afterwards.
        wr(3, 1); wr(4, 1); tick(clk, 4);
        for i in 3 to 4 loop
            addr <= std_logic_vector(to_unsigned(i, 8)); wait for 1 ns;
            assert rdata = x"00" report "Command was kept during homing" severity failure;
        end loop;
        for i in 1 to 6 loop pulse; end loop;
        for i in 1 to 2 loop pulse; end loop;
        idle_cycles(4);
        -- A close command at the closed endpoint must not pulse the motor.
        wr(4, 1);
        idle_cycles(12);
        addr <= x"04"; wait for 1 ns;
        assert rdata = x"00" report "Endpoint did not clear close command" severity failure;
        for i in 1 to 2 loop pulse; end loop;
        wr(3, 1); tick(clk, 4);
        assert relay_up = '1' report "User opening did not start" severity failure;
        pulse;
        wr(3, 0); tick(clk, 4);
        idle_cycles(2);
        for i in 1 to 2 loop pulse; end loop;
        -- Lowering the limit below the current position must not run to wraparound.
        wr(0, 2); wr(4, 1);
        idle_cycles(12);
        for i in 1 to 2 loop pulse; end loop;
        wr(3, 1); tick(clk, 4);
        assert relay_up = '1' report "Opening after limit change failed" severity failure;
        rst <= '1'; wait for 1 ns;
        assert relay_up = '0' and relay_down = '0' report "Reset did not stop relays" severity failure;
        tick(clk, 2); rst <= '0'; tick(clk, 3);
        -- Fast beat exposes unsigned underflow at zero and overflow at endpoints.
        beat <= '1'; wr(0, 6); wr(2, 1);
        tick(clk, 40);
        idle_cycles(8);
        wr(3, 1); tick(clk, 30);
        idle_cycles(8);
        addr <= x"03"; wait for 1 ns;
        assert rdata = x"00" report "Open endpoint did not clear command" severity failure;
        -- Disable while moving, then verify a zero travel limit never closes.
        wr(4, 1); tick(clk, 4); wr(2, 0); tick(clk, 4);
        idle_cycles(5);
        rst <= '1'; tick(clk, 2); rst <= '0'; tick(clk, 3);
        wr(2, 1);
        for i in 1 to 35 loop
            tick(clk);
            assert relay_down = '0' report "Zero travel limit energized closing relay" severity failure;
        end loop;
        idle_cycles(5);
        -- A restarted sender disables and re-enables a blind that is moving down.
        -- The motor must pause before homing reverses it.
        beat <= '0'; rst <= '1'; tick(clk, 2); rst <= '0'; tick(clk, 3);
        wr(0, 6); wr(2, 1);
        for i in 1 to 2 + 6 + 4 loop pulse; end loop;
        assert relay_down = '1' report "Closing did not start before restart" severity failure;
        wr(2, 0); wr(2, 1);
        for i in 1 to 2 loop idle_cycles(4); pulse; end loop;
        assert relay_up = '1' and relay_down = '0' report "Homing did not restart after pause" severity failure;
        -- With a travel limit below g_timer, homing still opens for g_timer.
        rst <= '1'; tick(clk, 2); rst <= '0'; tick(clk, 3);
        wr(0, 2); wr(2, 1);
        for i in 1 to 2 + 3 loop pulse; end loop;
        assert relay_up = '1' report "Homing opening shorter than g_timer" severity failure;
        pulse;
        idle_cycles(2);
        report "PASS: blinds calibration, homing time, commands during homing, restart pause, endpoints, release, limit changes, fast beat, disable and reset";
        std.env.finish;
    end process;
    process begin wait for 1 ms; assert false report "Blinds watchdog" severity failure; end process;
end architecture;