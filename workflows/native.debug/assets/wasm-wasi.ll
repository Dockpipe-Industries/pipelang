; Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
; Preview 1 test harness. Descriptor 3 exists only for the granted case.
@filename = private constant [11 x i8] c"control.txt"
declare i64 @Select.Selection.Select(i64)
declare i32 @path_open(i32, i32, ptr, i32, i32, i64, i64, i32, ptr) #0
declare i32 @fd_close(i32) #1
declare void @proc_exit(i32) #2

define void @_start() {
    %fd = alloca i32
    %code = call i32 @path_open(i32 3, i32 0, ptr @filename, i32 11, i32 0, i64 2, i64 0, i32 0, ptr %fd)
    %opened = icmp eq i32 %code, 0
    br i1 %opened, label %close, label %denied
close:
    %file = load i32, ptr %fd
    %status = call i32 @fd_close(i32 %file)
    %closed = icmp eq i32 %status, 0
    br i1 %closed, label %granted, label %failed
granted:
    %answer = call i64 @Select.Selection.Select(i64 39)
    %result = trunc i64 %answer to i32
    call void @proc_exit(i32 %result)
    unreachable
denied:
    call void @proc_exit(i32 %code)
    unreachable
failed:
    call void @proc_exit(i32 127)
    unreachable
}

attributes #0 = { "wasm-import-module"="wasi_snapshot_preview1" "wasm-import-name"="path_open" }
attributes #1 = { "wasm-import-module"="wasi_snapshot_preview1" "wasm-import-name"="fd_close" }
attributes #2 = { "wasm-import-module"="wasi_snapshot_preview1" "wasm-import-name"="proc_exit" }
