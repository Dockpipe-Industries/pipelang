// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "PointerSampleFixture.h"
#include <X11/extensions/XInput2.h>

#include <array>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <memory>
#include <thread>
#include <vector>

namespace {

enum class Scenario {
    Motion, GrabDenied, CookieDenied, PreCancelled, CancelOnGrab, CancelOnAcquire,
    CancelAfterRead, WrongDisplay, WrongExtension, WrongPayloadExtension, BadMask, NullValues,
    UngrabRejected, WrongOwner, InvalidStorage, AliasedStorage
};

enum class Call { Grab, Acquire, Free, Ungrab };

constexpr Window window = 0x100000042UL;
constexpr int extensionOpcode = 131;

void require(bool condition, const char* message)
{
    if (!condition) {
        std::fprintf(stderr, "%s\n", message);
        std::abort();
    }
}

struct Payload {
    std::array<unsigned char, 2> mask{0b00010010, 0b00000001};
    std::array<double, 3> values{-7.5, 3.25, 6.5};
    XIRawEvent raw{};

    explicit Payload(Display* display)
    {
        raw.type = GenericEvent;
        raw.display = display;
        raw.extension = extensionOpcode;
        raw.evtype = XI_RawMotion;
        raw.valuators.mask_len = mask.size();
        raw.valuators.mask = mask.data();
        raw.raw_values = values.data();
    }
};

struct Fixture {
    Scenario scenario;
    const pthread_t owner = pthread_self();
    std::vector<Call> calls;
    std::unique_ptr<Payload> payload;
    XEvent event{.xcookie = {}};
    bool grabbed = false;
    bool cancelled = false;
    bool checkedAcquired = false;

    explicit Fixture(Scenario selected) : scenario(selected)
    {
        event.xcookie.type = GenericEvent;
        event.xcookie.display = scenario == Scenario::WrongDisplay ? nullptr : display();
        event.xcookie.extension = scenario == Scenario::WrongExtension ? extensionOpcode + 1 : extensionOpcode;
        cancelled = scenario == Scenario::PreCancelled;
        event.xcookie.evtype = XI_RawMotion;
        event.xcookie.cookie = 0xfffffffeU;
        calls.reserve(4);
    }

    Display* display() { return reinterpret_cast<Display*>(this); }
};

Fixture& fromDisplay(Display* display)
{
    require(display != nullptr, "null display");
    auto& fixture = *reinterpret_cast<Fixture*>(display);
    require(pthread_equal(fixture.owner, pthread_self()) != 0, "C call on the wrong owner");
    return fixture;
}

void verifyCookie(Fixture& fixture, XGenericEventCookie* cookie)
{
    require(cookie == &fixture.event.xcookie && cookie->display == fixture.display() &&
            cookie->type == GenericEvent && cookie->extension == extensionOpcode &&
            cookie->evtype == XI_RawMotion && cookie->cookie == 0xfffffffeU,
            "expected the original mutable Xlib cookie storage");
}

}

extern "C" int ProofIsCancelled(Display* display)
{
    auto& fixture = fromDisplay(display);
    if (fixture.scenario == Scenario::CancelAfterRead && fixture.payload && fixture.checkedAcquired)
        return True;
    if (fixture.payload)
        fixture.checkedAcquired = true;
    return fixture.cancelled;
}

extern "C" {
decltype(XGrabPointer) __wrap_XGrabPointer;
decltype(XUngrabPointer) __wrap_XUngrabPointer;
decltype(XGetEventData) __wrap_XGetEventData;
decltype(XFreeEventData) __wrap_XFreeEventData;
}

extern "C" int __wrap_XGrabPointer(Display* display, Window target, Bool ownerEvents, unsigned int mask,
                                   int pointerMode, int keyboardMode, Window confineTo, Cursor cursor, Time time)
{
    auto& fixture = fromDisplay(display);
    require(target == window && ownerEvents == False && mask == PointerMotionMask &&
            pointerMode == GrabModeAsync && keyboardMode == GrabModeAsync &&
            confineTo == None && cursor == None && time == CurrentTime, "grab ABI arguments changed");
    require(!fixture.grabbed, "duplicate grab");
    fixture.calls.push_back(Call::Grab);
    if (fixture.scenario == Scenario::GrabDenied)
        return AlreadyGrabbed;
    fixture.grabbed = true;
    if (fixture.scenario == Scenario::CancelOnGrab)
        fixture.cancelled = true;
    return GrabSuccess;
}

extern "C" int __wrap_XUngrabPointer(Display* display, Time time)
{
    auto& fixture = fromDisplay(display);
    require(time == CurrentTime && fixture.grabbed && !fixture.payload, "invalid ungrab order or arguments");
    fixture.calls.push_back(Call::Ungrab);
    fixture.grabbed = false;
    return fixture.scenario == Scenario::UngrabRejected ? 0 : 1;
}

extern "C" Bool __wrap_XGetEventData(Display* display, XGenericEventCookie* cookie)
{
    auto& fixture = fromDisplay(display);
    verifyCookie(fixture, cookie);
    require(fixture.grabbed && !fixture.payload && !cookie->data, "invalid acquisition order");
    fixture.calls.push_back(Call::Acquire);
    if (fixture.scenario == Scenario::CookieDenied)
        return False;
    fixture.payload = std::make_unique<Payload>(display);
    if (fixture.scenario == Scenario::WrongPayloadExtension)
        fixture.payload->raw.extension = extensionOpcode + 1;
    if (fixture.scenario == Scenario::BadMask)
        fixture.payload->raw.valuators.mask_len = 33;
    if (fixture.scenario == Scenario::NullValues)
        fixture.payload->raw.raw_values = nullptr;
    cookie->data = &fixture.payload->raw;
    if (fixture.scenario == Scenario::CancelOnAcquire)
        fixture.cancelled = true;
    return True;
}

extern "C" void __wrap_XFreeEventData(Display* display, XGenericEventCookie* cookie)
{
    auto& fixture = fromDisplay(display);
    verifyCookie(fixture, cookie);
    require(fixture.grabbed && fixture.payload && cookie->data == &fixture.payload->raw, "invalid cookie release");
    fixture.calls.push_back(Call::Free);
    cookie->data = nullptr;
    fixture.payload.reset();
}

namespace {

void verify(Scenario scenario, std::vector<Call> expectedCalls, int expectedStatus)
{
    Fixture fixture(scenario);
    ProofMotion sample{99.0, 99.0};
    int status = 99;
    if (scenario == Scenario::WrongOwner) {
        std::thread worker([&] {
            status = x11_pointer_sample(fixture.owner, fixture.display(), window, extensionOpcode, &fixture.event, &sample);
        });
        worker.join();
    } else if (scenario == Scenario::InvalidStorage) {
        status = x11_pointer_sample(fixture.owner, fixture.display(), window, extensionOpcode, nullptr, &sample);
    } else if (scenario == Scenario::AliasedStorage) {
        auto* aliased = reinterpret_cast<ProofMotion*>(&fixture.event);
        status = x11_pointer_sample(fixture.owner, fixture.display(), window, extensionOpcode, &fixture.event, aliased);
    } else {
        status = x11_pointer_sample(fixture.owner, fixture.display(), window, extensionOpcode, &fixture.event, &sample);
    }

    if (status != expectedStatus)
        std::fprintf(stderr, "Scenario %d returned %d, expected %d\n", static_cast<int>(scenario), status, expectedStatus);
    require(status == expectedStatus, "unexpected outcome");
    require(fixture.calls == expectedCalls, "unexpected Xlib call sequence");
    require(!fixture.grabbed && !fixture.payload && !fixture.event.xcookie.data, "resource still owned");
    if (expectedStatus == PROOF_OK)
        require(sample.x == 0.0 && sample.y == -7.5, "wrong copied sample after cleanup");
    else
        require(sample.x == 99.0 && sample.y == 99.0, "failed sample published data");
}

}

int main(int argc, char** argv)
{
    using enum Call;
    if (argc == 2 && std::strcmp(argv[1], "--invalid-range") == 0) {
        verify(Scenario::Motion, {Grab, Acquire, Free, Ungrab}, -2);
        return 0;
    }
    if (argc != 1)
        return 64;
    verify(Scenario::Motion, {Grab, Acquire, Free, Ungrab}, PROOF_OK);
    verify(Scenario::GrabDenied, {Grab}, PROOF_GRAB_DENIED);
    verify(Scenario::CookieDenied, {Grab, Acquire, Ungrab}, PROOF_COOKIE_DENIED);
    verify(Scenario::PreCancelled, {}, PROOF_CANCELLED);
    verify(Scenario::CancelOnGrab, {Grab, Ungrab}, PROOF_CANCELLED);
    verify(Scenario::CancelOnAcquire, {Grab, Acquire, Free, Ungrab}, PROOF_CANCELLED);
    verify(Scenario::CancelAfterRead, {Grab, Acquire, Free, Ungrab}, PROOF_CANCELLED);
    verify(Scenario::WrongDisplay, {}, PROOF_MALFORMED_EVENT);
    verify(Scenario::WrongExtension, {}, PROOF_MALFORMED_EVENT);
    verify(Scenario::WrongPayloadExtension, {Grab, Acquire, Free, Ungrab}, PROOF_MALFORMED_EVENT);
    verify(Scenario::BadMask, {Grab, Acquire, Free, Ungrab}, -2);
    verify(Scenario::NullValues, {Grab, Acquire, Free, Ungrab}, -2);
    verify(Scenario::UngrabRejected, {Grab, Acquire, Free, Ungrab}, PROOF_UNGRAB_FAILED);
    verify(Scenario::WrongOwner, {}, -1);
    verify(Scenario::InvalidStorage, {}, -2);
    verify(Scenario::AliasedStorage, {}, -2);
    std::puts("X11 direct C imports and synchronous borrow lifecycle passed");
}
