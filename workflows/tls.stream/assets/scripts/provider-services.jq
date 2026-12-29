# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Apply only to the reviewed bindings built by this workflow. The compiler
# adds native access and any services needed to dispatch an asynchronous call.
def services:
    {
        tls_prepare_server: ["host", "synchronization"],
        tls_connect: ["host", "network", "synchronization"],
        tls_accept: ["host", "network", "synchronization"],
        tls_read: ["host", "network", "synchronization"],
        tls_write: ["host", "network", "synchronization"],
        tls_close: ["host", "network", "synchronization"],
        tls_abort: ["network", "synchronization"],
        tls_digest: ["host", "network", "synchronization"],

        tls_witness_listening: ["host"],
        tls_witness_cancelled_reply: ["host", "network", "synchronization"],
        tls_witness_publish_reader: ["synchronization"],
        tls_witness_completed_read: ["host", "synchronization"],
        tls_witness_wait_until: ["host", "synchronization"],
        tls_witness_digest_owners: ["synchronization"],

        mac_sha256: [],
        checksum_md5_begin: ["synchronization"],
        digest_begin: ["synchronization"],
        digest_update: ["synchronization"],
        digest_finish: ["synchronization"],
        create_output: ["filesystem", "synchronization"],
        write_output: ["filesystem", "synchronization"],
        finish_output: ["filesystem", "synchronization"],
        read_range: ["filesystem"],
        exclusive_lock: ["filesystem", "synchronization"],
        file_present: ["filesystem"],
        sync_replacement: ["filesystem"],
        release_lock: ["filesystem", "synchronization"],
        utc_basic: ["host"],
        p256_open_env: ["host", "synchronization"],
        p256_sign_sha256: ["host", "synchronization"]
    };

def check_original:
    if ($prior | length) == 0 then
        if has("operation_capabilities") then
            error("original native provider required")
        else . end
    else
        $prior[0] as $original
        | if ($prior | length) != 1 or .target != $original.target or .abi != $original.abi then
            error("incompatible original provider")
          elif ($original.operation_capabilities | type) != "array" or
               ($original.operation_capabilities | map(.operation) | sort) !=
               ([$original.archives[].operations[]] | sort) then
            error("incomplete original native service declarations")
          elif .operation_capabilities != $original.operation_capabilities then
            error("changed original native service declarations")
          else . end
    end;

def declare_services:
    (reduce $platform[0].operation_capabilities[] as $row
        (services;
            if has($row.operation) then
                error("duplicate platform policy for " + $row.operation)
            else
                .[$row.operation] = $row.requires
            end)) as $policy
    | [.archives[].operations[]] as $names
    | if ($names | length) != ($names | unique | length) then
        error("duplicate native operation")
      else . end
    | ($names | map(. as $name |
        if $policy | has($name) then
            {operation: $name, requires: $policy[$name]}
        else
            error("unclassified native operation " + $name)
        end)) as $rows
    | (.operation_capabilities // []) as $previous
    | if ($previous | length) != ($previous | unique_by(.operation) | length) then
        error("duplicate native service declaration")
      elif ($previous - $rows | length) != 0 then
        error("conflicting native service declaration")
      else
        .operation_capabilities = $rows
      end;

check_original | declare_services
