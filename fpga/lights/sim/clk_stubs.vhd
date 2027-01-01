-- Simulation-only stand-ins for the Radiant oscillator and PLL IP.
-- Ideal 22.5 MHz clock; not for synthesis and not listed in radiant.rdf.
library ieee;
use ieee.std_logic_1164.all;

entity clk_osc is
    port (
        hf_out_en_i  : in  std_logic; --! Oscillator enable
        hf_clk_out_o : out std_logic  --! 22.5 MHz oscillator clock
    );
end entity clk_osc;

architecture sim of clk_osc is
    signal r_clk : std_logic := '0'; --! Free-running clock
begin
    r_clk <= not r_clk after 1 sec / 45_000_000;
    hf_clk_out_o <= r_clk and hf_out_en_i;
end architecture sim;

library ieee;
use ieee.std_logic_1164.all;

entity clk_pll is
    port (
        clki_i  : in  std_logic; --! Reference clock
        clkop_o : out std_logic; --! Output clock, same rate as the reference
        lock_o  : out std_logic  --! High once the PLL is locked
    );
end entity clk_pll;

architecture sim of clk_pll is
begin
    clkop_o <= clki_i;
    lock_o <= '0', '1' after 1 us;
end architecture sim;
