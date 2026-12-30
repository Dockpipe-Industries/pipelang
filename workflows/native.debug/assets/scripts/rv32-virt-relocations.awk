# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# LLVM 18 timer.o, with relaxation disabled. Input is the 900-byte
# .text.start template followed by the linked bytes, both from od -tu1.
function fail(message) {
    print "RV32 timer: " message > "/dev/stderr"
    exit 1
}

function readWord(site) {
    return bytes[site] + 256 * bytes[site + 1] + 65536 * bytes[site + 2] + 16777216 * bytes[site + 3]
}

function writeWord(site, value,    i) {
    for (i = 0; i < 4; i++) {
        bytes[site + i] = value % 256
        value = int(value / 256)
    }
}

# AUIPC followed by ADDI (PCREL_HI20/PCREL_LO12_I) or JALR (CALL_PLT).
# The low immediate is signed. Carry bit 11 into the upper field.
function relocate(site, destination, opcode,    high, low, displacement, upper) {
    high = readWord(site)
    low = readWord(site + 4)
    if (high % 128 != 23 || high >= 4096 || low % 128 != opcode || low >= 1048576)
        fail("unexpected relocation template at " site)
    displacement = destination - site
    if (displacement < 0 || displacement >= 65536)
        fail("destination outside fixture window")
    upper = int((displacement + 2048) / 4096)
    writeWord(site, high + upper * 4096)
    writeWord(site + 4, low + (displacement % 4096) * 1048576)
}

{
    for (column = 1; column <= NF; column++)
        bytes[count++] = $column + 0
}

END {
    if (count != 1800)
        fail("wrong timer text length")
    # Locations and targets are offsets from reset, in bytes. The linked
    # section boundaries come from the map and ELF layout checks.
    stackTop = 65536
    stackBottom = stackTop - 4096
    relocate(4, stackTop, 19)
    relocate(12, bss, 19)
    relocate(20, bss + 8, 19)
    relocate(40, stackBottom, 19)
    relocate(340, bss, 19)
    relocate(350, bss + 4, 19)
    relocate(364, samples, 19)
    relocate(380, 900, 103)
    relocate(746, stackTop, 19)
    relocate(768, stackBottom, 19)
    for (site = 0; site < 900; site++) {
        if (bytes[site] != bytes[900 + site])
            fail("linked instruction differs at byte " site)
    }
}
