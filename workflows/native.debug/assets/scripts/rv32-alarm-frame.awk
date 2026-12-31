# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Deliberately narrow proof for the linked RV32 alarm leaf. Only argument
# registers, forward local branches and a single fixed stack frame are allowed.
function bits(value, first, width) {
    return int(value / (2 ^ first)) % (2 ^ width)
}

function reject(reason) {
    printf "RV32 alarm+0x%x: %s\n", pc, reason > "/dev/stderr"
    exit 1
}

function argument(reg) {
    return reg >= 10 && reg <= 13
}

# Because every edge is forward, all predecessors have been processed when
# we visit an instruction. Retain only words written on every incoming path.
function edge(target, depth,    slot) {
    if (target <= pc || target >= size)
        reject("branch escapes leaf or does not advance")
    if (target in frame && frame[target] != depth)
        reject("inconsistent stack depth at join")
    for (slot = 0; slot < depth; slot += 4) {
        if (!(target in frame))
            written[target, slot] = written[pc, slot]
        else if (!written[pc, slot])
            written[target, slot] = 0
    }
    frame[target] = depth
}

function jumpOffset(word) {
    # C.J immediate bits 11,4,9:8,10,6,7,3:1,5 in instruction order.
    return -2048 * bits(word, 12, 1) + 16 * bits(word, 11, 1) + 256 * bits(word, 9, 2) \
        + 1024 * bits(word, 8, 1) + 64 * bits(word, 7, 1) + 128 * bits(word, 6, 1) \
        + 2 * bits(word, 3, 3) + 32 * bits(word, 2, 1)
}

function branchOffset(word) {
    return -256 * bits(word, 12, 1) + 8 * bits(word, 10, 2) + 64 * bits(word, 5, 2) \
        + 2 * bits(word, 3, 2) + 32 * bits(word, 2, 1)
}

function checkLong(word,    opcode, op) {
    opcode = bits(word, 0, 7)
    op = bits(word, 12, 3)
    if (!argument(bits(word, 7, 5)) || !argument(bits(word, 15, 5)))
        reject("non-argument arithmetic register")
    if (opcode == 19 && (op == 2 || op == 3 || op == 4))
        return  # SLTI, SLTIU, XORI
    if (opcode == 51 && op == 2 && bits(word, 25, 7) == 0 && argument(bits(word, 20, 5)))
        return  # SLT
    reject("unexpected wide instruction")
}

function compressedArithmetic(word,    dest, source) {
    if (word == 1)
        return 1  # C.NOP
    dest = bits(word, 7, 5)
    source = bits(word, 2, 5)
    if (bits(word, 0, 2) == 2 && bits(word, 12, 4) == 8)
        return argument(dest) && argument(source)  # C.MV
    if (bits(word, 0, 2) != 1)
        return 0
    if (bits(word, 13, 3) == 2)
        return argument(dest)  # C.LI
    if (bits(word, 10, 6) == 35 && bits(word, 5, 2) == 2)
        return argument(8 + bits(word, 7, 3)) && argument(8 + bits(word, 2, 3))  # C.OR
    return 0
}

function checkShort(word,    quadrant, op, dest, source, offset, encoding) {
    encoding = sprintf("%04x", word)
    quadrant = bits(word, 0, 2)
    op = bits(word, 13, 3)
    dest = bits(word, 7, 5)
    source = bits(word, 2, 5)
    if (pc == 0) {
        # C.ADDI sp,-32 or C.ADDI sp,-16
        if (encoding == "1101")
            maximum = 32
        else if (encoding == "1141")
            maximum = 16
        else
            reject("unexpected frame allocation")
        edge(pc + 2, maximum)
        return
    }
    if (encoding == "8082") {  # C.JR ra
        if (frame[pc] != 0)
            reject("return with live frame")
        returns++
        return
    }
    if (!frame[pc])
        reject("expected return after stack restoration")
    if ((maximum == 32 && encoding == "6105") || (maximum == 16 && encoding == "0141")) {
        edge(pc + 2, 0)
        return
    }
    if (quadrant == 2 && op == 6 && argument(source)) {
        offset = bits(word, 9, 4) * 4 + bits(word, 7, 2) * 64
        if (offset >= frame[pc])
            reject("out-of-frame store")
        written[pc, offset] = 1
        stores++
    } else if (quadrant == 2 && op == 2 && argument(dest)) {
        offset = bits(word, 12, 1) * 32 + bits(word, 4, 3) * 4 + bits(word, 2, 2) * 64
        if (offset >= frame[pc] || !written[pc, offset])
            reject("load outside initialized frame")
        loads++
    } else if (quadrant == 1 && op == 5) {
        edge(pc + jumpOffset(word), frame[pc])
        return
    } else if (quadrant == 1 && (op == 6 || op == 7) && argument(8 + bits(word, 7, 3))) {
        edge(pc + branchOffset(word), frame[pc])
    } else if (!compressedArithmetic(word)) {
        reject("unexpected compressed instruction")
    }
    edge(pc + 2, frame[pc])
}

{
    for (i = 1; i <= NF; ++i)
        data[size++] = $i
}

END {
    if (size != expected || size < 6)
        reject("missing or truncated alarm")
    frame[0] = 0
    for (pc = 0; pc < size; pc += width) {
        if (!(pc in frame))
            reject("unreachable instruction")
        word = data[pc] + 256 * data[pc + 1]
        width = word % 4 == 3 ? 4 : 2
        if (pc + width > size)
            reject("incomplete instruction")
        if (width == 2) {
            checkShort(word)
        } else {
            if (!frame[pc] || (pc + 2) in frame)
                reject("bad frame or branch into wide instruction")
            checkLong(word + 65536 * data[pc + 2] + 16777216 * data[pc + 3])
            edge(pc + 4, frame[pc])
        }
    }
    if (!returns)
        reject("missing return")
    printf "alarmBytes=%d stackBytes=%d stores=%d loads=%d returns=%d\n", size, maximum, stores, loads, returns
}
