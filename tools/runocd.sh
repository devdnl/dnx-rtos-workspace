#!/usr/bin/env bash

# kernel configuration of the target: argument (default: app-kernel of the project PROJECT, default
# example), e.g. tools/runocd.sh projects/hil/config/app-kernel
config="${1:-projects/${PROJECT:-example}/config/app-kernel}"

get_target_name() {
    echo $(cat "$config/project/project_flags.h" | grep  -oP '^#\s*define\s+__CPU_ARCH__\s+(.*)' | sed 's/^#s*define __CPU_ARCH__ //g')
}

target=$(get_target_name)

echo "OCD target: '$target'"

if [ "$target" == "stm32f1" ]; then
    openocd -f interface/stlink.cfg -f target/stm32f1x.cfg -c "init"
elif [ "$target" == "stm32f3" ]; then
    openocd -f interface/stlink.cfg -f target/stm32f3x.cfg -c "init"
elif [ "$target" == "stm32f4" ]; then
    openocd -f interface/stlink.cfg -f target/stm32f4x.cfg -c "init"
elif [ "$target" == "stm32f7" ]; then
    openocd -f interface/stlink.cfg -f target/stm32f7x.cfg -c "init"
elif [ "$target" == "stm32h7" ]; then
    openocd -f interface/stlink.cfg -f target/stm32h7x_dual_bank.cfg -c "init"
elif [ "$target" == "rp20xx" ]; then
    openocd -f interface/cmsis-dap.cfg -f target/rp2040.cfg -c "adapter speed 5000"
elif [ "$target" == "rp23xx" ]; then
    # SYSRESETREQ of RP2350 resets only one core. OpenOCD resets core 0 and then (50 ms later) core 1,
    # which is already started by the system: core 1 stays in the bootrom and the system hangs.
    # Core 0 is reset once more after "reset run", it starts core 1 from the beginning.
    openocd -f interface/cmsis-dap.cfg -f target/rp2350.cfg -c "adapter speed 5000" \
        -c 'rp2350.cm0 configure -event reset-end {
                if {[rp2350.cm0 curstate] ne "halted"} { rp2350.cm0 mww 0xE000ED0C 0x05FA0004 }
            }'
else
    echo "Unknown target: '$target'."
fi
