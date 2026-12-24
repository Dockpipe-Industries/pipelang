// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "native/dependency_resource_v1.h"
#include "native_lease.hpp"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <tuple>
#include <type_traits>
#include <utility>
#ifndef _WIN32
#include <unistd.h>
#endif

namespace pipelang::native::checked {

using Request = pipelang_dependency_request_v1;
using Reply = pipelang_dependency_reply_v1;

// Reserve codes outside the range of an authored positive cint status.
inline constexpr std::int64_t invalidRequest = 1LL << 32;
inline constexpr std::int64_t wrongThread = invalidRequest + 1;
inline constexpr std::int64_t unavailable = invalidRequest + 2;
inline constexpr std::int64_t stale = invalidRequest + 3;
inline constexpr std::int64_t invalidOutcome = invalidRequest + 4;
// Opt-in retained-frame errors keep their primary code in the lower 40 bits.
// Checked C status encodings occupy at most 33 bits, including INT_MIN faults.
inline constexpr std::int64_t retiredFrameFlag = 1LL << 40;

struct ByteView {
    const void* data;
    unsigned int length;
};

inline constexpr std::size_t maximumWordInputBytes = 4 * 1024 * 1024;

// Do not reinterpret an arbitrary byte address as a typed array. The
// acquisition expression owns this copy until the provider returns.
inline std::unique_ptr<unsigned int[]> copyWords(ByteView input, unsigned long bytes)
{
    static_assert(sizeof(unsigned int) == 4);
    if (!input.data || !bytes || bytes != input.length || bytes > maximumWordInputBytes ||
        bytes % sizeof(unsigned int) != 0)
        return {};

    auto words = std::make_unique_for_overwrite<unsigned int[]>(bytes / sizeof(unsigned int));
    std::memcpy(words.get(), input.data, bytes);
    return words;
}

/// A start-only view into one retained, NUL-delimited request. The owner
/// keeps the characters and the pointer vector alive through final release.
struct CStringTable {
    const char* const* entries;
    int count;
};

/// Keep output and cancellation local to the current synchronous invocation.
/// Only publish complete fields on success. A nested call restores its caller.
class OperationScope {
public:
    using Prepare = bool (*)(const Request*, Reply*) noexcept;

    using OwnerCheck = std::int32_t (*)(const Request*);

    OperationScope(const Request* request, Reply* reply, Prepare prepare = nullptr,
                   OwnerCheck ownerCheck = nullptr) noexcept
        : request_(request), reply_(reply), prepare_(prepare), ownerCheck_(ownerCheck),
          previous_(std::exchange(current_, this)) {}

    static bool onHostedOwner(const Request* request) noexcept
    {
        return current_ && current_->request_ == request && current_->ownerCheck_ &&
            current_->ownerCheck_(request) == 1;
    }

    ~OperationScope()
    {
        current_ = previous_;
        // A terminal retirement reply replaces any earlier event payload.
        if (written_ && reply_->size == 0 && reply_->outcome == PIPELANG_DEPENDENCY_SUCCESS_V1)
            reply_->size = written_;
    }

    OperationScope(const OperationScope&) = delete;
    OperationScope& operator=(const OperationScope&) = delete;

    static bool prepare(const Request* request, Reply* reply) noexcept
    {
        return !current_ || !current_->prepare_ || current_->prepare_(request, reply);
    }

    static bool cancelled() noexcept
    {
        if (!current_)
            return false;
        const auto* request = current_->request_;
        return request->cancelled(request->cancellation_context);
    }

    /// Reserve storage from the unpublished packet tail. Each reservation
    /// lives through this call. Subsequent writes can use only the prefix.
    template<class Table>
    static Table* reserveTable() noexcept
    {
        static_assert(std::is_trivial_v<typename Table::RowType>);
        static_assert(std::is_trivially_destructible_v<Table>);
        static_assert(std::is_nothrow_default_constructible_v<Table>);
        if (!current_ || !current_->request_->output || current_->remaining() < sizeof(Table))
            return nullptr;

        auto& scope = *current_;
        auto* end = scope.request_->output + scope.request_->output_capacity - scope.reserved_;
        auto* candidate = end - sizeof(Table);
        const auto padding = reinterpret_cast<std::uintptr_t>(candidate) % alignof(Table);
        if (padding > scope.remaining() - sizeof(Table))
            return nullptr;
        scope.reserved_ += sizeof(Table) + padding;
        return ::new (candidate - padding) Table{};
    }

    template<class Scalar>
    static bool writeScalar(Scalar value) noexcept
    {
        static_assert(std::is_same_v<Scalar, int> || std::is_same_v<Scalar, unsigned int> ||
            std::is_same_v<Scalar, long> || std::is_same_v<Scalar, unsigned long> ||
            std::is_same_v<Scalar, float> || std::is_same_v<Scalar, double>);
        return current_ && current_->append(&value, sizeof(value));
    }

    /// A record field can end without a terminator. Do not scan padding
    /// or the next row, even if the remaining packet would hold more.
    template<class View>
    static bool writeCharacterField(View field) noexcept
    {
        if (!current_ || !field.data || field.count <= 0 || current_->remaining() < sizeof(int))
            return false;
        const auto extent = static_cast<std::size_t>(field.count);
        const auto length = strnlen(field.data, extent);
        if (length == extent || length > current_->remaining() - sizeof(int))
            return false;
        return writeScalar(static_cast<int>(length)) && current_->append(field.data, length);
    }

    /// Copy immediately while the C API guarantees validity. Null and empty
    /// strings are distinct. Never scan beyond the remaining packet capacity.
    static bool writeString(const char* value) noexcept
    {
        if (!value)
            return writeScalar(-1);
        if (!current_ || current_->remaining() < sizeof(int))
            return false;
        const auto capacity = current_->remaining() - sizeof(int);
        const auto length = strnlen(value, capacity + 1);
        if (length > capacity || !writeScalar(static_cast<int>(length)))
            return false;
        return current_->append(value, length);
    }

private:
    std::size_t remaining() const noexcept
    {
        return request_->output_capacity - written_ - reserved_;
    }

    bool append(const void* bytes, std::size_t size) noexcept
    {
        if (!request_->output || size > remaining())
            return false;
        std::memcpy(request_->output + written_, bytes, size);
        written_ += size;
        return true;
    }

    inline static thread_local OperationScope* current_ = nullptr;
    const Request* request_;
    Reply* reply_;
    Prepare prepare_;
    OwnerCheck ownerCheck_;
    OperationScope* previous_;
    std::size_t written_ = 0;
    std::size_t reserved_ = 0;
};

#ifdef _WIN32
// Checked dependency objects link into the application. The CRT marks its
// startup thread before main, even when the first operation runs on a worker.
// A thread-local flag cannot be inherited through a recycled thread ID.
inline thread_local bool startupThread = false;
struct StartupThreadMarker {
    StartupThreadMarker() noexcept { startupThread = true; }
};
inline const StartupThreadMarker startupThreadMarker;
#endif

inline bool onApplicationThread() noexcept
{
#ifdef _WIN32
    return startupThread;
#elif defined(__APPLE__)
    return pthread_main_np() != 0;
#else
    return gettid() == getpid();
#endif
}

/// Validate the packet before touching a resource. Native.CallAsync runs on
/// another thread and cannot own a lease disposed at application shutdown.
inline bool admit(const Request* request, Reply* reply, std::size_t input, std::size_t output) noexcept
{
    if (!request || !reply || request->request_size != sizeof(Request) || request->reply_size != sizeof(Reply))
        return false;

    *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, invalidRequest, 0};
    if (request->output_capacity > 1048576 || request->size != input || (input && !request->bytes) ||
        request->output_capacity < output || (output && !request->output) || !request->cancelled)
        return false;
    if (!onApplicationThread() && !OperationScope::onHostedOwner(request)) {
        reply->scalar = wrongThread;
        return false;
    }
    if (request->cancelled(request->cancellation_context)) {
        *reply = {PIPELANG_DEPENDENCY_CANCELLED_V1, 0, 0};
        return false;
    }
    return OperationScope::prepare(request, reply);
}

inline bool fitsInt(std::int64_t value) noexcept
{
    return value >= std::numeric_limits<int>::min() && value <= std::numeric_limits<int>::max();
}

inline Reply status(int outcome) noexcept
{
    if (outcome < 0)
        return {PIPELANG_DEPENDENCY_FAILURE_V1, invalidOutcome - static_cast<std::int64_t>(outcome), 0};
    return {PIPELANG_DEPENDENCY_SUCCESS_V1, outcome, 0};
}

/// The specialization binds the ticket to both C functions and the owner
/// type. Never interpret a user-supplied integer as a native address.
template<class Owner>
class OperationLease {
public:
    template<class Entry>
    static void start(const Request* request, Reply* reply, Entry entry) noexcept
    {
        using Start = typename Owner::StartContext*;
        constexpr bool triple = std::is_invocable_v<Entry, pthread_t, Start, int, int, int>;
        constexpr bool paired = std::is_invocable_v<Entry, pthread_t, Start, int, int>;
        constexpr bool strings = std::is_invocable_v<Entry, pthread_t, Start, CStringTable>;
        constexpr bool bytes = strings || std::is_invocable_v<Entry, pthread_t, Start, ByteView>;
        if constexpr (bytes) {
            if (!request || !reply || request->request_size != sizeof(Request) || request->reply_size != sizeof(Reply))
                return;
            if (request->size > 1048576 || request->scalar != 0) {
                *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, invalidRequest, 0};
                return;
            }
            if (!admit(request, reply, request->size, 0))
                return;
        } else {
            constexpr auto extraBytes = (2 * triple + paired) * sizeof(int);
            if (!admit(request, reply, extraBytes, 0) || !fitsInt(request->scalar))
                return;
        }

        std::unique_ptr<OperationLease> lease(new (std::nothrow) OperationLease);
        if (!lease) {
            reply->scalar = unavailable;
            return;
        }
        // A constructor may retain its string until native release. Keep a
        // stable copy independent of the request even on a failed publication.
        if constexpr (bytes) {
            if (!lease->retainInput(*request, *reply, strings))
                return;
        }
        const auto result = [&] {
            [[maybe_unused]] const auto argument = static_cast<int>(request->scalar);
            if constexpr (strings) {
                return lease->owner_.start(entry, lease->stringTable());
            } else if constexpr (bytes) {
                const ByteView input{lease->input_.get(), static_cast<unsigned int>(request->size)};
                return lease->owner_.start(entry, input);
            } else if constexpr (triple) {
                int extra[2];
                std::memcpy(extra, request->bytes, sizeof(extra));
                return lease->owner_.start(entry, argument, extra[0], extra[1]);
            } else if constexpr (paired) {
                int second;
                std::memcpy(&second, request->bytes, sizeof(second));
                return lease->owner_.start(entry, argument, second);
            } else {
                return lease->owner_.start(entry, argument);
            }
        }();
        publish(request, reply, std::move(lease), result);
    }

    /// The old ticket is borrowed only for construction. Only the new
    /// ticket is published, and its failure must not retire the source.
    template<class Source, bool dependent = false, class Entry>
    static void startFrom(const Request* request, Reply* reply, Entry entry) noexcept
    {
        startFromInput<Source, dependent, false>(request, reply, entry);
    }

    template<class Source, class Entry>
    static void startFromWords(const Request* request, Reply* reply, Entry entry) noexcept
    {
        startFromInput<Source, true, true>(request, reply, entry);
    }

private:
    template<class Source, bool dependent, bool words, class Entry>
    static void startFromInput(const Request* request, Reply* reply, Entry entry) noexcept
    {
        using Start = typename Owner::StartContext*;
        using View = const typename Source::FrameContext*;
        constexpr bool withArgument = std::is_invocable_v<Entry, pthread_t, Start, View, int>;
        // The compiler admits up to three signed selectors before a string
        // table. Decode each integer separately to avoid tuple layout dependencies.
        auto arguments = [] {
            if constexpr (std::is_invocable_v<Entry, pthread_t, Start, View, int, CStringTable>)
                return std::tuple<int>{};
            else if constexpr (std::is_invocable_v<Entry, pthread_t, Start, View, int, int, CStringTable>)
                return std::tuple<int, int>{};
            else if constexpr (std::is_invocable_v<Entry, pthread_t, Start, View, int, int, int, CStringTable>)
                return std::tuple<int, int, int>{};
            else
                return std::tuple<>{};
        }();
        constexpr auto prefixSize = std::tuple_size_v<decltype(arguments)> * sizeof(int);
        constexpr bool strings = prefixSize != 0 || std::is_invocable_v<Entry, pthread_t, Start, View, CStringTable>;
        constexpr bool withBytes = strings || std::is_invocable_v<Entry, pthread_t, Start, View, ByteView>;
        static_assert(!words || (withBytes && !strings));
        if constexpr (withBytes) {
            if (!request || !reply || request->request_size != sizeof(Request) || request->reply_size != sizeof(Reply))
                return;
            if (request->size > 1048576 && (!words || request->size > maximumWordInputBytes ||
                !OperationScope::onHostedOwner(request))) {
                *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, invalidRequest, 0};
                return;
            }
            if (!admit(request, reply, request->size, 0))
                return;
        } else if (!admit(request, reply, withArgument ? sizeof(int) : 0, 0)) {
            return;
        }
        auto* source = OperationLease<Source>::borrow(request, reply, dependent);
        if (!source)
            return;
        std::unique_ptr<OperationLease> lease(new (std::nothrow) OperationLease);
        if (!lease) {
            reply->scalar = unavailable;
            return;
        }

        if constexpr (withBytes && !words) {
            Request payload = *request;
            if constexpr (prefixSize != 0) {
                if (payload.size <= prefixSize) {
                    reply->scalar = invalidRequest;
                    return;
                }
                const auto read = [&](int& field) {
                    std::memcpy(&field, payload.bytes, sizeof(field));
                    payload.bytes += sizeof(field);
                    payload.size -= sizeof(field);
                };
                std::apply([&](auto&... fields) { (read(fields), ...); }, arguments);
            }
            if (!lease->retainInput(payload, *reply, strings))
                return;
        }
        typename Owner::StartResult result{{0}};
        const auto acquire = [&](pthread_t, View view) noexcept {
            if constexpr (strings) {
                result = std::apply([&](auto... fields) {
                    return lease->owner_.start(entry, view, fields..., lease->stringTable());
                }, arguments);
            } else if constexpr (words) {
                const ByteView input{request->bytes, static_cast<unsigned int>(request->size)};
                result = lease->owner_.start(entry, view, input);
            } else if constexpr (withBytes) {
                const ByteView input{lease->input_.get(), static_cast<unsigned int>(request->size)};
                result = lease->owner_.start(entry, view, input);
            } else if constexpr (withArgument) {
                int argument;
                std::memcpy(&argument, request->bytes, sizeof(argument));
                result = lease->owner_.start(entry, view, argument);
            } else {
                result = lease->owner_.start(entry, view);
            }
            return 0;
        };
        const auto access = source->owner_.frame(*source->token_, acquire);
        if (access.outcome != 0) {
            *reply = status(access.outcome);
            return;
        }
        // The registry keeps the parent borrowed until publication finishes.
        // Pin before publishing so failed publication also unwinds child first.
        if constexpr (dependent) {
            if (result.token)
                lease->parent_.attach(source->children_);
        }
        publish(request, reply, std::move(lease), result);
    }

public:
    /// A single link can cross ownership domains. Multiple links must
    /// all be siblings of the new child and belong to its owner.
    template<class Source, class... Dependencies, class Entry>
    static void startLinked(const Request* request, Reply* reply, Entry entry) noexcept
    {
        startWithViews<sizeof...(Dependencies), Source, Dependencies...>(request, reply, entry);
    }

    /// The retained prefix becomes parent pins. Remaining peers are held
    /// only by this request, including rollback on failed publication.
    template<std::size_t Retained, class Source, class... Dependencies, class Entry>
    static void startWithViews(const Request* request, Reply* reply, Entry entry) noexcept
    {
        constexpr auto count = sizeof...(Dependencies);
        static_assert(Retained >= 1 && Retained <= 4);
        static_assert(count >= Retained && count <= 4 && count <= Retained + 2);
        constexpr auto prefix = count * sizeof(std::int64_t);
        if (!request || !reply || request->request_size != sizeof(Request) || request->reply_size != sizeof(Reply))
            return;
        if (request->size < prefix || request->size > 1048576) {
            *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, invalidRequest, 0};
            return;
        }
        if (!admit(request, reply, request->size, 0))
            return;
        auto* source = OperationLease<Source>::borrow(request, reply, true);
        if (!source)
            return;

        std::tuple<OperationLease<Dependencies>*...> dependencies{};
        const auto* cursor = request->bytes;
        const auto read = [&]<class Dependency>(OperationLease<Dependency>*& link) {
            std::int64_t ticket;
            std::memcpy(&ticket, cursor, sizeof(ticket));
            cursor += sizeof(ticket);
            const auto peer = pipelang_dependency_borrow_peer_v1(request, &OperationLease<Dependency>::type_, ticket);
            if (peer.outcome != PIPELANG_DEPENDENCY_PEER_ADMITTED_V1 || !peer.resource) {
                reply->scalar = peer.outcome == PIPELANG_DEPENDENCY_PEER_STALE_V1 ? stale : unavailable;
                return false;
            }
            link = static_cast<OperationLease<Dependency>*>(peer.resource);
            if (count > 1 && link->parent_.identity() != &source->children_) {
                reply->scalar = invalidRequest;
                return false;
            }
            return true;
        };
        if (!std::apply([&](auto*&... link) { return (read(link) && ...); }, dependencies))
            return;

        // Keep the ordinary lease layout and ticket identity unchanged.
        // Destroy the lease (including its owner) before the extra pins.
        struct AdditionalPins {
            ParentPin extra[2];
        };
        struct ExtendedLease final : AdditionalPins, OperationLease {};
        using Storage = std::conditional_t<(Retained > 2), ExtendedLease, OperationLease>;
        std::unique_ptr<Storage> lease(new (std::nothrow) Storage);
        if (!lease) {
            reply->scalar = unavailable;
            return;
        }
        Request payload = *request;
        payload.bytes = cursor;
        payload.size -= prefix;
        if (!lease->retainInput(payload, *reply, false))
            return;

        const ByteView input{lease->input_.get(), static_cast<unsigned int>(payload.size)};
        typename Owner::StartResult result{{0}};
        LeaseResult dependencyAccess{0};
        const auto acquire = [&](pthread_t, const typename Source::FrameContext* owner) noexcept {
            const auto visit = [&]<std::size_t Index>(auto&& self, const auto*... views) noexcept -> int {
                if constexpr (Index == count) {
                    result = lease->owner_.start(entry, owner, views..., input);
                } else {
                    auto* link = std::get<Index>(dependencies);
                    const auto next = [&](pthread_t, const auto* view) noexcept {
                        return self.template operator()<Index + 1>(self, views..., view);
                    };
                    const auto access = link->owner_.frame(*link->token_, next);
                    if (access.outcome != 0)
                        dependencyAccess = access;
                }
                return 0;
            };
            return visit.template operator()<0>(visit);
        };
        const auto ownerAccess = source->owner_.frame(*source->token_, acquire);
        if (ownerAccess.outcome != 0 || dependencyAccess.outcome != 0) {
            *reply = status(ownerAccess.outcome != 0 ? ownerAccess.outcome : dependencyAccess.outcome);
            return;
        }
        if (result.token) {
            lease->parent_.attach(source->children_);
            const auto pin = [&]<std::size_t... Index>(std::index_sequence<Index...>) {
                (lease->dependencies_[Index].attach(std::get<Index>(dependencies)->children_), ...);
            };
            if constexpr (Retained <= 2) {
                pin(std::make_index_sequence<Retained>{});
            } else {
                pin(std::make_index_sequence<2>{});
                lease->extra[0].attach(std::get<2>(dependencies)->children_);
                if constexpr (Retained == 4)
                    lease->extra[1].attach(std::get<3>(dependencies)->children_);
            }
        }
        publish(request, reply, std::move(lease), result);
    }

    template<class... Fields>
    static void frame(const Request* request, Reply* reply,
                      int (*entry)(pthread_t, typename Owner::FrameContext*, Fields...) noexcept,
                      bool closesPair = false, bool reportsRetirement = false,
                      bool allowsParentCleanup = false) noexcept
    {
        static_assert(sizeof...(Fields) >= 1 && sizeof...(Fields) <= 4);
        constexpr auto inputSize = (sizeof(Fields) + ...);
        if (!admit(request, reply, inputSize, closesPair ? sizeof(int) : 0))
            return;
        auto* lease = borrow(request, reply);
        if (!lease)
            return;

        // The packet has no alignment padding, including before 64-bit fields.
        std::tuple<Fields...> arguments;
        const auto* cursor = static_cast<const unsigned char*>(request->bytes);
        const auto read = [&](auto& field) {
            std::memcpy(&field, cursor, sizeof(field));
            cursor += sizeof(field);
        };
        const auto result = std::apply([&](auto&... fields) {
            (read(fields), ...);
            if (closesPair && allowsParentCleanup)
                return lease->owner_.template frame<true>(*lease->token_, entry, fields...);
            return lease->owner_.frame(*lease->token_, entry, fields...);
        }, arguments);
        lease->finish(request, reply, result, reportsRetirement);
        const bool lostChild = !result.cleanupStatus && result.parentCleanupStatus;
        if (closesPair && result.parentCleanupStatus && (result.outcome == 0 || lostChild)) {
            std::memcpy(request->output, &*result.parentCleanupStatus, sizeof(int));
            reply->size = sizeof(int);
        }
    }

    /// Join up to three read-only siblings from the same retained parent
    /// generation. All tickets stay borrowed through primary frame cleanup.
    template<class... Peers, class Entry>
    static void frameWithViews(const Request* request, Reply* reply, Entry entry,
        bool closesPair = false, bool reportsRetirement = false) noexcept
    {
        constexpr auto count = sizeof...(Peers);
        static_assert(count >= 1 && count <= 3);
        constexpr bool bytePayload = std::is_invocable_r_v<int, Entry, pthread_t, typename Owner::FrameContext*,
            const typename Peers::FrameContext*..., ByteView>;
        static_assert(bytePayload || std::is_invocable_r_v<int, Entry, pthread_t, typename Owner::FrameContext*,
            const typename Peers::FrameContext*..., int>);
        constexpr auto prefixSize = count * sizeof(std::int64_t);
        const auto minimumOutput = closesPair ? sizeof(int) : 0;
        if constexpr (bytePayload) {
            if (!request || !reply || request->request_size != sizeof(Request) || request->reply_size != sizeof(Reply))
                return;
            if (request->size < prefixSize || request->size > 1048576) {
                *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, invalidRequest, 0};
                return;
            }
            if (!admit(request, reply, request->size, minimumOutput))
                return;
        } else {
            if (!admit(request, reply, prefixSize + sizeof(int), minimumOutput))
                return;
        }
        auto* primary = borrow(request, reply);
        if (!primary)
            return;
        if (!primary->parent_.identity()) {
            reply->scalar = invalidRequest;
            return;
        }
        std::tuple<OperationLease<Peers>*...> peers{};
        const auto* cursor = static_cast<const unsigned char*>(request->bytes);
        bool admitted = true;
        std::apply([&](auto*&... peer) {
            const auto read = [&](auto*& target) {
                if (!admitted)
                    return;
                using Peer = std::remove_pointer_t<std::remove_reference_t<decltype(target)>>;
                std::int64_t ticket;
                std::memcpy(&ticket, cursor, sizeof(ticket));
                cursor += sizeof(ticket);
                const auto result = pipelang_dependency_borrow_peer_v1(request, &Peer::type_, ticket);
                if (result.outcome != PIPELANG_DEPENDENCY_PEER_ADMITTED_V1 || !result.resource) {
                    reply->scalar = result.outcome == PIPELANG_DEPENDENCY_PEER_STALE_V1 ? stale : unavailable;
                    admitted = false;
                    return;
                }
                target = static_cast<Peer*>(result.resource);
                // The peer callback lends a const context and returns zero even
                // when the primary faults. It cannot end the peer's lifetime.
                // Only the primary requires exclusive access without child pins.
                if (target->parent_.identity() != primary->parent_.identity()) {
                    reply->scalar = invalidRequest;
                    admitted = false;
                }
            };
            (read(peer), ...);
        }, peers);
        if (!admitted)
            return;
        // Only the suffix is visible to the operation. The sibling tickets
        // remain exclusively in the checked registry.
        std::conditional_t<bytePayload, ByteView, int> argument{};
        if constexpr (bytePayload)
            argument = ByteView{cursor, static_cast<unsigned int>(request->size - prefixSize)};
        else
            std::memcpy(&argument, cursor, sizeof(argument));
        bool entered = false;
        const auto run = [&](pthread_t thread, typename Owner::FrameContext* context) noexcept {
            const auto visit = [&]<std::size_t Index>(auto&& self, auto... views) noexcept -> int {
                if constexpr (Index == count) {
                    entered = true;
                    return entry(thread, context, views..., argument);
                } else {
                    using PeerOwner = std::tuple_element_t<Index, std::tuple<Peers...>>;
                    auto* peer = std::get<Index>(peers);
                    int outcome = 0;
                    const auto read = [&](pthread_t, typename PeerOwner::FrameContext* view) noexcept {
                        outcome = self.template operator()<Index + 1>(self, views...,
                            static_cast<const typename PeerOwner::FrameContext*>(view));
                        return 0;
                    };
                    const auto result = peer->owner_.frame(*peer->token_, read);
                    if (result.outcome != 0)
                        reply->scalar = unavailable;
                    return outcome;
                }
            };
            return visit.template operator()<0>(visit);
        };
        const auto result = primary->owner_.frame(*primary->token_, run);
        if (!entered) {
            if (reply->scalar == 0)
                reply->scalar = unavailable;
            return;
        }
        primary->finish(request, reply, result, reportsRetirement);
        if (closesPair && result.parentCleanupStatus && result.outcome == 0) {
            std::memcpy(request->output, &*result.parentCleanupStatus, sizeof(int));
            reply->size = sizeof(int);
        }
    }

    template<class Entry>
    static void bytes(const Request* request, Reply* reply, Entry entry,
        bool reportsRetirement = false) noexcept
    {
        if (!request || !reply || request->request_size != sizeof(Request) || request->reply_size != sizeof(Reply))
            return;
        // Owned packets retain the ByteBuffer limit. An admitted hosted
        // owner can also synchronously lend a view up to the C length bound.
        if (request->size > std::numeric_limits<unsigned int>::max() ||
            (request->size > 1048576 && !OperationScope::onHostedOwner(request))) {
            *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, invalidRequest, 0};
            return;
        }
        if (!admit(request, reply, request->size, 0))
            return;
        auto* lease = borrow(request, reply);
        if (!lease)
            return;

        const ByteView input{request->bytes, static_cast<unsigned int>(request->size)};
        const auto result = lease->owner_.frame(*lease->token_, entry, input);
        lease->finish(request, reply, result, reportsRetirement);
    }

    template<class Record, class Entry>
    static void sample(const Request* request, Reply* reply, Entry entry,
        bool reportsRetirement = false) noexcept
    {
        static_assert(std::is_trivially_copyable_v<Record> && std::is_aggregate_v<Record>);
        if (!admit(request, reply, 0, sizeof(Record)))
            return;
        auto* lease = borrow(request, reply);
        if (!lease)
            return;

        Record output{};
        const auto result = lease->owner_.frame(*lease->token_, entry, &output);
        lease->finish(request, reply, result, reportsRetirement);
        if (result.outcome == 0 && !(lease->retainedFrame_ && result.parentCleanupStatus)) {
            std::memcpy(request->output, &output, sizeof(output));
            reply->size = sizeof(output);
        }
    }

private:
    template<class>
    friend class OperationLease;

    template<class Storage>
    static void publish(const Request* request, Reply* reply, std::unique_ptr<Storage> lease,
                        const typename Owner::StartResult& result) noexcept
    {
        if (!result.token) {
            *reply = status(result.result.outcome);
            reply->outcome = PIPELANG_DEPENDENCY_FAILURE_V1;
            if (reply->scalar == 0)
                reply->scalar = invalidOutcome;
            return;
        }
        lease->token_ = result.token;
        std::int64_t ticket = 0;
        OperationLease* resource = lease.get();
        const auto dispose = [](void* value) noexcept {
            delete static_cast<Storage*>(static_cast<OperationLease*>(value));
        };
        if (!pipelang_dependency_publish_v1(request, &type_, resource, dispose, &ticket)) {
            reply->scalar = unavailable;
            return;
        }
        lease.release();
        *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, ticket, 0};
    }

    static OperationLease* borrow(const Request* request, Reply* reply, bool startingChild = false) noexcept
    {
        auto* lease = static_cast<OperationLease*>(pipelang_dependency_borrow_v1(request, &type_));
        if (!lease)
            reply->scalar = stale;
        // Even a non-closing frame can fault and retire its owner. While
        // pinned, only another child start may use this ticket.
        if (lease && !startingChild && lease->children_.load() != 0) {
            reply->scalar = unavailable;
            return nullptr;
        }
        const bool retained = lease && lease->owner_.requiresCleanupStatus(*lease->token_);
        if (retained &&
            (!request->output || request->output_capacity < sizeof(int))) {
            *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, invalidOutcome, 0};
            return nullptr;
        }
        if (lease)
            lease->retainedFrame_ = retained;
        return lease;
    }

    void finish(const Request* request, Reply* reply, const LeaseResult& result,
        bool reportsRetirement = false) noexcept
    {
        if (!owner_.active(*token_))
            pipelang_dependency_retire_v1(request);
        *reply = status(result.outcome);
        // The foreign API defines whether zero, positive or negative denotes
        // success. Preserve its signed status after a successful final frame.
        // A failing frame retains its original status even when cleanup ran.
        if (result.outcome == 0 && result.cleanupStatus)
            reply->scalar = *result.cleanupStatus;
        if (retainedFrame_ && result.parentCleanupStatus && request->output && request->output_capacity >= sizeof(int)) {
            std::memcpy(request->output, &*result.parentCleanupStatus, sizeof(int));
            reply->size = sizeof(int);
        }
        if (reportsRetirement && owner_.retired(*token_) &&
            (result.outcome < 0 || (result.outcome > 0 && owner_.discardedAllocation(*token_)))) {
            reply->outcome = PIPELANG_DEPENDENCY_FAILURE_V1;
            reply->scalar |= retiredFrameFlag;
            reply->size = 0;
        }
    }

    CStringTable stringTable() const noexcept
    {
        return {entries_.get(), entryCount_};
    }

    bool retainInput(const Request& request, Reply& reply, bool strings) noexcept
    {
        if (request.size == 0) {
            if (strings)
                reply.scalar = invalidRequest;
            return !strings;
        }
        input_.reset(new (std::nothrow) unsigned char[request.size]);
        if (!input_) {
            reply.scalar = unavailable;
            return false;
        }
        std::memcpy(input_.get(), request.bytes, request.size);
        if (!strings)
            return true;

        // Scan the stable copy before allocating the exact pointer vector.
        // Empty elements are real strings. A missing terminator is never added.
        const auto* text = reinterpret_cast<const char*>(input_.get());
        if (text[request.size - 1] != 0) {
            reply.scalar = invalidRequest;
            return false;
        }
        for (std::size_t i = 0; i < request.size; ++i) {
            if (text[i] != 0)
                continue;
            ++entryCount_;
            if (entryCount_ > 4096) {
                reply.scalar = invalidRequest;
                return false;
            }
        }
        entries_.reset(new (std::nothrow) const char*[entryCount_]);
        if (!entries_) {
            reply.scalar = unavailable;
            return false;
        }
        int next = 0;
        entries_[next++] = text;
        for (std::size_t i = 1; i < request.size; ++i) {
            if (text[i - 1] == 0)
                entries_[next++] = text + i;
        }
        return true;
    }

    // The registry retires abandoned tickets newest first. Explicit parent
    // retirement is excluded by borrow() until the final child has unwound.
    class ParentPin {
    public:
        const void* identity() const noexcept { return count_; }
        void attach(std::atomic<unsigned>& children) noexcept
        {
            count_ = &children;
            ++children;
        }

        ~ParentPin()
        {
            if (count_)
                --*count_;
        }

    private:
        std::atomic<unsigned>* count_ = nullptr;
    };

    inline static unsigned char type_ = 0;
    std::atomic<unsigned> children_{0};
    ParentPin parent_;
    ParentPin dependencies_[2];
    // Reverse destruction order keeps the input live through owner cleanup.
    std::unique_ptr<unsigned char[]> input_;
    std::unique_ptr<const char*[]> entries_;
    int entryCount_ = 0;
    Owner owner_;
    std::optional<typename Owner::Token> token_;
    bool retainedFrame_ = false;
};

}
