# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Sourced by the contained native.x11 workflow.
identifier_lease_source="$assets/IdentifierLease.pipe"
compile_borrowed_identifier() {
    "$compiler" --source "$1" --entry NativeProof.X11.BorrowedIdentifier.Run --target linux-x64 \
        --c-interop-cxx "$cxx" --c-interop-symbol borrowed_identifier --c-interop-borrow-identifier \
        --c-interop-include "$assets" --profile "$2" --output "$3" "${@:4}"
}

sed 's/return status;/writeCInt(status);\n        return 0;/' "$assets/IdentifierText.pipe" > "$work/text-reply.pipe"
for profile in debug release; do
    "$compiler" --source "$work/text-reply.pipe" --entry NativeProof.X11.IdentifierText.Run \
        --target linux-x64 --profile "$profile" --output "$work/text-reply-$profile.o" \
        --c-interop-symbol text_reply --c-interop-cxx "$cxx" --c-interop-include "$assets" \
        --c-interop-borrow-identifier --c-interop-output-bytes 4
    compile_lease "$assets/IdentifierText.pipe" IdentifierText leased_text "$profile" "$work/leased-text-$profile.o"
    "$compiler" --source "$assets/IdentifierText.pipe" --entry NativeProof.X11.IdentifierText.Run \
        --target linux-x64 --profile "$profile" --output "$work/borrowed-text-$profile.o" \
        --c-interop-symbol borrowed_text --c-interop-cxx "$cxx" --c-interop-include "$assets" \
        --c-interop-borrow-identifier
    "$compiler" --source "$assets/BorrowedPacket.pipe" --entry NativeProof.X11.BorrowedPacket.Run \
        --target linux-x64 --profile "$profile" --output "$work/packet-$profile.o" \
        --c-interop-symbol borrowed_packet --c-interop-cxx "$cxx" --c-interop-include "$assets" \
        --c-interop-borrow-identifier --c-interop-output-bytes 16
    "$compiler" --source "$assets/BorrowedReply.pipe" --entry NativeProof.X11.BorrowedReply.Run \
        --target linux-x64 --profile "$profile" --output "$work/reply-$profile.o" \
        --c-interop-symbol borrowed_reply --c-interop-cxx "$cxx" --c-interop-include "$assets" \
        --c-interop-borrow-identifier --c-interop-output-words 2
    compile_borrowed_identifier "$assets/BorrowedIdentifier.pipe" "$profile" "$work/borrowed-$profile.o"
    compile_lease "$identifier_lease_source" IdentifierLease start_identifier "$profile" "$work/identifier-lease-$profile.o"
    compile_lease "$assets/LexicalIdentifier.pipe" LexicalIdentifier lexical_identifier "$profile" "$work/lexical-identifier-$profile.o"
    "$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -pthread -I "$sdk/include" -I "$assets" \
        "$assets/TemporaryIdentifierLeaseTest.cpp" "$work/identifier-lease-$profile.o" \
        "$work/text-reply-$profile.o" "$work/borrowed-text-$profile.o" "$work/leased-text-$profile.o" \
        "$work/packet-$profile.o" "$work/reply-$profile.o" "$work/borrowed-$profile.o" "$work/lexical-identifier-$profile.o" \
        -o "$work/identifier-lease-$profile"
    env -i "$work/identifier-lease-$profile"
    printf 'Borrowed and managed numeric identifier leases and zeroed local records passed in %s\n' "$profile"
done

reject_identifier_lease() {
    local label=$1 rewrite=$2 diagnostic=$3
    local source="$work/identifier-lease-$label.pipe"
    local log="$work/identifier-lease-$label.log"
    local object="$work/identifier-lease-$label.o"
    sed "$rewrite" "$identifier_lease_source" > "$source"
    if compile_lease "$source" IdentifierLease start_identifier release "$object" > "$log" 2>&1; then
        printf 'Unexpected acceptance of identifier lease %s\n' "$label" >&2
        exit 1
    fi
    grep -F "$diagnostic" "$log"
    test ! -e "$object"
}

reject_identifier_lease parent 's/Release(parent, identifier)/Release(other, identifier)/' 'numeric lease requires'
reject_identifier_lease name 's/Release(parent, identifier)/Release(parent, temporary)/' 'numeric lease requires'
reject_identifier_lease initialization 's/Record settings = zeroed()/Record settings = 0/' 'zeroed'

reject_lexical_identifier() {
    local label=$1 diagnostic=$2
    local source="$work/lexical-$label.pipe"
    local object="$work/lexical-$label.o"
    local log="$work/lexical-$label.log"
    if compile_lease "$source" LexicalIdentifier lexical_identifier release "$object" > "$log" 2>&1; then
        printf 'Unexpected acceptance of lexical identifier %s\n' "$label" >&2
        exit 1
    fi
    grep -F "$diagnostic" "$log"
    test ! -e "$object"
}

lexical_source="$assets/LexicalIdentifier.pipe"
parent_diagnostic='release must match the parent owners and acquired unsigned handle'
sed 's/Release(parent, identifier)/Release(other, identifier)/' "$lexical_source" > "$work/lexical-parent.pipe"
reject_lexical_identifier parent "$parent_diagnostic"
sed 's/Release(parent, identifier)/Release(parent, temporary)/' "$lexical_source" > "$work/lexical-identity.pipe"
reject_lexical_identifier identity "$parent_diagnostic"
sed 's/AcquireLexical(parent,/AcquireLexical(other,/; s/Release(parent, identifier)/Release(other, identifier)/' \
    "$lexical_source" > "$work/lexical-construction-owner.pipe"
reject_lexical_identifier construction-owner "$parent_diagnostic"
sed -e 's/Ptr<Owner> other, cint mode)/Ptr<Owner> other, cint mode, Ref<Record> external)/' \
    -e '/Record foreground = zeroed();/d' -e 's/addressOf(foreground)/addressOf(external)/' \
    "$lexical_source" > "$work/lexical-external-record.pipe"
reject_lexical_identifier external-record 'unsigned handle requires local construction records'
sed -e 's/Run(Ptr<Owner> parent/Run(Lease<AcquireLexical> lease, Ptr<Owner> parent/' \
    -e 's/AcquireLexical(parent, temporary, temporary,/AcquireLexical(parent, lease.Identifier, lease.Identifier,/' \
    "$lexical_source" > "$work/lexical-borrowed-identifier.pipe"
reject_lexical_identifier borrowed-identifier "$parent_diagnostic"

reject_borrowed_identifier() {
    local stem="$work/borrowed-$1" rewrite=$2 diagnostic=$3
    shift 3
    sed "$rewrite" "$assets/BorrowedIdentifier.pipe" > "$stem.pipe"
    if compile_borrowed_identifier "$stem.pipe" debug "$stem.o" "$@" > "$stem.log" 2>&1; then
        printf 'Unexpected acceptance of %s\n' "$stem" >&2
        exit 1
    fi
    grep -F "$diagnostic" "$stem.log"
    test ! -e "$stem.o"
}

reject_borrowed_identifier close '/Record settings =/i\        endLease(lease);' 'endLease requires a live frame'
reject_borrowed_identifier start 's/Lease</LeaseStart</' 'requires a direct frame'
reject_borrowed_identifier pointer 's/lease, cint mode/lease, Ptr<Owner> mode/' 'requires a direct frame'
reject_borrowed_identifier checked '' 'require a direct entry' --c-interop-operation checked_borrow

reject_borrowed_identifier zero '' 'positive decimal integer' --c-interop-output-words 0
reject_borrowed_identifier invalid '' 'positive decimal integer' --c-interop-output-words 2x
reject_borrowed_identifier budget '' 'local storage budget' --c-interop-output-words 4097
reject_borrowed_identifier missing '' 'requires writeCInt' --c-interop-output-words 2
reject_borrowed_identifier wrong-type '/return status;/i\        writeCUInt(toCUInt(status));' \
    'accept only writeCInt' --c-interop-output-words 2
# A 16,384-byte reply cannot coexist with the fixture's 16-byte local record.
reject_borrowed_identifier combined '/return status;/i\        writeCInt(status);' \
    'native record and array storage exceeds 16384 bytes' --c-interop-output-words 4096

reject_borrowed_identifier byte-zero '' 'positive decimal integer' --c-interop-output-bytes 0
reject_borrowed_identifier byte-budget '' 'local storage budget' --c-interop-output-bytes 16385
reject_borrowed_identifier byte-missing '' 'requires scalar writes' --c-interop-output-bytes 16
reject_borrowed_identifier byte-conflict '' 'choose one reply count' \
    --c-interop-output-words 1 --c-interop-output-bytes 16
reject_borrowed_identifier byte-combined '/return status;/i\        writeCInt(status);' \
    'native record and array storage exceeds 16384 bytes' --c-interop-output-bytes 16369
reject_borrowed_identifier mixed-view 's/lease, cint mode/lease, ByteView text, cint mode/' 'requires a direct frame'
