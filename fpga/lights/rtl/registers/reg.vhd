library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;


entity reg is
    port (
        i_clk  : in std_logic; --! Clock signal
        i_rst  : in std_logic; --! Reset signal, active high

        i_addr : in std_logic_vector(7 downto 0); --! Input address bus
        i_we   : in std_logic; --! Input write enable signal
        i_wdata : in std_logic_vector(7 downto 0); --! Input write data bus
        o_rdata : out std_logic_vector(7 downto 0); --! Output read data bus

        o_init_dim : out std_logic_vector(15 downto 0); --! Output initial dimming value
        o_en_pwm : out std_logic_vector(63 downto 0); --! Output PWM enable signals
        o_inc_pwm : out std_logic_vector(63 downto 0); --! Output PWM increment signals
        o_dec_pwm : out std_logic_vector(63 downto 0) --! Output PWM decrement signals
    );
end entity reg;

architecture rtl of reg is

    constant c_MASK_PWM_BASE : natural := 16#02#;
    constant c_ENABLE_BASE   : natural := 16#0A#;
    constant c_MASK_INC_BASE : natural := 16#12#;
    constant c_INC_BASE      : natural := 16#1A#;
    constant c_MASK_DEC_BASE : natural := 16#22#;
    constant c_DEC_BASE      : natural := 16#2A#;

    signal r_init_dim : std_logic_vector(15 downto 0); --! Register for initial dimming value
    signal r_mask_pwm : std_logic_vector(63 downto 0); --! Register for PWM mask signals
    signal r_en_pwm : std_logic_vector(63 downto 0); --! Register for PWM enable signals
    signal r_mask_inc : std_logic_vector(63 downto 0); --! Register for PWM mask signals
    signal r_inc_pwm : std_logic_vector(63 downto 0); --! Register for PWM enable signals
    signal r_mask_dec : std_logic_vector(63 downto 0); --! Register for PWM mask signals
    signal r_dec_pwm : std_logic_vector(63 downto 0); --! Register for PWM enable signals
    

begin
 
    -- addr 0 and 1: initial dimming value
    p_init_dim : process(i_clk, i_rst)
    begin
        if (i_rst = '1') then
            r_init_dim <= (others => '0');
        elsif rising_edge(i_clk) then
            if (i_we = '1' and i_addr = x"00") then
                r_init_dim(7 downto 0) <= i_wdata;
            elsif (i_we = '1' and i_addr = x"01") then
                r_init_dim(15 downto 8) <= i_wdata;
            end if;
        end if;
    end process;

    -- addr 2 to 9: PWM mask signals
    gen_mask_pwm : for i in 0 to 7 generate
        p_mask_pwm : process(i_clk, i_rst)
        begin
            if (i_rst = '1') then
                r_mask_pwm(((i+1)*8)-1 downto (i*8)) <= (others => '0');
            elsif rising_edge(i_clk) then
                if (i_we = '1' and i_addr = std_logic_vector(to_unsigned(i+c_MASK_PWM_BASE, i_addr'length))) then
                    r_mask_pwm(((i+1)*8)-1 downto (i*8)) <= i_wdata;
                end if;
            end if;
        end process;
    end generate;

    -- addr 0x0A to 0x11: masked PWM enable state
    gen_en_pwm : for i in 0 to 7 generate
        gen_en_pwm_bit : for x in 0 to 7 generate
            p_en_pwm : process(i_clk, i_rst)
            begin
                if (i_rst = '1') then
                    r_en_pwm((i*8)+x) <= '0';
                elsif rising_edge(i_clk) then
                    if (i_we = '1' and i_addr = std_logic_vector(to_unsigned(i+c_ENABLE_BASE, i_addr'length))) then
                        if (r_mask_pwm((i*8)+x) = '1') then
                            r_en_pwm((i*8)+x) <= i_wdata(x);
                        end if;
                    end if;
                end if;
            end process;
        end generate;
    end generate;

    gen_mask_inc : for i in 0 to 7 generate
        p_mask_inc : process(i_clk, i_rst)
        begin
            if (i_rst = '1') then
                r_mask_inc(((i+1)*8)-1 downto (i*8)) <= (others => '0');
            elsif rising_edge(i_clk) then
                if (i_we = '1' and i_addr = std_logic_vector(to_unsigned(i+c_MASK_INC_BASE, i_addr'length))) then
                    r_mask_inc(((i+1)*8)-1 downto (i*8)) <= i_wdata;
                end if;
            end if;
        end process;
    end generate;

    -- addr 0x1A to 0x21: write-one increment pulses, not persistent state
    gen_inc_pwm : for i in 0 to 7 generate
        gen_inc_pwm_bit : for x in 0 to 7 generate
            p_inc_pwm : process(i_clk, i_rst)
            begin
                if (i_rst = '1') then
                    r_inc_pwm((i*8)+x) <= '0';
                elsif rising_edge(i_clk) then
                    r_inc_pwm((i*8)+x) <= '0';
                    if (i_we = '1' and i_addr = std_logic_vector(to_unsigned(i+c_INC_BASE, i_addr'length))) then
                        if (r_mask_inc((i*8)+x) = '1') then
                            r_inc_pwm((i*8)+x) <= i_wdata(x);
                        end if;
                    end if;
                end if;
            end process;
        end generate;
    end generate;

    gen_mask_dec : for i in 0 to 7 generate
        p_mask_dec : process(i_clk, i_rst)
        begin
            if (i_rst = '1') then
                r_mask_dec(((i+1)*8)-1 downto (i*8)) <= (others => '0');
            elsif rising_edge(i_clk) then
                if (i_we = '1' and i_addr = std_logic_vector(to_unsigned(i+c_MASK_DEC_BASE, i_addr'length))) then
                    r_mask_dec(((i+1)*8)-1 downto (i*8)) <= i_wdata;
                end if;
            end if;
        end process;
    end generate;

    -- addr 0x2A to 0x31: write-one decrement pulses, not persistent state
    gen_dec_pwm : for i in 0 to 7 generate
        gen_dec_pwm_bit : for x in 0 to 7 generate
            p_dec_pwm : process(i_clk, i_rst)
            begin
                if (i_rst = '1') then
                    r_dec_pwm((i*8)+x) <= '0';
                elsif rising_edge(i_clk) then
                    r_dec_pwm((i*8)+x) <= '0';
                    if (i_we = '1' and i_addr = std_logic_vector(to_unsigned(i+c_DEC_BASE, i_addr'length))) then
                        if (r_mask_dec((i*8)+x) = '1') then
                            r_dec_pwm((i*8)+x) <= i_wdata(x);
                        end if;
                    end if;
                end if;
            end process;
        end generate;
    end generate;

    o_init_dim <= r_init_dim;
    o_en_pwm <= r_en_pwm;
    o_inc_pwm <= r_inc_pwm;
    o_dec_pwm <= r_dec_pwm;

    -- Complete sensitivity list retains VHDL-93 synthesis compatibility.
    p_readback : process(i_addr, r_init_dim, r_mask_pwm, r_en_pwm,
                         r_mask_inc, r_inc_pwm, r_mask_dec, r_dec_pwm)
    begin
        o_rdata <= (others => '0'); -- Unmapped addresses read as zero
        if i_addr = x"00" then
            o_rdata <= r_init_dim(7 downto 0);
        elsif i_addr = x"01" then
            o_rdata <= r_init_dim(15 downto 8);
        end if;
        for i in 0 to 7 loop
            if i_addr = std_logic_vector(to_unsigned(c_MASK_PWM_BASE+i, 8)) then
                o_rdata <= r_mask_pwm(i*8+7 downto i*8);
            elsif i_addr = std_logic_vector(to_unsigned(c_ENABLE_BASE+i, 8)) then
                o_rdata <= r_en_pwm(i*8+7 downto i*8);
            elsif i_addr = std_logic_vector(to_unsigned(c_MASK_INC_BASE+i, 8)) then
                o_rdata <= r_mask_inc(i*8+7 downto i*8);
            elsif i_addr = std_logic_vector(to_unsigned(c_INC_BASE+i, 8)) then
                o_rdata <= r_inc_pwm(i*8+7 downto i*8);
            elsif i_addr = std_logic_vector(to_unsigned(c_MASK_DEC_BASE+i, 8)) then
                o_rdata <= r_mask_dec(i*8+7 downto i*8);
            elsif i_addr = std_logic_vector(to_unsigned(c_DEC_BASE+i, 8)) then
                o_rdata <= r_dec_pwm(i*8+7 downto i*8);
            end if;
        end loop;
    end process;

end architecture;