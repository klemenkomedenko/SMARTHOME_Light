library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

--   i_up_n, i_down_n          i_ready, i_moving
--          |                          |
--   +--------------+   +----------+   |   +----------------+
--   | synchronizer |-->| debounce |---+-->| press / hold   |--> o_up_set, o_down_set, o_stop
--   | and inverter |   | (beats)  |       | decision       |
--   +--------------+   +----------+       +----------------+
--
-- Two wall buttons for one blind, with the same behavior as dora_soba.ino:
--   press while stopped         move in that direction
--   release after a short press the movement continues
--   release after a hold        stop
--   press while moving          stop, whichever button it is; its release does nothing
--
-- Subentity sources: none

entity blind_buttons is
    generic (
        g_PRESS_BEATS   : positive := 13; --! Beats a press must be stable (26 ms at 500 Hz)
        g_RELEASE_BEATS : positive := 3; --! Beats a release must be stable (6 ms at 500 Hz)
        g_HOLD_BEATS    : positive := 200 --! A press longer than this stops the blind on release (400 ms at 500 Hz)
    );
    port (
        i_clk      : in std_logic; --! Clock signal
        i_rst      : in std_logic; --! Reset signal, active high
        i_beat     : in std_logic; --! One-clock time base for debouncing and hold time

        i_up_n     : in std_logic; --! Up button, asynchronous, '0' = pressed (pull-up, button to GND)
        i_down_n   : in std_logic; --! Down button, asynchronous, '0' = pressed (pull-up, button to GND)

        i_ready    : in std_logic; --! Blind accepts commands; presses are ignored otherwise
        i_moving   : in std_logic; --! Blind has an active up or down command, from any source

        o_up_set   : out std_logic; --! One-clock pulse: start opening
        o_down_set : out std_logic; --! One-clock pulse: start closing
        o_stop     : out std_logic --! One-clock pulse: stop
    );
end entity blind_buttons;

architecture rtl of blind_buttons is

    constant c_UP   : natural := 0; --! Index of the up button
    constant c_DOWN : natural := 1; --! Index of the down button

    type t_debounce_cnt is array (0 to 1) of natural range 0 to g_PRESS_BEATS + g_RELEASE_BEATS;
    type t_hold_cnt is array (0 to 1) of natural range 0 to g_HOLD_BEATS;

    signal r_meta_n       : std_logic_vector(1 downto 0); --! First synchronizer stage, still active low
    signal r_sync_n       : std_logic_vector(1 downto 0); --! Second synchronizer stage, still active low
    signal s_raw          : std_logic_vector(1 downto 0); --! Synchronized buttons, '1' = pressed
    signal r_debounce_cnt : t_debounce_cnt; --! Beats for which the input differs from r_pressed
    signal r_pressed      : std_logic_vector(1 downto 0); --! Debounced buttons, '1' = pressed
    signal r_pressed_d    : std_logic_vector(1 downto 0); --! r_pressed one clock earlier
    signal s_press        : std_logic_vector(1 downto 0); --! One-clock pulse at a press
    signal s_release      : std_logic_vector(1 downto 0); --! One-clock pulse at a release
    signal r_hold_cnt     : t_hold_cnt; --! Beats since the press, stops at g_HOLD_BEATS
    signal r_ignore       : std_logic_vector(1 downto 0); --! The release of this press must do nothing
    signal s_stop_press   : std_logic; --! A press that stops the blind
    signal s_hold_release : std_logic; --! The end of a hold that started a movement

    attribute syn_preserve : boolean;
    attribute syn_preserve of r_meta_n : signal is true;
    attribute syn_preserve of r_sync_n : signal is true;

begin

    --! Two-flop synchronizer. Resets to released.
    p_sync : process(i_clk, i_rst)
    begin
        if (i_rst = '1') then
            r_meta_n <= (others => '1');
            r_sync_n <= (others => '1');
        elsif rising_edge(i_clk) then
            r_meta_n(c_UP) <= i_up_n;
            r_meta_n(c_DOWN) <= i_down_n;
            r_sync_n <= r_meta_n;
        end if;
    end process;

    s_raw <= not r_sync_n; -- The pull-up makes a released button '1'

    --! Accepts a new level after it was stable for the press or release time.
    p_debounce : process(i_clk, i_rst)
    begin
        if (i_rst = '1') then
            r_debounce_cnt <= (others => 0);
            r_pressed <= (others => '0');
            r_pressed_d <= (others => '0');
        elsif rising_edge(i_clk) then
            r_pressed_d <= r_pressed;
            for i in 0 to 1 loop
                if (s_raw(i) = r_pressed(i)) then
                    r_debounce_cnt(i) <= 0;
                elsif (i_beat = '1') then
                    if ((s_raw(i) = '1' and r_debounce_cnt(i) >= g_PRESS_BEATS - 1) or
                        (s_raw(i) = '0' and r_debounce_cnt(i) >= g_RELEASE_BEATS - 1)) then
                        r_pressed(i) <= s_raw(i);
                        r_debounce_cnt(i) <= 0;
                    else
                        r_debounce_cnt(i) <= r_debounce_cnt(i) + 1;
                    end if;
                end if;
            end loop;
        end if;
    end process;

    s_press <= r_pressed and not r_pressed_d;
    s_release <= r_pressed_d and not r_pressed;

    -- Both buttons in the same clock also count as a stop, so up and down are never set together.
    s_stop_press <= '1' when ((s_press /= "00" and i_moving = '1') or s_press = "11") else '0';

    --! Measures how long each button is held.
    p_hold : process(i_clk, i_rst)
    begin
        if (i_rst = '1') then
            r_hold_cnt <= (others => 0);
        elsif rising_edge(i_clk) then
            for i in 0 to 1 loop
                if (s_press(i) = '1') then
                    r_hold_cnt(i) <= 0;
                elsif (r_pressed(i) = '1' and i_beat = '1' and r_hold_cnt(i) < g_HOLD_BEATS) then
                    r_hold_cnt(i) <= r_hold_cnt(i) + 1;
                end if;
            end loop;
        end if;
    end process;

    --! Marks presses whose release must do nothing: stop presses and presses while not ready.
    p_ignore : process(i_clk, i_rst)
    begin
        if (i_rst = '1') then
            r_ignore <= (others => '1');
        elsif rising_edge(i_clk) then
            if (i_ready = '0' or s_stop_press = '1') then
                r_ignore <= (others => '1');
            else
                for i in 0 to 1 loop
                    if (s_press(i) = '1') then
                        r_ignore(i) <= '0';
                    end if;
                end loop;
            end if;
        end if;
    end process;

    --! Detects the release of a button that was held down to move the blind.
    p_hold_release : process(s_release, r_ignore, r_hold_cnt)
    begin
        s_hold_release <= '0';
        for i in 0 to 1 loop
            if (s_release(i) = '1' and r_ignore(i) = '0' and r_hold_cnt(i) = g_HOLD_BEATS) then
                s_hold_release <= '1';
            end if;
        end loop;
    end process;

    o_up_set <= s_press(c_UP) and i_ready and not s_stop_press;
    o_down_set <= s_press(c_DOWN) and i_ready and not s_stop_press;
    o_stop <= i_ready and (s_stop_press or s_hold_release);

end architecture rtl;
