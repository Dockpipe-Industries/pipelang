# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# GNU readelf -W -h -S -l -s. This is the QEMU virt timer fixture only.
function require(condition, message) {
    if (!condition) {
        failed = 1
        print "RV32 layout: " message > "/dev/stderr"
        exit 1
    }
}

function hex(value,    position, result) {
    sub(/^0x/, "", value)
    require(value ~ /^[0-9a-fA-F]+$/ && length(value) <= 8, "invalid ELF32 number")
    result = 0
    for (position = 1; position <= length(value); position++)
        result = result * 16 + index("0123456789abcdef", tolower(substr(value, position, 1))) - 1
    return result
}

BEGIN {
    origin = hex("80000000")
    top = origin + 65536
    bottom = top - 4096
    expected[".text"] = "AX"
    expected[".rodata"] = "A"
    expected[".bss"] = "WA"
    alarm = "NativeProof.TelemetryAlarm.Alarm.Next"
}

FILENAME == ARGV[1] {
    if (NF == 5 && $5 in expected)
        output = $5
    if (/:\(/ && $1 ~ /^[[:xdigit:]]+$/ && hex($1) >= origin) {
        require(NF == 5 && hex($1) == hex($2), "invalid input contribution")
        input = $5
        if (input ~ /^(debug|release)\.o:/) {
            split(input, parts, ":")
            if (producer == "")
                producer = parts[1]
            require(producer == parts[1], "mixed alarm profiles")
            sub(/^(debug|release)\.o:/, "alarm.o:", input)
        }
        require(!(input in contribution), "duplicate input " input)
        contribution[input] = output
        location[input] = hex($1)
        extent[input] = hex($3)
    }
    # LLD prints the location counter alongside symbol assignments, not
    # necessarily the expression value. Read stack symbols from ELF only.
    if (NF == 5 && $5 in expected) {
        require(!($5 in mapSize), "duplicate map entry " $5)
        require(hex($1) == hex($2), "map load and runtime addresses differ")
        mapAddress[$5] = hex($1)
        mapSize[$5] = hex($3)
    }
    next
}

function checkInput(input, section, startAddress, lengthBytes) {
    require(input in contribution && contribution[input] == section &&
            location[input] == startAddress && extent[input] == lengthBytes,
            "wrong map contribution " input)
    delete contribution[input]
}

$1 == "Class:" { elf32 = ($2 == "ELF32") }
$1 == "Data:" { little = /little endian/ }
$1 == "Type:" { executable = ($2 == "EXEC") }
$1 == "Machine:" { riscv = ($2 == "RISC-V") }
$1 == "Flags:" { soft = ($2 == "0x1," && /soft-float ABI/) }
$1 == "Entry" && $2 == "point" { entry = hex($NF) }

/^ *\[ *[0-9]+\]/ {
    sub(/^ *\[ *[0-9]+\] +/, "")
    if ($7 !~ /A/)
        next
    name = $1
    require(name in expected && !(name in size), "unexpected allocated section " name)
    require($7 == expected[name], "section flags for " name)
    require($2 == (name == ".bss" ? "NOBITS" : "PROGBITS"), "section type for " name)
    address[name] = hex($3)
    offset[name] = hex($4)
    size[name] = hex($5)
}

$1 == "LOAD" {
    loads++
    fileOffset[loads] = hex($2)
    start[loads] = hex($3)
    require(start[loads] == hex($4), "virtual and physical addresses differ")
    alignment = hex($NF)
    require(alignment == 4096 && start[loads] % alignment == fileOffset[loads] % alignment,
            "wrong load alignment")
    fileSize[loads] = hex($5)
    memory[loads] = hex($6)
    rights[loads] = $7
    if (NF == 9)
        rights[loads] = $7 $8
    require(start[loads] >= origin && start[loads] + memory[loads] <= bottom, "load exceeds image window")
}

$1 ~ /^(TLS|INTERP|DYNAMIC)$/ { require(0, "unexpected program header " $1) }
$1 == "GNU_STACK" {
    stackHeaders++
    require($7 == "RW" && NF == 8, "unexpected stack flags")
}
$1 ~ /^[0-9]+:$/ && $7 == "UND" && $1 != "0:" { require(0, "unresolved symbol " $8) }
$1 ~ /^[0-9]+:$/ && ($4 == "FUNC" || $8 == alarm) {
    require($4 == "FUNC" && $5 == "GLOBAL" && $8 == alarm && !alarmBytes,
            "unexpected function " $8)
    alarmStart = hex($2)
    alarmBytes = $3 + 0
}
$1 ~ /^[0-9]+:$/ && $8 ~ /^(_start|__stack_top|__stack_bottom|__bss_start|__bss_end|telemetry_samples|cursor|state)$/ {
    require(!($8 in symbol), "duplicate symbol " $8)
    symbol[$8] = hex($2)
}

END {
    if (failed)
        exit 1
    require(elf32 && little && executable && riscv && soft, "wrong ELF identity")
    require(entry == origin && symbol["_start"] == origin, "wrong reset entry")
    require(symbol["__stack_bottom"] == bottom && symbol["__stack_top"] == top, "wrong stack bounds")
    require(stackHeaders == 1, "missing or duplicate stack header")
    require(loads == 3 && rights[1] == "RE" && rights[2] == "R" && rights[3] == "RW", "unexpected load permissions")
    require(start[1] == origin && size[".text"] == memory[1], "wrong text range")
    require(fileSize[1] == memory[1] && fileSize[2] == memory[2] && fileSize[3] == 0, "unexpected load sizes")
    require(start[2] == origin + memory[1] && start[3] == start[2] + memory[2], "noncontiguous image")
    require(fileOffset[2] == fileOffset[1] + fileSize[1], "noncontiguous file data")
    require(address[".text"] == origin && address[".rodata"] == start[2], "wrong section addresses")
    for (name in mapSize)
        require(name in size, "map section absent from ELF " name)
    for (name in size) {
        require(name in mapSize && mapSize[name] == size[name] && mapAddress[name] == address[name],
                "map differs from ELF for " name)
        require(offset[name] == fileOffset[1] + address[name] - origin, "wrong file offset for " name)
    }
    padding = size[".rodata"] - 12
    require(padding >= 0 && padding < 4 && start[3] % 4 == 0, "unexpected read-only padding")
    require(start[3] == start[2] + size[".rodata"], "wrong telemetry input length")
    require(symbol["telemetry_samples"] == start[2], "wrong telemetry input address")
    require(address[".bss"] == start[3] && size[".bss"] == memory[3], "wrong BSS range")
    require(symbol["__bss_start"] == start[3] && symbol["__bss_end"] == start[3] + memory[3], "wrong BSS symbols")
    require(symbol["cursor"] == start[3] && symbol["state"] == start[3] + 4, "wrong timer state addresses")
    require(alarmStart > origin && alarmBytes > 0 && alarmStart + alarmBytes == start[2],
            "alarm does not occupy the text tail")
    checkInput("timer.o:(.text.start)", ".text", origin, alarmStart - origin)
    checkInput("timer.o:(.text)", ".text", alarmStart, 0)
    checkInput("alarm.o:(.text)", ".text", alarmStart, alarmBytes)
    checkInput("timer.o:(.rodata)", ".rodata", start[2], 12)
    checkInput("timer.o:(.bss)", ".bss", start[3], 8)
    require(memory[3] == 8, "unexpected timer state size")
    for (input in contribution)
        require(0, "unexpected map contribution " input)
    print fileOffset[1], start[3] - origin, memory[1], 12, 0,
          padding, memory[3], bottom - symbol["__bss_end"], alarmStart - origin, alarmBytes, producer
}
