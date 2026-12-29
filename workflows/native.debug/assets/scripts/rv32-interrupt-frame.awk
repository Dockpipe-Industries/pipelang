# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Match the non-relaxed QEMU virt harness around the compiler-generated leaf.
function reject(reason) {
    print "RV32 interrupt: " reason > "/dev/stderr"
    exit 1
}

function halfword(pc) {
    return data[pc] + 256 * data[pc + 1]
}

function expect(pc, value, label) {
    if (halfword(pc) != value)
        reject(sprintf("%s at .text+0x%x", label, pc))
}

{
    for (i = 1; i <= NF; ++i)
        data[count++] = $i
}

END {
    if (count != alarm || handler <= 0 || handler + 62 >= restore || restore + 126 != verify || verify >= alarm)
        reject("unexpected handler or restore bounds")

    # C.ADDI16SP -128. Register xN is saved at byte offset 4*N. x0 is
    # immutable and x2 holds the stack pointer, leaving two unused slots.
    expect(handler, 28953, "expected 128-byte interrupt frame")
    save = handler + 2
    load = restore
    for (reg = 1; reg <= 31; ++reg) {
        if (reg == 2)
            continue
        # C.SWSP splits offset bits [5:2] and [7:6].
        storeOffset = (reg % 16) * 512 + int(reg / 16) * 128
        expect(save, 49154 + storeOffset + 4 * reg, "incorrect save for x" reg)
        # C.LI xN,0 must precede C.LWSP. This makes a lost restore visible.
        expect(load, 16385 + 128 * reg, "missing clobber for x" reg)
        loadOffset = int(reg / 8) % 2 * 4096 + (reg % 8) * 16 + int(reg / 16) * 4
        expect(load + 2, 16386 + 128 * reg + loadOffset, "incorrect restore for x" reg)
        save += 2
        load += 4
    }
    expect(load, 24841, "expected interrupt frame release")
    expect(load + 2, 115, "expected mret")
    expect(load + 4, 12320, "expected mret")

    # Locate the linked AUIPC ra,0 / JALR ra,offset(ra) pair. Its signed
    # displacement is relative to AUIPC, not to the second instruction.
    for (pc = 0; pc < alarm; pc += width) {
        width = halfword(pc) % 4 == 3 ? 4 : 2
        if (pc == handler || pc == restore || pc == verify)
            boundaries++
        if (pc < save || pc + 8 > restore || halfword(pc) != 151 || halfword(pc + 2) != 0)
            continue
        if (halfword(pc + 4) != 32999 || halfword(pc + 6) % 16 != 0)
            continue
        displacement = int(halfword(pc + 6) / 16)
        if (displacement >= 2048)
            displacement -= 4096
        if (pc + displacement == alarm)
            calls++
    }
    if (boundaries != 3 || calls != 1)
        reject("missing instruction boundary or unique alarm call")
    print "interruptBytes=128 savedRegisters=30 alarmCalls=1"
}
