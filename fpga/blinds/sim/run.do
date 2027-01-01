

# Questa/ModelSim do-file to compile and run top_tb (waveforms, not pass/fail)
# Run from Questa GUI console: do run.do
# Or from command line: vsim -do run.do (in this folder)

# Make paths robust to where the do-file is invoked from
#set script_dir [file dirname [info script]]
#cd $script_dir

# Clean + create work library
if {[file exists work]} {
    vdel -lib work -all
}
vlib work
vmap work work
# Compile DUT + TB
# Use -2008 for modern syntax support; TB itself avoids std.env/to_hstring
vcom -2008 -work work ../rtl/relay_lights/relay_lights.vhd
vcom -2008 -work work ../rtl/uart/uart.vhd
vcom -2008 -work work ../rtl/beat/beat.vhd
vcom -2008 -work work ../rtl/registers/reg.vhd
vcom -2008 -work work ../rtl/blinds/blinds.vhd
vcom -2008 -work work ../rtl/arbiter/arbiter.vhd
vcom -2008 -work work ../rtl/top.vhd
vlog top_tb.v


# Launch simulation
vsim -voptargs=+acc work.top_tb

log -r *

# Run until TB finishes (it ends with a wait; so stop on "UART TB PASSED" in transcript)
run -all

# If you prefer auto-exit, uncomment the next line and replace the TB's final 'wait;' with an 'assert false severity failure;'
# quit -f
