library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use ieee.math_real.all;

entity top is    
    generic (
        g_CLK_FREQ    : integer := 18_000_000; --! Must match the selected PLL output (18 MHz by default)
        g_BAUD_RATE   : integer := 115_200;  --! BAUDRATE of UART protocole 115.2 kbps
        g_BEAT_FREQ   : integer := 500;  --! Beat frequency for PWM timing control 2 ms
        g_N_BLINDS     : integer := 9; --! Number of blinds in the system
        g_N_ON_OFF     : integer := 10; --! Number of blinds in the system
        g_timer : integer := 30000; --! Default timer value for timing operations
        g_dly_timer : integer := 800; --! Default timer value for delay operations
        g_RX_TIMEOUT_MS : positive := 20 --! Longest gap inside a UART frame; must stay below the sender's 100 ms stop repeat
    );
    port (
        i_rx : in std_logic; --! Input signal for UART reception, used to receive data from an external device such as a microcontroller or computer
        o_tx : out std_logic; --! Output signal for UART transmission, used to send data to an external device such as a microcontroller or computer

        o_relay_up : out std_logic_vector(g_N_BLINDS-1 downto 0); --! Output signal vector to control the up state of the blinds, each bit corresponds to a blind
        o_relay_down : out std_logic_vector(g_N_BLINDS-1 downto 0); --! Output signal vector to control the down state of the blinds, each bit corresponds to a blind

        o_on_off : out std_logic_vector(g_N_ON_OFF-1 downto 0); --! Output signal vector to control the on/off state of the relay lights, each bit corresponds to a relay light

        i_btn_up_n : in std_logic_vector(g_N_BLINDS-1 downto 0); --! Wall buttons for opening, '0' = pressed (pull-up, button to GND)
        i_btn_down_n : in std_logic_vector(g_N_BLINDS-1 downto 0) --! Wall buttons for closing, '0' = pressed (pull-up, button to GND)
    );
end entity top;

architecture rtl of top is

    signal s_clk_osc : std_logic; --! Signal for the output of the clock oscillator, which provides the base clock signal for the system
    signal s_clk_pll : std_logic;  --! Signal for the output of the PLL (Phase-Locked Loop), which is used to generate a stable and precise clock signal for the system based on the input from the clock oscillator
    signal s_clk_pll_lock : std_logic;  --! Signal indicating whether the PLL has achieved lock, which means it has stabilized and is providing a reliable clock signal
    signal r_rst : std_logic_vector(7 downto 0); --! Reset signal vector for different modules, each bit can be used to reset a specific module or group of modules

    signal s_rx_data : std_logic_vector(7 downto 0); --! Signal for UART received data
    signal s_tx_data : std_logic_vector(7 downto 0); --! Signal for UART transmited data
    signal s_rx_vld : std_logic;
    signal s_tx_start : std_logic;
    signal s_tx_busy : std_logic;

    signal s_addr : std_logic_vector(7 downto 0);
    signal s_we : std_logic;
    signal s_wdata : std_logic_vector(7 downto 0);
    signal s_rdata : std_logic_vector(7 downto 0);
    type t_rdata_array is array (0 to (g_N_BLINDS + g_N_ON_OFF)-1) of std_logic_vector(7 downto 0);
    signal s_rdata_array : t_rdata_array;

    signal s_init_dim : std_logic_vector(15 downto 0);
    signal s_en_pwm : std_logic_vector(63 downto 0);
    signal s_inc_pwm : std_logic_vector(63 downto 0);
    signal s_dec_pwm : std_logic_vector(63 downto 0);
    signal s_beat : std_logic;

    signal s_blind_up : std_logic_vector(g_N_BLINDS-1 downto 0); --! Up signal from the blinds modules (UART control)
    signal s_blind_down : std_logic_vector(g_N_BLINDS-1 downto 0); --! Down signal from the blinds modules (UART control)


    --- test

    signal r_flip_cnt : unsigned(31 downto 0) := (others => '0');
    signal r_flip : std_logic := '0';

    component clk_osc is
        port(
            hf_out_en_i: in std_logic;
            hf_clk_out_o: out std_logic
        );
    end component;

    component clk_pll is
        port(
            clki_i: in std_logic;
            clkop_o: out std_logic;
            lock_o: out std_logic
        );
    end component;

    signal reveal_clk_net : std_logic;
    attribute syn_keep : boolean;
    attribute syn_keep of reveal_clk_net : signal is true;
    attribute keep : boolean;
    attribute keep of reveal_clk_net : signal is true;

begin
    assert g_N_BLINDS > 0 and g_N_ON_OFF > 0 and
           g_N_BLINDS * 5 + g_N_ON_OFF <= 256
        report "Invalid instance counts or register map exceeds the 8-bit address bus"
        severity failure;

    reveal_clk_net <= s_clk_osc;

    u_clk_osc : clk_osc port map(
        hf_out_en_i=> '1',
        hf_clk_out_o=> s_clk_osc
    );

    u_clk_pll : clk_pll port map(
        clki_i=> s_clk_osc,
        clkop_o=> s_clk_pll,
        lock_o=> s_clk_pll_lock
    );

    p_rst : process(s_clk_pll, s_clk_pll_lock)
    begin
        if s_clk_pll_lock = '0' then
            r_rst <= (others => '1');
        elsif rising_edge(s_clk_pll) then
            r_rst <= r_rst(r_rst'high - 1 downto 0) &'0';
        end if;
    end process;

    uart_inst : entity work.uart
    generic map (
        g_CLK_FREQ => g_CLK_FREQ,
        g_BAUD_RATE => g_BAUD_RATE
    )
    port map (
        i_clk => s_clk_pll,
        i_rst => r_rst(r_rst'high),
        i_rx => i_rx,
        o_tx => o_tx,
        o_rx_data => s_rx_data,
        o_rx_vld => s_rx_vld,
        i_tx_data => s_tx_data,
        i_tx_start => s_tx_start,
        o_tx_busy => s_tx_busy
    );

    arbiter_inst : entity work.arbiter
    generic map (
        g_RX_TIMEOUT_CYCLES => (g_CLK_FREQ / 1000) * g_RX_TIMEOUT_MS
    )
    port map (
        i_clk => s_clk_pll,
        i_rst => r_rst(r_rst'high),
        o_addr => s_addr,
        o_we => s_we,
        o_wdata => s_wdata,
        i_rdata => s_rdata,
        i_uart_rx_data => s_rx_data,
        i_uart_rx_vld => s_rx_vld,
        o_uart_tx_data => s_tx_data,
        o_uart_tx_vld => s_tx_start,
        i_uart_tx_busy => s_tx_busy
    );



    gen_blinds : for i in 0 to g_N_BLINDS-1 generate
        blinds_inst : entity work.blinds
        generic map (
            g_timer => g_timer,
            g_dly_timer => g_dly_timer,
            N_BASE_ADDR => i*5
        )
        port map (
            i_clk => s_clk_pll,
            i_rst => r_rst(r_rst'high),
            i_beat => s_beat,
            i_addr => s_addr,
            i_we => s_we,
            i_wdata => s_wdata,
            o_rdata => s_rdata_array(i),
            -- o_relay_up => open,
            o_relay_up => s_blind_up(i),
            o_relay_down => s_blind_down(i)
            -- o_relay_down => open
        );
    end generate;

    -- Wall buttons go straight to the relays; inverted because of the pull-up resistors.
    -- Nothing here stops up and down of one blind from being on together.
    o_relay_up <= s_blind_up or not i_btn_up_n;
    o_relay_down <= s_blind_down or not i_btn_down_n;

    gen_on_off : for i in 0 to g_N_ON_OFF-1 generate

    reley_lights_inst : entity work.reley_lights
        generic map (
            g_BASE_ADDR => (g_N_BLINDS * 5) + i
        )
        port map (
            i_clk => s_clk_pll,
            i_rst => r_rst(r_rst'high),
            i_addr => s_addr,
            i_we => s_we,
            i_wdata => s_wdata,
            o_rdata => s_rdata_array(i + g_N_BLINDS),
            o_on_off => o_on_off(i)
        );

    end generate;

        -- o_on_off <= (others => r_flip);
-- o_relay_up <= (others => r_flip);
-- o_relay_down <= (others => r_flip);

    -- Keep read decoding identical to the generated write-address map.
    p_read_mux : process(s_addr, s_rdata_array)
    begin
        s_rdata <= (others => '0');
        for i in 0 to g_N_BLINDS - 1 loop
            if unsigned(s_addr) >= to_unsigned(i * 5, 8) and
               unsigned(s_addr) <= to_unsigned(i * 5 + 4, 8) then
                s_rdata <= s_rdata_array(i);
            end if;
        end loop;
        for i in 0 to g_N_ON_OFF - 1 loop
            if unsigned(s_addr) = to_unsigned(g_N_BLINDS * 5 + i, 8) then
                s_rdata <= s_rdata_array(g_N_BLINDS + i);
            end if;
        end loop;
    end process;

    beat_inst : entity work.beat
    generic map (
        g_CLK_FREQ => g_CLK_FREQ,
        g_BEAT_FREQ => g_BEAT_FREQ
    )
    port map (
        i_clk => s_clk_pll,
        i_rst => r_rst(r_rst'high),
        o_beat => s_beat
    );

    p_flip : process(s_clk_pll, r_rst(r_rst'high))
    begin
        if r_rst(r_rst'high) = '1' then
            r_flip <= '0';
            r_flip_cnt <= (others => '0');
        elsif rising_edge(s_clk_pll) then
            if (r_flip_cnt = to_unsigned(36000/20, r_flip_cnt'length)) then
                r_flip <= not r_flip;
                r_flip_cnt <= (others => '0');
            else
                if (s_beat = '1') then
                    r_flip_cnt <= r_flip_cnt + 1;
                else
                    r_flip_cnt <= r_flip_cnt;
                end if;
            end if;
        end if;
    end process;



end architecture rtl;