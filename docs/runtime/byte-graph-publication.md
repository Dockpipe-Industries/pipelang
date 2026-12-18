# Opt-in owned byte graphs

Native byte buffers retain their one-MiB individual value bound. The default
aggregate byte/text storage remains 32 MiB. Large immutable graphs must select
an explicit reservation before construction; selection does not raise parser,
list, receiver, task or evaluation limits.

C++ SDK consumers call `ByteGraphBudget::reserve(bytes)` and pass the successful
budget to `HostedSession(model, arguments, budget)` or the five-argument
`HostedInstance::bind`. Copies share the reservation. `TaskOptions::byteGraphBytes`
selects a reservation for ordinary native tasks; its default 32 MiB retains the
original unselected behavior. Native executables with scalar entry arguments
accept `--byte-graph-bytes=COUNT` (1 through 536870912), independently of their
evaluation-step option. Applications accepting `Array<string>` keep that flag
as an application argument.

Selected reservations share a 512-MiB aggregate admission bound. Refused
reservation leaves previous graphs intact. Owned immutable byte ranges share
backing and accounting across hosted input and persistent receiver fields;
aliases of the same exact range are charged once. Mutable native buffer storage
is charged separately. Replacement must admit both old and candidate storage
before committing. A resource fault rolls back receiver writes; it does not
publish a partially built graph. Charges retire with the last backing owner,
including failed candidates, and hold the reservation until then. Reservation
capacity is an admission quota, not eagerly allocated resident memory. Generated
hosted object graphs expose byte-root safe points; collection of their mutable
staging is enabled only for an explicitly selected profile with precise receiver
ownership. The original 32-MiB collection-pressure window is retained even when
the graph reservation is larger. Live aliases are never retired early: an
invocation can retain older field borrows until it returns, so those values and
its candidate must still fit together in the reservation. Text and
container bookkeeping remain subject to their own limits and actual allocator
failure.

Run `workflows/test/byte-graph.config.yml` with an exact installed SDK to verify
reservation, aliasing, default limits and retirement. The native X11 service
qualification also exercises independent hosted receivers, failed replacement,
cancellation and repeated successful replacement. These tests require no X11
provider or display. Large application profiles require separate containment
proof; this feature does not change containment caps.
