# Default entry point: bounded, self-checking, vendor-independent RTL regression.
# Invoke from the repository root, fpga/lights or fpga/lights/sim. This exits the simulator
# with code 0 on success and 1 on compile/assertion/timeout failure.
if {[file exists fpga/lights/sim/regression.do]} {
    do fpga/lights/sim/regression.do
} elseif {[file exists sim/regression.do]} {
    do sim/regression.do
} else {
    do regression.do
}
