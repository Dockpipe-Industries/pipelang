// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

namespace {

using namespace std::chrono_literals;

void require(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

void writeAll(int descriptor, std::string_view bytes)
{
    while (!bytes.empty()) {
        const auto count = ::write(descriptor, bytes.data(), bytes.size());
        if (count < 0 && errno == EINTR)
            continue;
        require(count > 0, "write failed");
        bytes.remove_prefix(static_cast<std::size_t>(count));
    }
}

volatile std::sig_atomic_t terminated = 0;

void terminate(int)
{
    terminated = 1;
}

sockaddr_in loopback(int port)
{
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(static_cast<std::uint16_t>(port));
    return address;
}

void timeout(int socket)
{
    const timeval limit{2, 0};
    require(::setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit)) == 0,
            "could not set receive timeout");
    require(::setsockopt(socket, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof(limit)) == 0,
            "could not set send timeout");
}

std::string readToEnd(int socket)
{
    std::string message;
    std::array<char, 256> bytes;
    while (message.size() < 1024) {
        const auto count = ::read(socket, bytes.data(), bytes.size());
        require(count >= 0, "socket read failed");
        if (count == 0)
            return message;
        message.append(bytes.data(), static_cast<std::size_t>(count));
    }
    throw std::runtime_error("message exceeded its bound");
}

void request(std::string_view port, std::string_view expected)
{
    const auto number = std::stoi(std::string(port));
    require(number > 0 && number <= 65535, "invalid readiness port");
    const int client = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    require(client >= 0, "could not open client socket");
    timeout(client);
    const auto address = loopback(number);
    require(::connect(client, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0,
            "could not connect to ready child");
    writeAll(client, "GET / HTTP/1.0\r\n\r\n");
    require(::shutdown(client, SHUT_WR) == 0, "could not close request");
    const auto response = readToEnd(client);
    ::close(client);
    require(response == "HTTP/1.0 200 OK\r\n\r\n" + std::string(expected), "wrong service response");
}

int serve(std::string_view role, const char* cwd)
{
    require(std::filesystem::current_path() == cwd && !std::getenv("PIPELANG_PARENT_ONLY"),
            "wrong working directory or parent environment leak");
    const auto* sentinel = std::getenv("PIPELANG_RUNTIME_ONLY");
    if (role == "runtime")
        require(sentinel && std::string_view(sentinel) == "synthetic", "missing runtime sentinel");
    else
        require(!sentinel, "adapter received the runtime sentinel");

    struct sigaction handler{};
    handler.sa_handler = terminate;
    ::sigemptyset(&handler.sa_mask);
    require(::sigaction(SIGTERM, &handler, nullptr) == 0, "could not install TERM handler");

    const int listener = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    require(listener >= 0, "could not open listener socket");
    auto address = loopback(0);
    socklen_t size = sizeof(address);
    require(::bind(listener, reinterpret_cast<const sockaddr*>(&address), size) == 0 &&
            ::listen(listener, 2) == 0 &&
            ::getsockname(listener, reinterpret_cast<sockaddr*>(&address), &size) == 0, "listener setup failed");

    const auto descendant = ::fork();
    require(descendant >= 0, "could not start group member");
    if (descendant == 0) {
        ::close(listener);
        while (!terminated)
            std::this_thread::sleep_for(5ms);
        writeAll(STDERR_FILENO, "group-stopped\n");
        ::_exit(0);
    }

    const auto port = std::to_string(ntohs(address.sin_port));
    writeAll(STDOUT_FILENO, port.substr(0, 1));
    std::this_thread::sleep_for(60ms);
    writeAll(STDOUT_FILENO, port.substr(1) + "\n");
    if (role == "adapter")
        writeAll(STDERR_FILENO, std::string(128 * 1024, 'd'));
    const int client = ::accept4(listener, nullptr, nullptr, SOCK_CLOEXEC);
    require(client >= 0, "could not accept the fixture request");
    timeout(client);
    require(readToEnd(client) == "GET / HTTP/1.0\r\n\r\n", "bad fixture request");
    writeAll(client, "HTTP/1.0 200 OK\r\n\r\n" + std::string(role));
    ::close(client);
    ::close(listener);

    int status = 0;
    pid_t waited;
    do {
        waited = ::waitpid(descendant, &status, 0);
    } while (waited < 0 && errno == EINTR);
    require(terminated && waited == descendant && WIFEXITED(status) && WEXITSTATUS(status) == 0,
            "the process group failed to terminate gracefully");
    return 0;
}

void reportStopDiagnostic(int)
{
    constexpr char diagnostic[] = "stopped diagnostic";
    const auto written = ::write(STDERR_FILENO, diagnostic, sizeof(diagnostic) - 1);
    ::_exit(written == sizeof(diagnostic) - 1 ? 0 : 2);
}

}

int main(int argc, char** argv)
{
    try {
        require(argc >= 2, "missing fixture mode");
        const std::string_view mode = argv[1];
        if (mode == "request") {
            require(argc == 4, "missing request inputs");
            request(argv[2], argv[3]);
            return 0;
        }
        if (mode == "runtime" || mode == "adapter") {
            require(argc == 4 && std::string_view(argv[2]) == "literal ;$(false)*", "literal service inputs changed");
            return serve(mode, argv[3]);
        }
        if (mode == "early") {
            writeAll(STDERR_FILENO, std::string(16000, 'e'));
            return 17;
        }
        if (mode == "oversize")
            writeAll(STDOUT_FILENO, std::string(4096, 'x') + "\n");
        if (mode == "diagnostic-on-stop") {
            struct sigaction action{};
            action.sa_handler = reportStopDiagnostic;
            ::sigemptyset(&action.sa_mask);
            require(::sigaction(SIGTERM, &action, nullptr) == 0, "could not install cleanup diagnostic handler");
            writeAll(STDOUT_FILENO, "\n");
            std::this_thread::sleep_for(20s);
            return 3;
        }
        if (mode == "stubborn") {
            ::signal(SIGTERM, SIG_IGN);
            writeAll(STDOUT_FILENO, "stubborn\n");
        }

        std::this_thread::sleep_for(20s);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 2;
    }
}
