#include "BoundedProcess.h"
#include <chrono>
#include <csignal>
#include <fcntl.h>
#ifdef __linux__
#include <sys/prctl.h>
#endif
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

namespace native_app {
Completion execute(const fs::path& root, const Request& request) {
    using namespace std::chrono;
    std::vector<char*> arguments;
    for (const auto& arg : request.argv)
        arguments.push_back(const_cast<char*>(arg.c_str()));
    arguments.push_back(nullptr);

    int output[2];
    if (pipe(output) != 0)
        throw std::runtime_error("Cannot create child output pipe");
    if (fcntl(output[0], F_SETFD, FD_CLOEXEC) < 0 ||
        fcntl(output[1], F_SETFD, FD_CLOEXEC) < 0 ||
        fcntl(output[0], F_SETFL, O_NONBLOCK) < 0) {
        close(output[0]);
        close(output[1]);
        throw std::runtime_error("Cannot configure child output");
    }
    const auto deadline = steady_clock::now() + seconds(request.seconds);
    const pid_t parent = getpid();
    pid_t child = fork();
    if (child == 0) {
#ifdef __linux__
        if (prctl(PR_SET_PDEATHSIG, SIGKILL) != 0)
            _exit(126);
#endif
        if (getppid() != parent)
            _exit(126);
        int input = open("/dev/null", O_RDONLY | O_CLOEXEC);
        if (setpgid(0, 0) || chdir(root.c_str()) || dup2(input, STDIN_FILENO) < 0 ||
            dup2(output[1], STDOUT_FILENO) < 0 || dup2(output[1], STDERR_FILENO) < 0)
            _exit(126);
        execv(arguments.front(), arguments.data());
        _exit(127);
    }
    close(output[1]);
    if (child < 0) {
        close(output[0]);
        throw std::runtime_error("Cannot start test");
    }
    setpgid(child, child);
    std::string log;
    bool truncated = false;
    auto drain = [&] {
        char buffer[8192];
        for (int batch = 0; batch < 32; ++batch) {
            auto count = read(output[0], buffer, sizeof(buffer));
            if (count <= 0)
                break;
            auto keep = std::min<size_t>(count, 65536 - log.size());
            log.append(buffer, keep);
            if (keep < static_cast<size_t>(count))
                truncated = true;
        }
    };
    int status = 0;
    bool expired = false;
    for (;;) {
        drain();
        auto waited = waitpid(child, &status, WNOHANG);
        if (waited == child)
            break;
        if (waited < 0 && errno != EINTR) {
            close(output[0]);
            throw std::runtime_error("Cannot collect child status");
        }
        if (steady_clock::now() >= deadline) {
            expired = true;
            kill(-child, SIGKILL);
            kill(child, SIGKILL);
            while (waitpid(child, &status, 0) < 0 && errno == EINTR) {}
            break;
        }
        std::this_thread::sleep_for(milliseconds(5));
    }
    kill(-child, SIGKILL);
    drain();
    close(output[0]);
    if (truncated)
        log += "\n[output truncated]";
    Exit outcome = Exit::failure;
    std::string detail;
    if (expired) {
        outcome = Exit::timeout;
        detail = "Exceeded " + std::to_string(request.seconds) + " seconds";
    } else if (WIFEXITED(status)) {
        detail = "Exit " + std::to_string(WEXITSTATUS(status));
        if (WEXITSTATUS(status) == 0)
            outcome = Exit::success;
    } else {
        detail = "Signal " + std::to_string(WTERMSIG(status));
    }
    return {outcome, std::move(detail), std::move(log)};
}
}
