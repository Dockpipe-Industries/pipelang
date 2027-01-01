# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Read od -An -v -tu1 output. Inspect types, imports, memories and section
# boundaries. An engine still has to validate and execute the module.
function require(ok, reason) {
    if (!ok) {
        print target ": WebAssembly byte " position ": " reason > "/dev/stderr"
        exit 1
    }
}

function byte(    status) {
    require(position < boundary, "field outside section")
    if (column > NF) {
        status = getline
        require(status == 1, "truncated module")
        column = 1
    }
    position++
    return $(column++) + 0
}

function unsigned32(    value,scale,part,i) {
    scale = 1
    for (i = 0; i < 5; i++) {
        part = byte()
        require(i < 4 || part < 16, "unsigned LEB128 overflow")
        value += (part % 128) * scale
        if (part < 128) return value
        scale *= 128
    }
}

function identifier(    size,value,c) {
    size = unsigned32()
    require(size <= boundary - position, "truncated name")
    while (size-- > 0) {
        c = byte()
        require(c >= 32 && c < 127, "expected printable ASCII import or section name")
        value = value sprintf("%c", c)
    }
    return value
}

function value_type(    code) {
    code = byte()
    require(code in value_types, "unsupported value type")
    return value_types[code]
}

function type_list(    count,types) {
    count = unsigned32()
    while (count-- > 0) {
        if (types != "") types = types ","
        types = types value_type()
    }
    return types
}

function function_types(    i) {
    type_count = unsigned32()
    for (i = 0; i < type_count; i++) {
        require(byte() == 96, "expected a core function type")
        parameters[i] = type_list()
        results[i] = type_list()
    }
}

function type_index(    id) {
    id = unsigned32()
    require(id < type_count, "unknown function type index")
    return id
}

function limits(memory,    flags,minimum,maximum) {
    flags = unsigned32()
    if (memory)
        require(flags == 1 || flags == 3, "expected bounded wasm32 memory")
    else
        require(flags <= 1, "unsupported table limits")
    minimum = unsigned32()
    if (flags % 2) {
        maximum = unsigned32()
        require(maximum >= minimum, "inverted limits")
    }
    if (memory) {
        require(maximum <= 65536, "memory exceeds wasm32")
        print "memory", minimum, maximum, (flags == 3 ? "true" : "false")
    }
    return sprintf("%.0f", minimum) OFS (flags % 2 ? sprintf("%.0f", maximum) : "null")
}

function imports(    count,module,name,kind,type,mutable) {
    count = unsigned32()
    while (count-- > 0) {
        module = identifier()
        name = identifier()
        kind = byte()
        require(kind in kinds, "unknown import kind")
        if (module ~ /^wasi[_:]/)
            require(target == "wasm32-wasi" && module == "wasi_snapshot_preview1", "wrong WASI namespace")
        if (kind == 0 || kind == 4) {
            if (kind == 4) require(byte() == 0, "unsupported tag attribute")
            type = type_index()
            require(kind != 4 || results[type] == "", "tag type cannot have results")
            print "import", module, name, kinds[kind], parameters[type], results[type]
        } else if (kind == 1) {
            type = value_type()
            require(type == "funcref" || type == "externref", "unsupported table reference type")
            print "import", module, name, kinds[kind], type, limits(0)
        } else if (kind == 2) {
            print "import", module, name, kinds[kind]
            limits(1)
        } else if (kind == 3) {
            type = value_type()
            mutable = byte()
            require(mutable <= 1, "invalid global mutability")
            print "import", module, name, kinds[kind], type, (mutable ? "true" : "false")
        }
    }
}

function skip(size,    available) {
    require(size <= boundary - position, "truncated payload")
    while (size > 0) {
        if (column > NF) {
            require((getline) == 1, "truncated module")
            column = 1
        }
        available = NF - column + 1
        if (available > size) available = size
        column += available
        position += available
        size -= available
    }
}

BEGIN {
    OFS = "\t"
    kinds[0] = "function"
    kinds[1] = "table"
    kinds[2] = "memory"
    kinds[3] = "global"
    kinds[4] = "tag"
    value_types[127] = "i32"
    value_types[126] = "i64"
    value_types[125] = "f32"
    value_types[124] = "f64"
    value_types[123] = "v128"
    value_types[112] = "funcref"
    value_types[111] = "externref"
    column = 1
    boundary = total
    require(total >= 8 && byte() == 0, "bad wasm magic")
    require(byte() == 97 && byte() == 115 && byte() == 109, "bad wasm magic")
    require(byte() == 1 && byte() == 0 && byte() == 0 && byte() == 0, "wrong version")
    while (position < total) {
        boundary = total
        section = byte()
        size = unsigned32()
        require(size <= total - position, "truncated section")
        boundary = position + size
        require(section <= 13, "unknown section")
        if (section != 0) require(!seen[section]++, "duplicate section")
        if (section == 1) {
            function_types()
        } else if (section == 2) {
            imports()
        } else if (section == 3) {
            functions = unsigned32()
            require(functions > 0, "empty function section")
            for (i = 0; i < functions; i++) type_index()
        } else if (section == 5) {
            memories = unsigned32()
            while (memories-- > 0) limits(1)
        } else if (section == 10) {
            require(functions > 0 && unsigned32() == functions, "function and code counts differ")
            for (i = 0; i < functions; i++) {
                body = unsigned32()
                require(body >= 2, "truncated function body")
                skip(body)
            }
        } else {
            if (section == 0) {
                custom = identifier()
                require(custom != "linking" && custom !~ /^reloc[.]/, "relocatable input at link stage")
                if (custom == "pipelang.target" && expected_objects > 0) {
                    # LLD concatenates one marker per PipeLang object.
                    require(!tagged++, "duplicate target section")
                    require(boundary - position == expected_objects * length(target), "wrong target marker length")
                    while (position < boundary) {
                        for (i = 1; i <= length(target); i++)
                            require(sprintf("%c", byte()) == substr(target, i, 1), "mixed target markers")
                    }
                }
            }
            skip(boundary - position)
        }
        require(position == boundary, "unexpected section tail")
    }
    require(seen[10] && seen[3], "missing linked function or code section")
    require(!expected_objects || tagged, "missing target markers")
    exit
}
