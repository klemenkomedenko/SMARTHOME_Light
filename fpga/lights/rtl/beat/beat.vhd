library ieee;
use ieee.std_logic_1164.all;


entity beat is
    generic (
        g_CLK_FREQ : positive := 30000000; -- Clock frequency in Hz
        g_BEAT_FREQ : positive := 1000 -- Counter-step frequency, not PWM frequency
    );
    port (
        i_clk   : in std_logic;
        i_rst : in std_logic;

        o_beat : out std_logic
    );
end entity beat;

architecture rtl of beat is

    constant c_BEAT_CYCLES : positive := g_CLK_FREQ / g_BEAT_FREQ;
    signal r_beat_cnt : natural range 0 to c_BEAT_CYCLES - 1;
    signal r_beat : std_logic; --! Register for beat output signal

begin

    assert g_BEAT_FREQ <= g_CLK_FREQ
        report "Beat frequency must not exceed the clock frequency" severity failure;
    assert g_CLK_FREQ mod g_BEAT_FREQ = 0
        report "Beat frequency rounded by integer clock division" severity warning;

    p_beat_cnt : process(i_clk, i_rst)
    begin
        if (i_rst = '1') then
            r_beat_cnt <= 0;
        elsif rising_edge(i_clk) then
            if r_beat_cnt = c_BEAT_CYCLES - 1 then
                r_beat_cnt <= 0;
            else
                r_beat_cnt <= r_beat_cnt + 1;
            end if;
        end if;
    end process;

    p_beat : process(i_clk, i_rst)
    begin
        if (i_rst = '1') then
            r_beat <= '0';
        elsif rising_edge(i_clk) then
            if r_beat_cnt = c_BEAT_CYCLES - 1 then
                r_beat <= '1';
            else
                r_beat <= '0';
            end if;
        end if;
    end process;

    o_beat <= r_beat; -- Output the beat signal

    

end architecture;