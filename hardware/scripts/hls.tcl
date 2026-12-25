# Vitis HLS flow for the depth kernel, configured through environment variables:
#   DEPTH_MHZ (default 300), DEPTH_II clocks per pixel (default 4), DEPTH_FLOW comma list of csynth,cosim,ip
# SPDX-License-Identifier: Apache-2.0
proc opt {name default} { global env; if {[info exists env($name)]} {return $env($name)}; return $default }
set mhz  [opt DEPTH_MHZ 300]
set ii   [opt DEPTH_II 4]
set flow [split [opt DEPTH_FLOW csynth] ,]
set root [file normalize [file join [file dirname [info script]] .. ..]]
set out  [file join $root build hls]
file mkdir $out
cd $out
set tag "d${mhz}_ii${ii}"
foreach f {cosim ip} { if {[lsearch $flow $f] >= 0} {append tag _$f} }
open_project -reset $tag
set_top depth_kernel
add_files     $root/hardware/hls/depth.cpp -cflags "-DDEPTH_II=$ii"
add_files -tb $root/hardware/testbench/tb_depth.cpp -cflags "-DDEPTH_II=$ii"
open_solution -reset s1 -flow_target vivado
set_part xcvm1802-vsva2197-2MP-e-S
create_clock -period [expr {1000.0 / $mhz}] -name default
csynth_design
if {[lsearch $flow cosim] >= 0} {cosim_design -rtl verilog -argv "$root/build/s96 320 96 1 expected.bin"}
if {[lsearch $flow ip] >= 0} {export_design -rtl verilog -format ip_catalog}
exit
