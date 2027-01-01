# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# GNU readelf --debug-dump=info for the LLVM 18 scalar fixtures.
function reject(reason) {
    print profile, source, reason > "/dev/stderr"
    exit 1
}

function check_value(name, kind, line, type, offset,    id) {
    id = ids[name]
    if (tags[id] != kind || depth[id] != 2 || declarations[id] != line)
        reject("wrong declaration for " name)
    if (names[types[id]] != type || tags[types[id]] != "base_type")
        reject("wrong type for " name)
    if (!(id in locations) || locations[id] != offset)
        reject("wrong stack location for " name)
}

function check_type(name, size, encoding,    id) {
    id = ids[name]
    if (tags[id] != "base_type" || sizes[id] != size || encodings[id] != encoding)
        reject("wrong representation for " name)
}

/Pointer Size:/ { pointerBytes = $NF }
/Abbrev Number:/ {
    split($1, parts, /[<>]/)
    current = "<0x" parts[4] ">"
    depth[current] = parts[2]
    tag = $NF
    sub(/^\(DW_TAG_/, "", tag)
    sub(/\)$/, "", tag)
    tags[current] = tag
    ++counts[tag]
    next
}
/DW_AT_producer/ { producer = $NF }
/DW_AT_name / {
    ids[$NF] = current
    names[current] = $NF
}
/DW_AT_type / { types[current] = $NF }
/DW_AT_byte_size / { sizes[current] = $NF }
/DW_AT_encoding / { encodings[current] = $NF }
/DW_AT_decl_line / { declarations[current] = $NF }
/DW_AT_frame_base .*DW_OP_reg2 / { stackBase[current] = 1 }
/DW_AT_location .*DW_OP_fbreg: [0-9]+\)$/ {
    sub(/\)$/, "", $NF)
    locations[current] = $NF
}

END {
    if (pointerBytes * 8 != width || producer != "PipeLang" ||
        counts["compile_unit"] != 1 || tags[ids[source]] != "compile_unit")
        reject("wrong compilation unit")
    if (profile == "release") {
        if (counts["formal_parameter"] || counts["variable"])
            reject("unexpected release variable records")
        exit 0
    }

    routine = ids[method]
    if (counts["subprogram"] != 1 || tags[routine] != "subprogram" ||
        !stackBase[routine] || names[types[routine]] != "int")
        reject("wrong method or frame base")
    check_type("int", 8, "(signed)")
    if (source == "Select.pipe") {
        if (counts["formal_parameter"] != 1 || counts["variable"] != 2)
            reject("wrong selection bindings")
        check_type("bool", 1, "(boolean)")
        check_value("input", "formal_parameter", 2, "int", 24)
        check_value("result", "variable", 3, "int", 16)
        check_value("accepted", "variable", 4, "bool", 15)
    } else {
        if (counts["formal_parameter"] != 2 || counts["variable"])
            reject("wrong alarm bindings")
        # RV32 spills two register pairs. RV64 stores two doublewords.
        first = (width == 32 ? 24 : 8)
        check_value("previous", "formal_parameter", 7, "int", first)
        check_value("sample", "formal_parameter", 7, "int", first - 8)
    }
}
