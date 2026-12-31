// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
// Linux i386 system-call ABI witness. No libc, dynamic loader or PipeLang
// service provider participates in this test.
using Word = unsigned int;
using Integer = long long;
static_assert(sizeof(void*) == 4 && sizeof(long) == 4 && sizeof(Integer) == 8);
static_assert(alignof(Integer) == 4);

extern "C" Integer selectValue(Integer) asm("Select.Selection.Select");
extern "C" Integer echoValue(Integer) asm("Legacy.Legacy.Echo");
extern "C" Integer nextAlarm(Integer, Integer) asm("NativeProof.TelemetryAlarm.Alarm.Next");

namespace {

enum Call {
    Exit = 1,
    Fork = 2,
    Read = 3,
    Write = 4,
    Open = 5,
    Close = 6,
    WaitPid = 7,
    Seek64 = 140,
    ClockGetTime = 265,
    Socket = 359,
    SocketPair = 360,
    Bind = 361,
    Connect = 362,
    GetSocketName = 367,
    Statx = 383,
    ClockGetTime64 = 403,
    SetTimes64 = 412
};

int invoke(Call call, Word first = 0, Word second = 0, Word third = 0, Word fourth = 0, Word fifth = 0)
{
    int result;
    asm volatile("int $0x80"
        : "=a"(result)
        : "0"(call), "b"(first), "c"(second), "d"(third), "S"(fourth), "D"(fifth)
        : "memory", "cc");
    return result;
}

Word address(const void* pointer)
{
    return reinterpret_cast<Word>(pointer);
}

[[noreturn]] void finish(int status)
{
    invoke(Exit, status);
    __builtin_unreachable();
}

void checkScalars()
{
    constexpr Integer minimum = -9223372036854775807LL - 1;
    constexpr Integer maximum = 9223372036854775807LL;
    constexpr Integer inputs[] = {minimum, -4294967257LL, -1, 0, 38, 39, 4294967296LL, maximum};
    for (Integer input : inputs) {
        if (echoValue(input) != input || selectValue(input) != (input >= 39 ? 42 : 7))
            finish(10);
    }
    if (nextAlarm(1, 4294967296LL) != 2 || nextAlarm(4294967297LL, 81) != 1 ||
        nextAlarm(2, -4294967216LL) != 0)
        finish(11);

    constexpr Integer samples[] = {0, 79, 80, 79, 81, 80, 70, 60, 59, 80, 80, 0};
    constexpr char expected[] = "001012220120";
    char trace[sizeof(expected)];
    Integer state = 0;
    for (Word index = 0; index < sizeof(expected) - 1; ++index) {
        state = nextAlarm(state, samples[index]);
        if (state != expected[index] - '0')
            finish(12);
        trace[index] = static_cast<char>('0' + state);
    }
    trace[sizeof(trace) - 1] = '\n';
    if (invoke(Write, 1, address(trace), sizeof(trace)) != sizeof(trace))
        finish(13);
}

struct Time64 {
    Integer seconds;
    Integer nanoseconds;
};

struct FileInfo {
    Word mask;
    char preceding[36];
    Integer size;
    char attributes[64];
    Integer modifiedSeconds;
    Word modifiedNanoseconds;
    char remaining[132];
};
static_assert(sizeof(FileInfo) == 256 && __builtin_offsetof(FileInfo, modifiedSeconds) == 112);

void checkTime()
{
    struct Time32 {
        int seconds;
        int nanoseconds;
    } legacy;
    Time64 before;
    Time64 after;
    constexpr Word monotonic = 1;
    if (invoke(ClockGetTime64, monotonic, address(&before)) != 0 ||
        invoke(ClockGetTime, monotonic, address(&legacy)) != 0 ||
        invoke(ClockGetTime64, monotonic, address(&after)) != 0)
        finish(20);
    if (before.seconds < 0 || before.seconds > legacy.seconds || after.seconds < legacy.seconds ||
        legacy.nanoseconds < 0 || legacy.nanoseconds >= 1000000000 ||
        before.nanoseconds < 0 || before.nanoseconds >= 1000000000 ||
        after.nanoseconds < 0 || after.nanoseconds >= 1000000000 ||
        (before.seconds == legacy.seconds && before.nanoseconds > legacy.nanoseconds) ||
        (after.seconds == legacy.seconds && after.nanoseconds < legacy.nanoseconds))
        finish(21);
}

void checkFile()
{
    constexpr Word createExclusiveReadWrite = 0100 | 0200 | 02;
    constexpr Word currentDirectory = static_cast<Word>(-100);
    constexpr Word sizeAndModification = 0x200 | 0x40;
    const Word path = address("clock.fixture");
    const int descriptor = invoke(Open, path, createExclusiveReadWrite, 0600);
    if (descriptor < 0)
        finish(30);
    // Move above 4 GiB without extending the file or allocating blocks.
    Integer position = 0;
    if (invoke(Seek64, descriptor, 1, 39, address(&position), 0) != 0 ||
        echoValue(position) != 4294967335LL || invoke(Close, descriptor) != 0)
        finish(31);

    constexpr Time64 times[] = {{2147483648LL, 0}, {2208988800LL, 123456789}};
    if (invoke(SetTimes64, currentDirectory, path, address(times), 0) != 0)
        finish(32);
    FileInfo info;
    if (invoke(Statx, currentDirectory, path, 0, sizeAndModification, address(&info)) != 0 ||
        (info.mask & sizeAndModification) != sizeAndModification || info.size != 0 ||
        echoValue(info.modifiedSeconds) != times[1].seconds || info.modifiedNanoseconds != times[1].nanoseconds)
        finish(33);
}

void checkProcess()
{
    int sockets[2];
    constexpr Word unixDomain = 1;
    constexpr Word datagram = 2;
    if (invoke(SocketPair, unixDomain, datagram, 0, address(sockets)) != 0)
        finish(40);
    const int child = invoke(Fork);
    if (child < 0)
        finish(41);
    if (child == 0) {
        invoke(Close, sockets[0]);
        const Integer value = echoValue(-4294967257LL);
        if (invoke(Write, sockets[1], address(&value), sizeof(value)) != sizeof(value))
            finish(42);
        finish(17);
    }
    invoke(Close, sockets[1]);
    Integer value = 0;
    const int count = invoke(Read, sockets[0], address(&value), sizeof(value));
    invoke(Close, sockets[0]);
    int status = 0;
    if (invoke(WaitPid, child, address(&status), 0) != child || status != (17 << 8) ||
        count != sizeof(value) || value != -4294967257LL)
        finish(43);
}

void checkLoopback()
{
    constexpr Word ipv4 = 2;
    constexpr Word datagram = 2;
    struct Endpoint {
        unsigned short family;
        unsigned short port;
        unsigned char ip[4];
        unsigned char reserved[8];
    };
    Endpoint local{ipv4, 0, {127, 0, 0, 1}, {}};
    Word length = sizeof(local);
    const int receiver = invoke(Socket, ipv4, datagram);
    const int sender = invoke(Socket, ipv4, datagram);
    if (receiver < 0 || sender < 0 || invoke(Bind, receiver, address(&local), length) != 0)
        finish(50);
    if (invoke(GetSocketName, receiver, address(&local), address(&length)) != 0 ||
        length != sizeof(local) || local.port == 0 || local.family != ipv4 ||
        local.ip[0] != 127 || local.ip[1] != 0 || local.ip[2] != 0 || local.ip[3] != 1)
        finish(51);
    if (invoke(Connect, sender, address(&local), length) != 0)
        finish(52);
    const Integer sample = echoValue(4294967296LL);
    Integer received = 0;
    if (invoke(Write, sender, address(&sample), sizeof(sample)) != sizeof(sample) ||
        invoke(Read, receiver, address(&received), sizeof(received)) != sizeof(received) ||
        received != sample || nextAlarm(1, received) != 2)
        finish(53);
    if (invoke(Close, sender) != 0 || invoke(Close, receiver) != 0)
        finish(54);
}

}

extern "C" [[noreturn]] void runChecks()
{
    checkScalars();
    checkTime();
    checkFile();
    checkProcess();
    checkLoopback();
    finish(0);
}

asm(".text\n"
    ".globl _start\n"
    "_start:\n"
    "andl $-16, %esp\n"
    "call runChecks\n"
    ".section .note.GNU-stack,\"\",@progbits\n"
    ".text\n");
