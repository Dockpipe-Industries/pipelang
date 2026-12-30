# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Review the whole linked fixture, including error paths and padding.
# Input is llvm-objdump --no-show-raw-insn -d.
$1 ~ /^[0-9a-f]+:$/ {
    count++
    if ($2 == "rep" && ($3 == "stosl" || $3 == "scasl"))
        next
    if ($2 ~ /^(addb|addl|andb|andl|calll|cld|cli|cmpb|cmpl|decl|hlt|incl|int3|iretl)$/)
        next
    if ($2 ~ /^(ja|jae|jb|je|jge|jl|jmp|jne|leal|lgdtl|lidtl|ljmpl|movb|movl|movw|movzbl)$/)
        next
    if ($2 ~ /^(nop|orl|outb|popal|popl|pushal|pushl|retl|sbbl|setl|shll|shrl|stc|sti|subl|testb|testl|xorl)$/)
        next
    print "unreviewed i586 instruction", $0 > "/dev/stderr"
    exit 1
}
END {
    if (!count)
        exit 1
}
