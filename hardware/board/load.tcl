# Load a boot image over JTAG. Volatile: a power cycle clears it, and flash is never written.
# SPDX-License-Identifier: Apache-2.0
proc pick {} {
    set f {name =~ "*xcvm1802*"}
    set n [llength [targets -target-properties -filter $f]]
    if {$n != 1} {error "Expected exactly one XCVM1802 on JTAG, found $n"}
    targets -set -filter $f
}
if {[catch {
    set image [lindex $argv 0]
    if {![file isfile $image]} {error "No image at $image"}
    connect -url tcp:127.0.0.1:3121
    after 1000
    pick
    rst -por
    after 3000
    pick
    device program $image
    after 500
    puts [targets]
    puts "LOADED"
    disconnect
} why]} {puts stderr $why; exit 1}
exit 0
