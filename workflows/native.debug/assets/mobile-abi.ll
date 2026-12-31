; Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
; Linux CPU-only harness for the Android scalar shared library. Keep
; syscalls in the process entry object, outside the library being tested.
@telemetry_samples = external constant [12 x i8]
@expected = private constant [12 x i8] c"001012220120"

declare i64 @Select.Selection.Select(i64)
declare i64 @Legacy.Legacy.Echo(i64)
declare i64 @NativeProof.TelemetryAlarm.Alarm.Next(i64, i64)

define i32 @run_checks() {
entry:
    %echo = call i64 @Legacy.Legacy.Echo(i64 -81985529216486896)
    %same = icmp eq i64 %echo, -81985529216486896
    %high = call i64 @Select.Selection.Select(i64 4294967296)
    %accepted = icmp eq i64 %high, 42
    %low = call i64 @Select.Selection.Select(i64 -4294967257)
    %rejected = icmp eq i64 %low, 7
    %threshold = and i1 %accepted, %rejected
    %abi = and i1 %same, %threshold
    br i1 %abi, label %sample, label %bad_abi

sample:
    %index = phi i64 [0, %entry], [%next, %advance]
    %state = phi i64 [0, %entry], [%result, %advance]
    %address = getelementptr [12 x i8], ptr @telemetry_samples, i64 0, i64 %index
    %input = load i8, ptr %address
    %value = zext i8 %input to i64
    %result = call i64 @NativeProof.TelemetryAlarm.Alarm.Next(i64 %state, i64 %value)
    %reference = getelementptr [12 x i8], ptr @expected, i64 0, i64 %index
    %digit = load i8, ptr %reference
    %expected_state = sub i8 %digit, 48
    %wide = zext i8 %expected_state to i64
    %matches = icmp eq i64 %result, %wide
    br i1 %matches, label %advance, label %bad_state

advance:
    %next = add i64 %index, 1
    %done = icmp eq i64 %next, 12
    br i1 %done, label %success, label %sample

bad_abi:
    ret i32 11

bad_state:
    ret i32 12

success:
    ret i32 0
}
