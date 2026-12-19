# Hosted JSON resource ownership

Current native hosted object graphs retain JSON readers and value outputs in
an isolated registry belonging to their binding. A Source constructor can capture
a reader created by a prior method call, append input in later calls, and close
or release it deliberately. The registry is allocated lazily when a JSON factory
first runs; bindings using only ordinary injected ports allocate no JSON registry.

The compiler advertises typed service roots and records service fields during
both arena construction and construction inside an invocation. Only those typed
fields root native services. An ordinary integer with identical handle bits does
not extend a service lifetime. Source service identity remains fixed by its
constructor; this feature does not permit reassignment of service fields.

After the last active invocation settles receiver publication and graph
reclamation, unrooted JSON services retire. This covers abandoned candidates,
failed construction, execution faults and authored failure or cancellation.
Other suspended invocations can still own readers in their locals, so cleanup
waits until all invocations finish. A value output independently owns its reader;
retiring an unreferenced reader slot does not invalidate a rooted output.

Owner-thread checks remain unchanged. A binding's destruction releases its native
JSON arenas, including when the binding's last reference is released on another
thread. This does not relax TaskScope's owner-thread destruction contract.

Standalone applications and legacy hosted objects without typed service roots
retain their original invocation-owned JSON lifetime. Old compiled objects do
not silently gain the new ownership behavior. New objects require a matching SDK
runtime that recognizes their capability.

Limits remain explicit: 32 native JSON service slots per registry, the existing
20-bit generation bound, process-unique handle identities and the original JSON
document/arena quotas. Reader release with a live value output remains refused.
No byte-buffer, container, evaluation or containment limit is raised.

Run the declared `workflows/test/json-owner.config.yml` against an exact installed
SDK using PIPELANG_JSON_OWNER_SDK, PIPELANG_JSON_OWNER_SDK_SHA256,
PIPELANG_JSON_OWNER_LLC, PIPELANG_JSON_OWNER_PROOF and the independently qualified
PIPELANG_NATIVE_RUNNER/PIPELANG_NATIVE_RUNNER_SHA256. The internal runtime workflow
is a pre-install diagnostic route and is not installed SDK qualification.
