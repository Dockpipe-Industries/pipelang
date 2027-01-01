; Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
; Engine test harness only. UI implementation belongs to the browser proof.
declare i64 @Select.Selection.Select(i64)
declare void @redraw(i32) #0

define void @probe(i64 %input) {
    %value = call i64 @Select.Selection.Select(i64 %input)
    %pixel = trunc i64 %value to i32
    call void @redraw(i32 %pixel)
    ret void
}

attributes #0 = { "wasm-import-module"="ui" "wasm-import-name"="redraw" }
