# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Independent encoding check for these RV32IMC fixtures, not a disassembler.
# Input is little-endian .text bytes from od -An -v -tu1.
function bits(value, first, width) {
    return int(value / (2 ^ first)) % (2 ^ width)
}

function reject(reason) {
    printf "RV32 .text+0x%x: %s\n", cursor, reason > "/dev/stderr"
    exit 1
}

function compressed(word,    quadrant, op, dest, high, group, imm) {
    quadrant = bits(word, 0, 2)
    op = bits(word, 13, 3)
    dest = bits(word, 7, 5)
    high = bits(word, 12, 1)
    imm = bits(word, 2, 5) + high * 32
    if (quadrant == 0) {
        # ADDI4SPN needs a nonzero immediate. Permit LW and SW only.
        if (op == 0)
            return bits(word, 5, 8) != 0
        return op == 2 || op == 6
    }
    if (quadrant == 1) {
        if (op == 3)
            return imm != 0 && dest != 0
        if (op == 4) {
            group = bits(word, 10, 2)
            if (group == 2)
                return 1  # ANDI has a signed immediate.
            if (group == 3)
                return !high  # Exclude word operations and extended arithmetic.
            return !high && imm != 0
        }
        # ADDI/NOP, JAL, LI, J, BEQZ, BNEZ
        return op != 2 || dest != 0
    }
    if (op == 0)
        return !high && dest != 0 && imm != 0
    if (op == 2 || op == 4)
        return dest != 0  # LWSP, JR, JALR, MV, ADD. Exclude EBREAK.
    return op == 6
}

function ordinary(word,    opcode, funct3, funct7) {
    opcode = bits(word, 0, 7)
    funct3 = bits(word, 12, 3)
    funct7 = bits(word, 25, 7)
    if (opcode == 3)  # LOAD
        return funct3 <= 2 || funct3 == 4 || funct3 == 5
    if (opcode == 35)  # STORE
        return funct3 <= 2
    if (opcode == 19) {  # Immediate arithmetic
        if (funct3 == 1)
            return funct7 == 0
        if (funct3 == 5)
            return funct7 == 0 || funct7 == 32
        return 1
    }
    if (opcode == 51)  # Register arithmetic, including M
        return funct7 <= 1 || (funct7 == 32 && (funct3 == 0 || funct3 == 5))
    if (opcode == 99)  # Conditional branch
        return funct3 != 2 && funct3 != 3
    if (opcode == 103)  # JALR
        return funct3 == 0
    return opcode == 23 || opcode == 55 || opcode == 111  # AUIPC, LUI, JAL
}

BEGIN {
    cursor = 0
    count = 0
    # Exact encoded operations in rv32-virt-timer.s, each expected once.
    split("30047073 30529073 30429073 30046073 342022f3 341022f3 30401073 34129073 30200073", machine)
    for (i in machine)
        required[machine[i]] = 1
}

{
    for (i = 1; i <= NF; ++i)
        octet[count++] = $i
}

END {
    if (count != lengthBytes || !count)
        reject("missing or truncated instruction stream")
    while (cursor < count) {
        if (cursor == scalarStart)
            atBoundary = 1
        if (cursor + 2 > count)
            reject("truncated halfword")
        word = octet[cursor] + 256 * octet[cursor + 1]
        if (word % 4 != 3) {
            if (!compressed(word))
                reject(sprintf("unexpected compressed encoding %04x", word))
            shortCount++
            cursor += 2
            continue
        }
        if (cursor + 4 > count)
            reject("truncated instruction")
        word += 65536 * octet[cursor + 2] + 16777216 * octet[cursor + 3]
        if (!ordinary(word)) {
            key = sprintf("%08x", word)
            if (mode != "timer" || cursor >= scalarStart || !(key in required) || key in seen)
                reject("unexpected encoding " key)
            seen[key] = 1
            machineCount++
        } else {
            longCount++
        }
        cursor += 4
    }
    if (!atBoundary)
        reject("scalar entry is not an instruction boundary")
    if (mode == "timer" && machineCount != 9)
        reject("incomplete machine instruction set")
    printf "bytes=%d compressed=%d integer32=%d machine=%d\n", count, shortCount, longCount, machineCount
}
