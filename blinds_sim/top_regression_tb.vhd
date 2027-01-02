-- Behavioral clock models, ONLY for RTL regression; never add to synthesis.
library ieee;
use ieee.std_logic_1164.all;
entity clk_osc is
    port (hf_out_en_i : in std_logic; hf_clk_out_o : out std_logic);
end;
architecture simulation of clk_osc is
    signal clk : std_logic := '0';
begin
    clk <= not clk after 5 ns;
    hf_clk_out_o <= clk and hf_out_en_i;
end;

library ieee;
use ieee.std_logic_1164.all;
entity clk_pll is
    port (clki_i : in std_logic; clkop_o, lock_o : out std_logic);
end;
architecture simulation of clk_pll is
begin
    clkop_o <= clki_i;
    lock_o <= '0', '1' after 100 ns;
end;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity top_regression_case is
    generic (n_blinds : positive := 9; n_relays : positive := 10);
    port (done : out boolean := false);
end;
architecture test of top_regression_case is
    constant bit_time : time := 1560 ns;
    signal rx, tx : std_logic := '1';
    signal relay_up, relay_down : std_logic_vector(n_blinds-1 downto 0);
    signal lights : std_logic_vector(n_relays-1 downto 0);
    type bytes is array (natural range <>) of std_logic_vector(7 downto 0);
    signal replies : bytes(0 to 1023);
    signal received : natural := 0;
begin
    dut : entity work.top generic map (100000000, 641025, 1000, n_blinds, n_relays, 4, 2, 1)
        port map (rx, tx, relay_up, relay_down, lights, (others => '1'), (others => '1'));
    process
        variable value : std_logic_vector(7 downto 0);
    begin
        wait until tx = '0';
        wait for bit_time / 2;
        assert tx = '0' report "Top TX start bit invalid" severity failure;
        for b in 0 to 7 loop wait for bit_time; value(b) := tx; end loop;
        wait for bit_time;
        assert tx = '1' report "Top TX stop bit invalid" severity failure;
        replies(received) <= value;
        received <= received + 1;
    end process;
    process
        variable base : natural;
        procedure send(d : natural) is
            variable value : std_logic_vector(7 downto 0);
        begin
            value := std_logic_vector(to_unsigned(d, 8));
            rx <= '0'; wait for bit_time;
            for b in 0 to 7 loop rx <= value(b); wait for bit_time; end loop;
            rx <= '1'; wait for 2 * bit_time;
        end procedure;
        procedure wr(a, d : natural) is
        begin
            send(16#4B#); send(a); send(0); send(d); send(16#0D#);
        end procedure;
        procedure read_one(a : natural; expected : std_logic_vector(7 downto 0)) is
        begin
            base := received;
            send(16#B4#); send(a); send(0);
            wait until received = base + 3 for 100 * bit_time;
            assert received = base + 3 report "Top read timed out" severity failure;
            assert replies(base) = x"87" and replies(base+2) = x"6D" report "Top reply framing" severity failure;
            assert replies(base+1) = expected
                report "Top read address " & integer'image(a) & ": expected " & to_hstring(expected) &
                       ", got " & to_hstring(replies(base+1)) severity failure;
            wait for 2 * bit_time;
        end procedure;
    begin
        wait for 20 * bit_time;
        assert lights = (lights'range => '0') report "Relay reset failed" severity failure;
        -- One-hot relay writes/readback catch every address alias, not just an alternating pattern.
        for i in 0 to n_relays-1 loop
            wr(5*n_blinds+i, 1);
            assert lights(i) = '1' report "Relay toggle-on failed" severity failure;
            for j in 0 to n_relays-1 loop
                if i = j then read_one(5*n_blinds+j, x"01");
                else read_one(5*n_blinds+j, x"00"); end if;
            end loop;
            wr(5*n_blinds+i, 0);
            assert lights(i) = '1' report "Writing zero must preserve toggle semantics" severity failure;
            wr(5*n_blinds+i, 1);
            assert lights(i) = '0' report "Relay toggle-off failed" severity failure;
        end loop;
        for i in 0 to n_blinds-1 loop
            wr(5*i, i+16); wr(5*i+1, i+32);
            read_one(5*i, std_logic_vector(to_unsigned(i+16, 8)));
            read_one(5*i+1, std_logic_vector(to_unsigned(i+32, 8)));
        end loop;
        -- Burst across all blind blocks and into the relay bank.
        base := received;
        send(16#B4#); send(0); send(5*n_blinds+n_relays-1);
        wait until received = base + 5*n_blinds+n_relays+2 for 1000 * bit_time;
        assert received = base + 5*n_blinds+n_relays+2 report "Top burst read timed out" severity failure;
        assert replies(base) = x"87" and replies(base+5*n_blinds+n_relays+1) = x"6D"
            report "Top burst framing failed" severity failure;
        for a in 0 to 5*n_blinds+n_relays-1 loop
            if a < 5*n_blinds and a mod 5 = 0 then
                assert unsigned(replies(base+a+1)) = a/5+16 report "Burst low timer byte mismatch" severity failure;
            elsif a < 5*n_blinds and a mod 5 = 1 then
                assert unsigned(replies(base+a+1)) = a/5+32 report "Burst high timer byte mismatch" severity failure;
            else
                assert replies(base+a+1) = x"00" report "Burst control/relay byte mismatch" severity failure;
            end if;
        end loop;
        wait for 2 * bit_time;
        read_one(5*n_blinds+n_relays, x"00");
        assert relay_up = (relay_up'range => '0') and relay_down = (relay_down'range => '0')
            report "Uninitialized blind activated" severity failure;
        -- A truncated frame must not shift the following frames onto other registers.
        send(16#4B#); send(3);
        wait for 1.1 ms;
        for i in 1 to 20 loop wr(3, 0); end loop;
        assert lights = (lights'range => '0') report "Truncated frame toggled a relay" severity failure;
        for a in 0 to 5*n_blinds+n_relays-1 loop
            if a < 5*n_blinds and a mod 5 > 1 then read_one(a, x"00"); end if;
        end loop;
        wr(0, 77); read_one(0, x"4D");
        report "PASS: top UART/register/relay integration, configuration " & integer'image(n_blinds) & "/" & integer'image(n_relays);
        done <= true;
        wait;
    end process;
end;

entity top_regression_tb is end;
architecture test of top_regression_tb is
    signal default_done, small_done : boolean := false;
begin
    defaults : entity work.top_regression_case generic map (9, 10) port map (default_done);
    small : entity work.top_regression_case generic map (2, 3) port map (small_done);
    process begin wait until default_done and small_done; std.env.finish; end process;
    process begin wait for 100 ms; assert false report "Top watchdog" severity failure; end process;
end;