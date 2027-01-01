create_generated_clock -name {u_clk_pll/clki_i} -source [get_pins u_clk_osc/hf_clk_out_o] -multiply_by 2 -add [get_pins u_clk_pll/clkop_o]
