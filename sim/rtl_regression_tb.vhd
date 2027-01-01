library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use std.env.all;

-- Vendor-independent regression: no oscillator/PLL models or UART loopback BFM.
entity rtl_regression_tb is
    generic (
        g_CLK_FREQ : positive := 100_000_000;
        g_BAUD_RATE : positive := 1_000_000
    );
end entity;

architecture test of rtl_regression_tb is
    constant c_CLK : time := 1 sec / g_CLK_FREQ;
    constant c_BIT : time := 1 sec / g_BAUD_RATE;
    constant c_TIMEOUT : positive := (g_CLK_FREQ / g_BAUD_RATE) * 30;
    subtype byte_t is std_logic_vector(7 downto 0);
    type bytes_t is array (natural range <>) of byte_t;
    signal clk : std_logic := '0';
    signal rst : std_logic := '1';
    signal pwm_done, bus_done, uart_done, beat_done : boolean := false;

    signal pwm_en, pwm_inc, pwm_dec, pwm_beat, pwm_out : std_logic := '0';
    signal pwm_init : std_logic_vector(11 downto 0) := x"000";
    signal beat_fast, beat_slow : std_logic;

    signal host_rx : std_logic := '1';
    signal host_tx, rx_vld, tx_start, tx_busy, we : std_logic;
    signal rx_data, tx_data, addr, wdata, rdata : byte_t;
    signal init_dim : std_logic_vector(15 downto 0);
    signal en_pwm, inc_pwm, dec_pwm : std_logic_vector(63 downto 0);
    signal bus_pwm_out : std_logic;
    signal response : bytes_t(0 to 1023);
    signal response_count : natural := 0;
    signal inc_count, dec_count : natural := 0;

    signal u_rst : std_logic := '1';
    signal u_rx : std_logic := '1';
    signal u_tx, u_vld, u_busy : std_logic;
    signal u_start : std_logic := '0';
    signal u_tx_data : byte_t := x"00";
    signal u_rx_data : byte_t;
    signal u_received, u_transmitted : bytes_t(0 to 31);
    signal u_rx_count, u_tx_count : natural := 0;

    procedure tick is
    begin
        wait until rising_edge(clk);
        wait for 1 ns;
    end procedure;

    procedure send_serial(signal pin : out std_logic; data : byte_t;
                          period : time := c_BIT; stop_bit : std_logic := '1') is
    begin
        pin <= '0';
        wait for period;
        for bit_index in 0 to 7 loop
            pin <= data(bit_index);
            wait for period;
        end loop;
        pin <= stop_bit;
        wait for period;
    end procedure;

    procedure decode_serial(signal pin : in std_logic; variable data : out byte_t) is
    begin
        wait until falling_edge(pin);
        wait for c_BIT / 2;
        assert pin = '0' report "TX start bit invalid" severity failure;
        for bit_index in 0 to 7 loop
            wait for c_BIT;
            data(bit_index) := pin;
        end loop;
        wait for c_BIT;
        assert pin = '1' report "TX stop bit invalid" severity failure;
    end procedure;
begin
    clk <= not clk after c_CLK / 2;
    rst <= '0' after 10 * c_CLK;

    pwm_dut : entity work.pwm
        port map (clk, rst, pwm_beat, pwm_init, pwm_en, pwm_inc, pwm_dec, pwm_out);
    beat_dut : entity work.beat
        generic map (1000, 250)
        port map (clk, rst, beat_fast);
    -- A divisor beyond 16 bits must not truncate.
    slow_beat_dut : entity work.beat
        generic map (70000, 1)
        port map (clk, rst, beat_slow);

    bus_uart : entity work.uart
        generic map (g_CLK_FREQ, g_BAUD_RATE)
        port map (clk, rst, host_rx, host_tx, rx_data, rx_vld, tx_data, tx_start, tx_busy);
    arbiter_dut : entity work.arbiter
        generic map (c_TIMEOUT)
        port map (clk, rst, addr, we, wdata, rdata,
                  rx_data, rx_vld, tx_data, tx_start, tx_busy);
    register_dut : entity work.reg
        port map (clk, rst, addr, we, wdata, rdata, init_dim, en_pwm, inc_pwm, dec_pwm);
    bus_pwm_dut : entity work.pwm
        port map (clk, rst, '1', init_dim(11 downto 0),
                  en_pwm(0), inc_pwm(0), dec_pwm(0), bus_pwm_out);
    uart_dut : entity work.uart
        generic map (g_CLK_FREQ, g_BAUD_RATE)
        port map (clk, u_rst, u_rx, u_tx, u_rx_data, u_vld, u_tx_data, u_start, u_busy);

    p_response_monitor : process
        variable data : byte_t;
    begin
        decode_serial(host_tx, data);
        response(response_count) <= data;
        response_count <= response_count + 1;
    end process;

    p_uart_tx_monitor : process
        variable data : byte_t;
    begin
        decode_serial(u_tx, data);
        u_transmitted(u_tx_count) <= data;
        u_tx_count <= u_tx_count + 1;
    end process;

    p_uart_tx_timing : process
        variable last_edge : time;
        constant bit_width : time := 2*(c_CLK/2)*(g_CLK_FREQ/g_BAUD_RATE);
    begin
        -- The first TX byte is 55, so every boundary changes the output.
        wait until falling_edge(u_tx);
        last_edge := now;
        for bit_index in 0 to 8 loop
            wait on u_tx;
            assert now-last_edge = bit_width
                report "UART TX bit width differs from the baud divider" severity failure;
            last_edge := now;
        end loop;
        wait;
    end process;

    p_pulse_monitor : process(clk)
        variable last_inc, last_dec : std_logic := '0';
    begin
        if rising_edge(clk) then
            if u_vld = '1' then
                u_received(u_rx_count) <= u_rx_data;
                u_rx_count <= u_rx_count + 1;
            end if;
            assert not (inc_pwm(0) = '1' and last_inc = '1')
                report "Increment pulse longer than one clock" severity failure;
            assert not (dec_pwm(0) = '1' and last_dec = '1')
                report "Decrement pulse longer than one clock" severity failure;
            last_inc := inc_pwm(0);
            last_dec := dec_pwm(0);
            if inc_pwm(0) = '1' then inc_count <= inc_count + 1; end if;
            if dec_pwm(0) = '1' then dec_count <= dec_count + 1; end if;
        end if;
    end process;

    p_pwm_test : process
        procedure load(duty : natural) is
        begin
            pwm_en <= '0';
            pwm_inc <= '0'; pwm_dec <= '0';
            pwm_init <= std_logic_vector(to_unsigned(duty, pwm_init'length));
            tick; tick;
            assert pwm_out = '0' report "Disabled PWM not low" severity failure;
            pwm_en <= '1'; pwm_beat <= '1';
        end procedure;
        procedure frame(expected : natural; inc_at : integer := -1;
                        dec_at : integer := -1) is
            variable high_count : natural := 0;
        begin
            for phase in 0 to 4095 loop
                pwm_inc <= '0'; pwm_dec <= '0';
                if phase = inc_at then pwm_inc <= '1'; end if;
                if phase = dec_at then pwm_dec <= '1'; end if;
                tick;
                if pwm_out = '1' then high_count := high_count + 1; end if;
            end loop;
            pwm_inc <= '0'; pwm_dec <= '0';
            assert high_count = expected
                report "PWM high count " & integer'image(high_count) &
                       " expected " & integer'image(expected) severity failure;
        end procedure;
    begin
        wait until rst = '0';
        load(0); frame(0, dec_at => 100); frame(0);
        load(1); frame(1); frame(1, dec_at => 100); frame(0);
        load(4094); frame(4094, inc_at => 100); frame(4096);
        load(4095); frame(4096, inc_at => 100); frame(4096);
        load(255); frame(255, inc_at => 100); frame(256);
        frame(256, dec_at => 100); frame(255);
        load(2048); frame(2048); -- Verify duty bits above the old 8-bit range
        load(16#ABC#); frame(16#ABC#);
        load(120); frame(120, inc_at => 100); frame(121);
        frame(121, dec_at => 100); frame(120);
        frame(120, inc_at => 100, dec_at => 100); frame(120);
        frame(120, inc_at => 4095); frame(120); frame(121);
        frame(121, dec_at => 4095); frame(121); frame(120);
        -- Hold the counter step low; output must settle and remain stable.
        pwm_beat <= '0';
        for i in 1 to 20 loop
            tick;
            assert pwm_out = '1' report "PWM phase advanced without a beat" severity failure;
        end loop;
        pwm_en <= '0'; tick;
        assert pwm_out = '0' severity failure;
        pwm_done <= true;
        report "PWM tests passed";
        wait;
    end process;

    p_beat_test : process
    begin
        wait until rst = '0';
        for cycle in 1 to 140000 loop
            tick;
            if cycle mod 4 = 0 then
                assert beat_fast = '1' report "Beat divisor incorrect" severity failure;
            else
                assert beat_fast = '0' report "Beat pulse too wide" severity failure;
            end if;
            if cycle mod 70000 = 0 then
                assert beat_slow = '1' report "Large beat divisor truncated" severity failure;
            else
                assert beat_slow = '0' report "Unexpected slow beat" severity failure;
            end if;
        end loop;
        beat_done <= true;
        report "Beat tests passed";
        wait;
    end process;

    p_bus_test : process
        variable model : bytes_t(0 to 255) := (others => x"00");
        variable base, a, pwm_high_count : natural;
        variable payload : byte_t;
        procedure update_model(address : natural; data : byte_t) is
        begin
            case address is
                when 0 to 9 | 18 to 25 | 34 to 41 => model(address) := data;
                when 10 to 17 =>
                    model(address) := (model(address) and not model(address-8)) or
                                      (data and model(address-8));
                when others => null; -- Pulse/unmapped registers read back zero later
            end case;
        end procedure;
        procedure write_one(address : natural; data : byte_t) is
        begin
            send_serial(host_rx, x"4B");
            send_serial(host_rx, std_logic_vector(to_unsigned(address, 8)));
            send_serial(host_rx, x"00");
            send_serial(host_rx, data);
            send_serial(host_rx, x"0D");
            update_model(address, data);
        end procedure;
        procedure read_check(address : natural; length : positive) is
            variable start_index : natural;
        begin
            start_index := response_count;
            send_serial(host_rx, x"B4");
            send_serial(host_rx, std_logic_vector(to_unsigned(address, 8)));
            send_serial(host_rx, std_logic_vector(to_unsigned(length-1, 8)));
            wait until response_count = start_index + length + 2 for (length+4)*12*c_BIT;
            assert response_count = start_index + length + 2
                report "Read response timeout or wrong length" severity failure;
            assert response(start_index) = x"87" report "Missing read ACK" severity failure;
            for i in 0 to length-1 loop
                assert response(start_index+i+1) = model((address+i) mod 256)
                    report "Read mismatch at address " & integer'image((address+i) mod 256)
                    severity failure;
            end loop;
            assert response(start_index+length+1) = x"6D" report "Missing read trailer" severity failure;
            -- Decoder reports at stop-bit midpoint; allow TX/arbiter to finish.
            wait for 2*c_BIT;
            assert response_count = start_index + length + 2
                report "Duplicate reply byte" severity failure;
        end procedure;
    begin
        wait until rst = '0';
        wait for 2*c_BIT;
        write_one(0, x"45"); write_one(1, x"AB");
        read_check(0, 1); read_check(0, 2);
        write_one(2, x"05"); write_one(10, x"FF");
        assert en_pwm(7 downto 0) = x"05" report "Enable mask ignored" severity failure;
        -- Both UART-written bytes reach the PWM; stored bits 15:12 are ignored.
        assert init_dim = x"AB45" report "Initial duty byte order incorrect" severity failure;
        pwm_high_count := 0;
        for phase in 0 to 4095 loop
            tick;
            if bus_pwm_out = '1' then pwm_high_count := pwm_high_count + 1; end if;
        end loop;
        assert pwm_high_count = 16#B45#
            report "12-bit register-to-PWM duty truncated or high nibble not ignored" severity failure;
        read_check(2, 9);
        write_one(18, x"01"); write_one(26, x"FF");
        write_one(34, x"01"); write_one(42, x"FF");
        assert inc_count = 1 and dec_count = 1 report "Masked pulses incorrect" severity failure;
        assert inc_pwm = x"0000000000000000" and dec_pwm = x"0000000000000000"
            report "Pulse register did not clear" severity failure;
        read_check(26, 1); read_check(42, 1);

        -- 256-byte write starting near the end exercises length and address wrap.
        send_serial(host_rx, x"4B"); send_serial(host_rx, x"F8"); send_serial(host_rx, x"FF");
        for i in 0 to 255 loop
            a := (248+i) mod 256;
            payload := std_logic_vector(to_unsigned((i*7+3) mod 256, 8));
            send_serial(host_rx, payload);
            update_model(a, payload);
        end loop;
        send_serial(host_rx, x"0D");
        read_check(248, 256);

        -- Missing address, length, payload and terminator must all time out.
        for stage in 0 to 3 loop
            send_serial(host_rx, x"4B");
            if stage >= 1 then send_serial(host_rx, x"00"); end if;
            if stage >= 2 then send_serial(host_rx, x"00"); end if;
            if stage >= 3 then
                send_serial(host_rx, x"5A"); update_model(0, x"5A");
            end if;
            wait for (c_TIMEOUT+10)*c_CLK;
            read_check(0, 2);
        end loop;
        send_serial(host_rx, x"B4");
        wait for (c_TIMEOUT+10)*c_CLK; read_check(0, 1);
        send_serial(host_rx, x"B4"); send_serial(host_rx, x"00");
        wait for (c_TIMEOUT+10)*c_CLK; read_check(0, 1);

        -- Invalid terminator and subsequent bytes are ignored until timeout/0D.
        send_serial(host_rx, x"4B"); send_serial(host_rx, x"00");
        send_serial(host_rx, x"00"); send_serial(host_rx, x"66"); update_model(0, x"66");
        send_serial(host_rx, x"EE");
        base := response_count;
        send_serial(host_rx, x"B4"); send_serial(host_rx, x"00"); send_serial(host_rx, x"00");
        wait for 2*c_BIT;
        assert response_count = base report "Invalid terminator accepted" severity failure;
        wait for (c_TIMEOUT+10)*c_CLK; read_check(0, 1);
        bus_done <= true;
        report "UART/register integration tests passed";
        wait;
    end process;

    p_uart_test : process
        variable count_before : natural;
    begin
        wait until rst = '0'; u_rst <= '0';
        wait for 2*c_BIT;
        send_serial(u_rx, x"00"); send_serial(u_rx, x"FF");
        send_serial(u_rx, x"A5"); send_serial(u_rx, x"5A");
        wait for 2*c_BIT;
        assert u_rx_count = 4 report "Back-to-back UART frames lost" severity failure;
        assert u_received(0) = x"00" and u_received(1) = x"FF" and
               u_received(2) = x"A5" and u_received(3) = x"5A"
            report "UART RX bit ordering incorrect" severity failure;
        send_serial(u_rx, x"96", c_BIT*98/100);
        send_serial(u_rx, x"69", c_BIT*102/100);
        wait for 2*c_BIT;
        assert u_rx_count = 6 and u_received(4) = x"96" and u_received(5) = x"69"
            report "UART baud tolerance failed" severity failure;
        u_rx <= '0'; wait for c_BIT/5; u_rx <= '1'; wait for 12*c_BIT;
        assert u_rx_count = 6 report "Short start glitch accepted" severity failure;
        send_serial(u_rx, x"00", stop_bit => '0');
        wait for 15*c_BIT; -- Break condition: do not invent frames
        assert u_rx_count = 6 report "Bad stop/break accepted" severity failure;
        assert u_rx_data = x"69" report "Invalid frame changed RX data" severity failure;
        u_rx <= '1'; wait for 2*c_BIT;
        send_serial(u_rx, x"C3"); wait for 2*c_BIT;
        assert u_rx_count = 7 and u_received(6) = x"C3"
            report "Framing error recovery failed" severity failure;

        -- Independent TX decoding; a spurious request while busy is ignored.
        tick; u_tx_data <= x"55"; u_start <= '1'; tick; u_start <= '0';
        wait for 3*c_BIT;
        tick; u_tx_data <= x"00"; u_start <= '1'; tick; u_start <= '0';
        wait until u_tx_count = 1 for 12*c_BIT;
        assert u_tx_count = 1 and u_transmitted(0) = x"55"
            report "Busy request corrupted TX frame" severity failure;
        wait until u_busy = '0';
        tick; u_tx_data <= x"3C"; u_start <= '1'; tick; u_start <= '0';
        wait until u_tx_count = 2 for 12*c_BIT;
        assert u_tx_count = 2 and u_transmitted(1) = x"3C"
            report "TX handshake failed" severity failure;
        wait for 2*c_BIT;

        -- Reset midway through a receive frame, then recover to a clean frame.
        count_before := u_rx_count;
        u_rx <= '0'; wait for 3*c_BIT;
        u_rst <= '1'; u_rx <= '1'; wait for 2*c_BIT;
        u_rst <= '0'; wait for 2*c_BIT;
        send_serial(u_rx, x"81"); wait for 2*c_BIT;
        assert u_rx_count = count_before+1 and u_rx_data = x"81"
            report "UART reset recovery failed" severity failure;
        uart_done <= true;
        report "UART framing/handshake tests passed";
        wait;
    end process;

    p_finish : process
    begin
        wait until pwm_done and bus_done and uart_done and beat_done;
        report "ALL RTL REGRESSION TESTS PASSED";
        finish;
    end process;
    p_watchdog : process
    begin
        wait for 100 ms;
        assert false report "Regression watchdog expired" severity failure;
    end process;
end architecture;