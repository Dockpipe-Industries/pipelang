#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -eu
# No service directories or host session activation on this bus.
cat >private.conf <<'XML'
<busconfig>
  <type>session</type>
  <listen>unix:tmpdir=/tmp</listen>
  <policy context="default">
    <allow user="*"/>
    <allow own="*"/>
    <allow send_destination="*"/>
    <allow receive_sender="*"/>
  </policy>
</busconfig>
XML
exec dbus-run-session --config-file="$PWD/private.conf" -- bash -c '
    export PIPEVIEW_TEST_BUS="$DBUS_SESSION_BUS_ADDRESS"
    exec bash "$1" "$2" portal
' test "$(dirname "$0")/WindowTest.sh" "$1"
