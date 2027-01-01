# Invoke with Questa/ModelSim: vsim -c -do fpga/lights/sim/regression.do
# Uses an isolated library; no generated FPGA clock models are required.
onerror {quit -code 1 -force}
# Resume the macro after either an assertion break or std.env.finish;
# completion flags below distinguish success from an early assertion stop.
onbreak {resume}
# Questa's do macro does not reliably populate Tcl's info script.
# Invoke from the repository root, fpga/lights or fpga/lights/sim.
set root [file normalize [pwd]]
if {[file exists [file join $root fpga lights rtl uart uart.vhd]]} {
    set root [file join $root fpga lights]
}
if {![file exists [file join $root rtl uart uart.vhd]]} {
    set root [file dirname $root]
}
if {![file exists [file join $root rtl uart uart.vhd]]} {
    error "Run regression.do from the repository root, fpga/lights or fpga/lights/sim"
}
set build [file join $root sim .regression]
file mkdir $build
cd $build
if {![file exists modelsim.ini]} {vmap -c}
set env(MODELSIM) [file join $build modelsim.ini]
if {![file exists work]} {vlib work}
vmap work work
foreach source {rtl/uart/uart.vhd rtl/pwm/pwm.vhd rtl/beat/beat.vhd rtl/registers/reg.vhd rtl/arbiter/arbiter.vhd sim/clk_stubs.vhd rtl/top.vhd sim/rtl_regression_tb.vhd sim/top_pwm_rate_tb.vhd sim/pwm_ramp_tb.vhd} {
    vcom -2008 -work work [file join $root $source]
}
# Test integer and fractional baud divisors, including the board configuration.
foreach config {{100000000 1000000} {22500000 115200} {30000000 1000000}} {
    lassign $config clk baud
    vsim -t 1fs -onfinish stop -voptargs=+acc -gg_CLK_FREQ=$clk -gg_BAUD_RATE=$baud work.rtl_regression_tb
    set BreakOnAssertion 2
    run -all
    if {![examine /rtl_regression_tb/pwm_done] || ![examine /rtl_regression_tb/bus_done] || ![examine /rtl_regression_tb/uart_done] || ![examine /rtl_regression_tb/beat_done]} {
        quit -code 1 -force
    }
    quit -sim
}
# PWM rate on the pins of top, with its default generics and stub clock IP.
vsim -t 1fs -onfinish stop -voptargs=+acc work.top_pwm_rate_tb
set BreakOnAssertion 2
run -all
if {![examine /top_pwm_rate_tb/done]} {
    quit -code 1 -force
}
quit -sim
# Smooth dimming between commands, then the full range in 100 commands.
foreach full_range {false true} {
    vsim -t 1ps -onfinish stop -voptargs=+acc -gg_FULL_RANGE=$full_range work.pwm_ramp_tb
    set BreakOnAssertion 2
    run -all
    if {![examine /pwm_ramp_tb/done]} {
        quit -code 1 -force
    }
    quit -sim
}
quit -code 0 -force