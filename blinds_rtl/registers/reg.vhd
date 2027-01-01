library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use ieee.math_real.all;


entity reg_blinds is
    generic (
        N_BASE_ADDR : integer := 8; --! First register address of this blind
        g_RST_TIMER_LIMIT : integer := 0; --! Travel limit after reset, in beats
        g_RST_INIT_EN : std_logic := '0' --! '1' = the blind is set up after reset without a UART write
    );
    port (
        i_clk   : in std_logic;
        i_rst   : in std_logic;
        
        i_addr  : in std_logic_vector(7 downto 0);
        i_we    : in std_logic;
        i_wdata : in std_logic_vector(7 downto 0);
        o_rdata : out std_logic_vector(7 downto 0);

        o_timer_limit : out std_logic_vector(15 downto 0);
        o_init_en   : out std_logic;
        o_up : out std_logic;
        o_down : out std_logic;

        i_up_clear : in std_logic;
        i_down_clear : in std_logic;

        i_cmd_en : in std_logic; --! Up and down commands are accepted; '0' clears and ignores them
        i_up_set : in std_logic; --! One-clock pulse from the wall buttons: start opening
        i_down_set : in std_logic; --! One-clock pulse from the wall buttons: start closing
        i_stop : in std_logic --! One-clock pulse from the wall buttons: clear both commands
    );
end entity reg_blinds;

architecture rtl of reg_blinds is

    signal r_timer_limit : std_logic_vector(15 downto 0);
    signal r_init_en : std_logic;
    signal r_up : std_logic;
    signal r_down : std_logic;
begin

    
    p_timer_limit : process(i_clk, i_rst)
    begin
        if (i_rst = '1') then
            r_timer_limit <= std_logic_vector(to_unsigned(g_RST_TIMER_LIMIT, r_timer_limit'length));
        elsif rising_edge(i_clk) then
            if (i_we = '1' and i_addr = std_logic_vector(to_unsigned(N_BASE_ADDR+0, i_addr'length))) then
                r_timer_limit(7 downto 0) <= i_wdata;
                r_timer_limit(15 downto 8) <= r_timer_limit(15 downto 8);
            elsif (i_we = '1' and i_addr = std_logic_vector(to_unsigned(N_BASE_ADDR+1, i_addr'length))) then
                r_timer_limit(15 downto 8) <= i_wdata;
                r_timer_limit(7 downto 0) <= r_timer_limit(7 downto 0);
            else
                r_timer_limit <= r_timer_limit;
            end if;
        end if;
    end process;

    p_init_en : process(i_clk, i_rst)
    begin
        if (i_rst = '1') then
            r_init_en <= g_RST_INIT_EN;
        elsif rising_edge(i_clk) then
            if (i_we = '1' and i_addr = std_logic_vector(to_unsigned(N_BASE_ADDR+2, i_addr'length))) then
                r_init_en <= i_wdata(0);
            else
                r_init_en <= r_init_en;
            end if;
        end if;
    end process;

    --! Up and down commands. Only one can be set: the last one wins, and the blind
    --! then stops and pauses before it moves the other way.
    p_cmd : process(i_clk, i_rst)
    begin
        if (i_rst = '1') then
            r_up <= '0';
            r_down <= '0';
        elsif rising_edge(i_clk) then
            if (i_cmd_en = '0' or i_stop = '1') then
                r_up <= '0';
                r_down <= '0';
            elsif (i_we = '1' and i_addr = std_logic_vector(to_unsigned(N_BASE_ADDR+3, i_addr'length))) then
                r_up <= i_wdata(0);
                r_down <= r_down and not i_wdata(0);
            elsif (i_we = '1' and i_addr = std_logic_vector(to_unsigned(N_BASE_ADDR+4, i_addr'length))) then
                r_down <= i_wdata(0);
                r_up <= r_up and not i_wdata(0);
            elsif (i_up_set = '1') then
                r_up <= '1';
                r_down <= '0';
            elsif (i_down_set = '1') then
                r_up <= '0';
                r_down <= '1';
            else
                r_up <= r_up and not i_up_clear;
                r_down <= r_down and not i_down_clear;
            end if;
        end if;
    end process;

    o_rdata <= r_timer_limit(7 downto 0) when i_addr = std_logic_vector(to_unsigned(N_BASE_ADDR+0, i_addr'length)) else
               r_timer_limit(15 downto 8) when i_addr = std_logic_vector(to_unsigned(N_BASE_ADDR+1, i_addr'length)) else
               "0000000" & r_init_en when i_addr = std_logic_vector(to_unsigned(N_BASE_ADDR+2, i_addr'length)) else
               "0000000" & r_up when i_addr = std_logic_vector(to_unsigned(N_BASE_ADDR+3, i_addr'length)) else
               "0000000" & r_down when i_addr = std_logic_vector(to_unsigned(N_BASE_ADDR+4, i_addr'length)) else
               (others => '0');

    o_timer_limit <= r_timer_limit;
    o_init_en <= r_init_en;
    o_up <= r_up;
    o_down <= r_down;
end architecture;
