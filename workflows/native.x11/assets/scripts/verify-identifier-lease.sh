# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Sourced by the contained native.x11 workflow.
identifier_lease_source="$assets/IdentifierLease.pipe"
for profile in debug release; do
    compile_lease "$identifier_lease_source" IdentifierLease start_identifier "$profile" "$work/identifier-lease-$profile.o"
    compile_lease "$assets/LexicalIdentifier.pipe" LexicalIdentifier lexical_identifier "$profile" "$work/lexical-identifier-$profile.o"
    "$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -pthread -I "$sdk/include" -I "$assets" \
        "$assets/TemporaryIdentifierLeaseTest.cpp" "$work/identifier-lease-$profile.o" \
        "$work/lexical-identifier-$profile.o" -o "$work/identifier-lease-$profile"
    env -i "$work/identifier-lease-$profile"
    printf 'Numeric identifier leases and zeroed local records passed in %s\n' "$profile"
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
