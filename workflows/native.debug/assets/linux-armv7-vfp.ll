; Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
; Independent ABI control for the armhf caller in linux-armv7-entry.s.
target triple = "armv7-unknown-linux-gnueabihf"

define double @check_vfp_arguments(double %left, double %right) nounwind {
    %sum = fadd double %left, %right
    ret double %sum
}
