# Build a VMK180 image: processing system, DDR4 and one or more depth kernels.
# Usage: vivado -mode batch -source build.tcl -tclargs <output dir> <kernel IP dir> <reference tcl> <jobs> <kernels> <MHz>
# The base block design comes from AMD's pinned UG1305 tutorial (see board.ps1).
# SPDX-License-Identifier: Apache-2.0
proc one {items what} { if {[llength $items] != 1} {error "Expected one $what, got: $items"}; return [lindex $items 0] }
proc slurp {path} { set f [open $path r]; set s [read $f]; close $f; return $s }

proc import_base {ref} {
    set text [slurp $ref]
    set a [string first "proc cr_bd_edf_base_pl " $text]
    set b [string first "# End of cr_bd_edf_base_pl()" $text]
    if {$a < 0 || $b <= $a} {error "Reference layout changed"}
    # Vivado 2026.2 no longer offers Clocking Wizard 1.0 on this device.
    set def [string map {xilinx.com:ip:clk_wizard:1.0 xilinx.com:ip:clk_wizard:2.0} [string range $text $a [expr {$b - 1}]]]
    uplevel #0 $def
    cr_bd_edf_base_pl ""
}

proc attach_kernels {kernels mhz} {
    set clk [get_bd_cells clk_wizard_0]
    set_property -dict [list CONFIG.CLKOUT_USED {true,true,false,false,false,false,false} \
        CONFIG.CLKOUT_REQUESTED_OUT_FREQUENCY "100.000,$mhz,100.000,100.000,100.000,100.000,100.000"] $clk
    set fast [one [get_bd_pins clk_wizard_0/clk_out2] "kernel clock"]
    create_bd_cell -type ip -vlnv xilinx.com:ip:proc_sys_reset:5.0 rst_kernel
    connect_bd_net $fast [get_bd_pins rst_kernel/slowest_sync_clk]
    connect_bd_net [get_bd_pins CIPS_0/pl0_resetn] [get_bd_pins rst_kernel/ext_reset_in]
    connect_bd_net [get_bd_pins clk_wizard_0/locked] [get_bd_pins rst_kernel/dcm_locked]

    # Control registers: further ports of the existing SmartConnect, crossing to the kernel clock.
    set_property -dict [list CONFIG.NUM_MI [expr {4 + $kernels}] CONFIG.NUM_CLKS 2] [get_bd_cells ctrl_smc]
    connect_bd_net $fast [get_bd_pins ctrl_smc/aclk1]
    # Data: the reference leaves aggr_noc free for PL masters. M00_INI leads to the DDR4 controller.
    set_property -dict [list CONFIG.NUM_SI [expr {2 * $kernels}] CONFIG.NUM_CLKS 1] [get_bd_cells aggr_noc]
    set bw [expr {$kernels > 1 ? 2000 : 3800}]
    set ports {}
    set vlnv [one [get_property VLNV [get_ipdefs *:depth_kernel:*]] "kernel IP"]
    for {set k 0} {$k < $kernels} {incr k} {
        create_bd_cell -type ip -vlnv $vlnv kernel_$k
        connect_bd_net $fast [get_bd_pins kernel_$k/ap_clk]
        connect_bd_net [get_bd_pins rst_kernel/peripheral_aresetn] [get_bd_pins kernel_$k/ap_rst_n]
        connect_bd_intf_net [get_bd_intf_pins ctrl_smc/[format M%02d_AXI [expr {4 + $k}]]] [get_bd_intf_pins kernel_$k/s_axi_control]
        assign_bd_address -offset [expr {0xA7000000 + $k * 0x10000}] -range 0x00010000 -target_address_space [get_bd_addr_spaces CIPS_0/M_AXI_FPD] [get_bd_addr_segs kernel_$k/s_axi_control/Reg] -force
        foreach {i m r w} [list 0 m_axi_gmem0 $bw 5 1 m_axi_gmem1 5 $bw] {
            set s [format S%02d_AXI [expr {2 * $k + $i}]]
            set_property CONFIG.CONNECTIONS "M00_INI {read_bw {$r} write_bw {$w} read_avg_burst {4} write_avg_burst {4} initial_boot {true}}" [get_bd_intf_pins aggr_noc/$s]
            connect_bd_intf_net [get_bd_intf_pins kernel_$k/$m] [get_bd_intf_pins aggr_noc/$s]
            lappend ports $s
        }
    }
    set_property CONFIG.ASSOCIATED_BUSIF [join $ports :] [get_bd_pins aggr_noc/aclk0]
    connect_bd_net $fast [get_bd_pins aggr_noc/aclk0]
    for {set k 0} {$k < $kernels} {incr k} {
        foreach m {gmem0 gmem1} {
            assign_bd_address -offset 0x0 -range 0x80000000 -target_address_space [get_bd_addr_spaces kernel_$k/Data_m_axi_$m] [get_bd_addr_segs noc_ddr/S04_INI/C0_DDR_LOW0] -force
        }
    }
}

proc build {out ip ref jobs kernels mhz} {
    set board [lindex [lsort -dictionary [get_board_parts -quiet *:vmk180:part0:*]] end]
    if {$board eq ""} {error "VMK180 board files are not installed"}
    set part [one [get_parts [get_property PART_NAME $board]] part]
    if {![string match -nocase xcvm1802-* $part]} {error "Unexpected part $part"}
    set_param general.maxThreads 8
    file mkdir $out
    cd $out
    create_project p p -part $part
    set_property board_part $board [current_project]
    set_property ip_repo_paths $ip [current_project]
    update_ip_catalog
    import_base $ref
    set bd [one [get_files */edf_base_pl.bd] "block design"]
    open_bd_design $bd
    attach_kernels $kernels $mhz
    validate_bd_design
    save_bd_design
    generate_target all $bd
    add_files -norecurse [make_wrapper -files $bd -top]
    set_property top edf_base_pl_wrapper [current_fileset]
    update_compile_order -fileset sources_1
    set_property strategy Performance_Explore [get_runs impl_1]
    launch_runs impl_1 -to_step write_device_image -jobs $jobs
    wait_on_run impl_1
    if {[get_property PROGRESS [get_runs impl_1]] ne "100%"} {error "Implementation did not finish: [get_property STATUS [get_runs impl_1]]"}
    open_run impl_1
    report_timing_summary -file timing.rpt
    report_utilization -file utilization.rpt
    report_utilization -hierarchical -hierarchical_depth 4 -file utilization_hier.rpt
    report_drc -file drc.rpt
    report_clock_utilization -file clocks.rpt
    report_power -file power.rpt
    if {[string first "All user specified timing constraints are met." [slurp timing.rpt]] < 0} {error "Timing is not met. See timing.rpt"}
    if {[llength [get_drc_violations -quiet -filter {SEVERITY == "Error" || SEVERITY == "Critical Warning"}]]} {error "Review drc.rpt"}
    write_hw_platform -fixed -include_bit -force -file [file normalize depth.xsa]
    file copy -force [one [glob [get_property DIRECTORY [get_runs impl_1]]/*_wrapper.pdi] PDI] hw.pdi
    puts "DEPTH_BOARD_OK"
}
if {[catch {build {*}$argv} err opts]} {puts stderr [dict get $opts -errorinfo]; exit 1}
exit 0
