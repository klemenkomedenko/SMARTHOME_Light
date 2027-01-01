library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use work.regression_support.all;

entity uart_regression_case is
    generic (clocks_per_bit : positive := 30);
    port (done : out boolean := false);
end;
architecture test of uart_regression_case is
    constant bit_time : time := clocks_per_bit * 10 ns;
    signal clk : std_logic := '0';
    signal rst : std_logic := '1';
    signal rx, tx : std_logic := '1';
    signal rxdata, txdata : std_logic_vector(7 downto 0) := x"00";
    signal valid, start, busy : std_logic := '0';
    signal received : natural := 0;
    signal expected : std_logic_vector(7 downto 0) := x"00";
begin
    clk <= not clk after 5 ns;
    dut : entity work.uart generic map (clocks_per_bit * 1000000, 1000000)
        port map (clk, rst, rx, tx, rxdata, valid, txdata, start, busy);
    process(clk)
        variable prev_valid : std_logic := '0';
    begin
        if rising_edge(clk) then
            assert not (valid = '1' and prev_valid = '1') report "RX valid wider than one clock" severity failure;
            if valid = '1' then
                assert rxdata = expected
                    report "UART RX mismatch at divider " & integer'image(clocks_per_bit) &
                           ": expected " & to_hstring(expected) & ", got " & to_hstring(rxdata)
                    severity failure;
                received <= received + 1;
            end if;
            prev_valid := valid;
        end if;
    end process;
    process
        variable before_count : natural;
        procedure send_byte(d : natural; stop_bit : std_logic := '1') is
            variable value : std_logic_vector(7 downto 0);
        begin
            value := std_logic_vector(to_unsigned(d, 8));
            expected <= value;
            rx <= '0'; wait for bit_time;
            for b in 0 to 7 loop rx <= value(b); wait for bit_time; end loop;
            rx <= stop_bit; wait for bit_time;
        end procedure;
    begin
        tick(clk, 4); rst <= '0';
        wait for 12 * bit_time;
        assert received = 0 report "Spurious UART RX after reset" severity failure;
        rx <= '0'; wait for bit_time / 4;
        rx <= '1'; wait for 12 * bit_time;
        assert received = 0 report "Short false start produced a byte" severity failure;
        for i in 0 to 255 loop
            before_count := received;
            send_byte(i);
            assert received = before_count + 1 report "Missing back-to-back RX byte" severity failure;
        end loop;
        before_count := received;
        send_byte(85, '0');
        wait for 12 * bit_time;
        assert received = before_count report "Bad stop/break produced a byte" severity failure;
        rx <= '1'; wait for 2 * bit_time;
        send_byte(165);
        assert received = before_count + 1 report "RX did not recover after framing error" severity failure;
        -- Independently decode TX rather than looping through the same receiver.
        for i in 0 to 255 loop
            wait until falling_edge(clk);
            txdata <= std_logic_vector(to_unsigned(i, 8)); start <= '1';
            tick(clk); start <= '0';
            wait until tx = '0' for 2 * bit_time;
            assert tx = '0' report "TX failed to start" severity failure;
            wait for bit_time / 2;
            assert tx = '0' report "Invalid TX start bit" severity failure;
            for b in 0 to 7 loop
                wait for bit_time;
                assert tx = txdata(b) report "TX data mismatch" severity failure;
                if b = 2 then
                    -- A request while busy must not reset the running baud counter.
                    start <= '1';
                elsif b = 3 then
                    start <= '0';
                end if;
            end loop;
            wait for bit_time;
            assert tx = '1' report "TX stop bit missing" severity failure;
            wait until busy = '0' for 2 * bit_time;
            assert busy = '0' report "TX busy stuck" severity failure;
            tick(clk, 3);
        end loop;
        report "PASS: UART all 256 RX/TX bytes, back-to-back frames and error recovery; divider " & integer'image(clocks_per_bit);
        done <= true;
        wait;
    end process;
end architecture;

entity uart_regression_tb is end;
architecture test of uart_regression_tb is
    signal minimum_done, fast_done, normal_done : boolean := false;
begin
    minimum : entity work.uart_regression_case generic map (16) port map (minimum_done);
    fast : entity work.uart_regression_case generic map (30) port map (fast_done);
    normal : entity work.uart_regression_case generic map (156) port map (normal_done);
    process begin wait until minimum_done and fast_done and normal_done; std.env.finish; end process;
    process begin wait for 20 ms; assert false report "UART watchdog" severity failure; end process;
end architecture;