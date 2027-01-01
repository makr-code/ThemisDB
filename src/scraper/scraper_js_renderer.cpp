/**
 * @file scraper_js_renderer.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.11
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "scraper/scraper_js_renderer.h"
#include "scraper/scraper_api_contract.h"
#include <sstream>
#include <stdexcept>
#include <cstdio>
#include <cstring>
#include <array>
#include <chrono>
#include <iomanip>
#include <vector>
#include <string>
#include <algorithm>
#include <string_view>

#ifdef _WIN32
#  include <windows.h>
#endif

#if defined(__unix__) || defined(__APPLE__)
#  include <sys/stat.h>
#  include <sys/types.h>
#  include <sys/wait.h>
#  include <unistd.h>
#  include <fcntl.h>
#  include <cerrno>
#endif

namespace themis {
namespace scraper {

#if defined(__unix__) || defined(__APPLE__)
namespace {
void terminateRendererProcess(pid_t pid) {
    if (::kill(-pid, SIGKILL) != 0) {
        ::kill(pid, SIGKILL);
    }
}
} // namespace
#endif

#ifdef _WIN32
namespace {

std::string quoteWindowsArgument(std::string_view argument) {
    if (!argument.empty() &&
        argument.find_first_of(" \t\"") == std::string_view::npos) {
        return std::string(argument);
    }

    std::string quoted{"\""};
    std::size_t backslashes = 0;
    for (const char ch : argument) {
        if (ch == '\\') {
            ++backslashes;
            continue;
        }
        if (ch == '"') {
            quoted.append(backslashes * 2 + 1, '\\');
            quoted.push_back('"');
            backslashes = 0;
            continue;
        }
        quoted.append(backslashes, '\\');
        backslashes = 0;
        quoted.push_back(ch);
    }
    quoted.append(backslashes * 2, '\\');
    quoted.push_back('"');
    return quoted;
}

std::vector<std::string> rendererArguments(const JsRenderRequest& req,
                                           const std::string& renderer_cmd) {
    std::vector<std::string> arguments;
    std::istringstream command(renderer_cmd);
    std::string token;
    while (command >> token) {
        arguments.push_back(std::move(token));
    }
    arguments.push_back(req.url);
    if (req.timeout_ms > 0) {
        arguments.push_back("--timeout");
        arguments.push_back(std::to_string(req.timeout_ms));
    }
    if (!req.wait_selector.empty()) {
        arguments.push_back("--wait-for");
        arguments.push_back(req.wait_selector);
    }
    for (const auto& [name, value] : req.headers) {
        arguments.push_back("--header");
        arguments.push_back(name + ": " + value);
    }
    arguments.insert(arguments.end(), req.extra_args.begin(), req.extra_args.end());
    return arguments;
}

} // namespace
#endif

// ============================================================================
// SubprocessJSRenderer
// ============================================================================

SubprocessJSRenderer::SubprocessJSRenderer(std::string renderer_cmd)
    : renderer_cmd_(std::move(renderer_cmd)) {}

bool SubprocessJSRenderer::isAvailable() const {
    if (renderer_cmd_.empty()) {
      return false;
    }
#if defined(__unix__) || defined(__APPLE__)
    // Extract the executable token (first whitespace-delimited word)
    const std::size_t sp = renderer_cmd_.find(' ');
    const std::string exe = (sp != std::string::npos)
                          ? renderer_cmd_.substr(0, sp)
                          : renderer_cmd_;
    if (exe.empty()) {
      return false;
    }

    if (exe.front() == '/') {
        // Absolute path: use stat + executable bit directly (no shell)
        struct stat st{};
        return ::stat(exe.c_str(), &st) == 0 && (st.st_mode & S_IXUSR);
    }

    // Relative / bare name: search PATH manually using access(2) without shell
    const char* path_env = ::getenv("PATH");
    if (!path_env) {
      return false;
    }
    std::string path_str = path_env;
    std::size_t pos = 0;
    while (true) {
        const std::size_t colon = path_str.find(':', pos);
        const std::string dir = (colon == std::string::npos)
                              ? path_str.substr(pos)
                              : path_str.substr(pos, colon - pos);
        if (!dir.empty()) {
            const std::string candidate = dir + "/" + exe;
            if (::access(candidate.c_str(), X_OK) == 0) {
              return true;
            }
        }
        if (colon == std::string::npos) {
          break;
        }
        pos = colon + 1;
    }
    return false;
#else
    std::istringstream command(renderer_cmd_);
    std::string executable;
    return static_cast<bool>(command >> executable);
#endif
}

std::string SubprocessJSRenderer::buildCommand(const JsRenderRequest& req) const {
    // Returns the argument vector – used by the fork/exec path.
    // Not used directly for shell execution; kept for reference.
    std::ostringstream cmd = {};
    cmd << renderer_cmd_ << " " << req.url;
    if (req.timeout_ms > 0)
        cmd << " --timeout " << req.timeout_ms;
    if (!req.wait_selector.empty())
        cmd << " --wait-for " << req.wait_selector;
    return cmd.str();
}

/**
 * @brief Render.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: isAvailable(), std::chrono::steady_clock::now(), defined(), ss(), push_back(), std::to_string(), empty(), reserve().
 */
JsRenderResult SubprocessJSRenderer::render(const JsRenderRequest& req) {
    JsRenderResult result = {};

    if (!isAvailable()) {
        result.success = false;
        result.error   = "JS renderer not available: '" + renderer_cmd_ + "'";
        return result;
    }

    const auto t0 = std::chrono::steady_clock::now();

#if defined(__unix__) || defined(__APPLE__)
    // Build argv without going through a shell (avoids command injection).
    // Split renderer_cmd_ on spaces to get the executable + its fixed args.
    std::vector<std::string> tokens;
    {
        std::istringstream ss(renderer_cmd_);
        std::string tok = {};
        while (ss >> tok) {
          tokens.push_back(tok);
        }
    }
    // Append request-specific arguments
    tokens.push_back(req.url);
    if (req.timeout_ms > 0) {
        tokens.push_back("--timeout");
        tokens.push_back(std::to_string(req.timeout_ms));
    }
    if (!req.wait_selector.empty()) {
        tokens.push_back("--wait-for");
        tokens.push_back(req.wait_selector);
    }
    for (const auto& kv : req.headers) {
        tokens.push_back("--header");
        tokens.push_back(kv.first + ": " + kv.second);
    }
    for (const auto& arg : req.extra_args) {
      tokens.push_back(arg);
    }

    // Build null-terminated argv for execv
    std::vector<char*> argv = {};

    argv.reserve(tokens.size() + 1);
    for (auto& t : tokens) {
      argv.push_back(const_cast<char*>(t.c_str()));
    }
    argv.push_back(nullptr);

    // Create a pipe to capture stdout
    int pipefd[2];
    if (::pipe(pipefd) != 0) {
        result.success = false;
        result.error   = "pipe() failed";
        return result;
    }

    const pid_t pid = ::fork();
    if (pid < 0) {
        ::close(pipefd[0]);
        ::close(pipefd[1]);
        result.success = false;
        result.error   = "fork() failed";
        return result;
    }

    if (pid == 0) {
        ::setsid();
        // Child: redirect stdout → write end of pipe; close stderr
        ::dup2(pipefd[1], STDOUT_FILENO);
        ::close(pipefd[0]);
        ::close(pipefd[1]);
        // Redirect stderr to /dev/null
        const int dev_null = ::open("/dev/null", O_WRONLY);
        if (dev_null >= 0) { ::dup2(dev_null, STDERR_FILENO); ::close(dev_null); }
        ::execvp(argv[0], argv.data());
        ::_exit(127); // execvp failed
    }

    // Parent: read non-blockingly and enforce the caller's timeout.
    ::close(pipefd[1]);
    if (::fcntl(pipefd[0], F_SETFL,
                ::fcntl(pipefd[0], F_GETFL, 0) | O_NONBLOCK) == -1) {
        terminateRendererProcess(pid);
        ::waitpid(pid, nullptr, 0);
        ::close(pipefd[0]);
        result.success = false;
        result.error = "Failed to configure renderer output pipe";
        return result;
    }
    std::string html = {};
    int status = 0;
    bool child_exited = false;
    bool timed_out = false;
    bool output_limit = false;
    bool pipe_error = false;
    const auto deadline = std::chrono::steady_clock::now() +
        std::chrono::milliseconds(req.timeout_ms > 0 ? req.timeout_ms : 1);
    std::array<char, 4096> buf{};
    while (true) {
        if (std::chrono::steady_clock::now() >= deadline) {
            timed_out = true;
            terminateRendererProcess(pid);
            ::waitpid(pid, &status, 0);
            child_exited = true;
            break;
        }
        const ssize_t n = ::read(
            pipefd[0], buf.data(), static_cast<std::size_t>(buf.size()));
        if (n > 0) {
            const auto bytes = static_cast<std::size_t>(n);
            if (bytes > kMaxPageContentBytes - html.size()) {
                output_limit = true;
                terminateRendererProcess(pid);
                ::waitpid(pid, &status, 0);
                child_exited = true;
                break;
            }
            html.append(buf.data(), bytes);
            continue;
        }
        if (n == 0) {
            if (child_exited) {
                break;
            }
            const pid_t waited = ::waitpid(pid, &status, WNOHANG);
            if (waited == pid) {
                child_exited = true;
                break;
            }
            if (std::chrono::steady_clock::now() >= deadline) {
                timed_out = true;
                terminateRendererProcess(pid);
                ::waitpid(pid, &status, 0);
                child_exited = true;
                break;
            }
            ::usleep(1000);
            continue;
        }
        if (errno == EINTR) {
            continue;
        }
        if (errno != EAGAIN && errno != EWOULDBLOCK) {
            pipe_error = true;
            terminateRendererProcess(pid);
            ::waitpid(pid, &status, 0);
            child_exited = true;
            break;
        }
        if (!child_exited) {
            const pid_t waited = ::waitpid(pid, &status, WNOHANG);
            if (waited == pid) {
                child_exited = true;
                continue;
            }
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            timed_out = true;
            terminateRendererProcess(pid);
            ::waitpid(pid, &status, 0);
            child_exited = true;
            break;
        }
        if (child_exited) {
            break;
        }
        ::usleep(1000);
    }
    ::close(pipefd[0]);
    if (!child_exited) {
        ::waitpid(pid, &status, 0);
    }
    const int exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;

    const auto t1  = std::chrono::steady_clock::now();
    result.elapsed_ms = static_cast<long>(
        std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count());

    if (timed_out) {
        result.success = false;
        result.error = "Renderer timed out after " +
            std::to_string(req.timeout_ms) + " ms";
    } else if (output_limit) {
        result.success = false;
        result.error = "Renderer output exceeded maximum page size";
    } else if (pipe_error) {
        result.success = false;
        result.error = "Failed while reading renderer output";
    } else if (exit_code == 0 && !html.empty()) {
        result.success     = true;
        result.html        = std::move(html);
        result.status_code = 200;
    } else {
        result.success = false;
        result.error   = "Renderer exited with code " + std::to_string(exit_code);
    }
#else
    SECURITY_ATTRIBUTES pipe_security{};
    pipe_security.nLength = sizeof(pipe_security);
    pipe_security.bInheritHandle = TRUE;
    HANDLE child_stdout_read = nullptr;
    HANDLE child_stdout_write = nullptr;
    if (!::CreatePipe(&child_stdout_read, &child_stdout_write, &pipe_security, 0) ||
        !::SetHandleInformation(
            child_stdout_read, HANDLE_FLAG_INHERIT, 0)) {
        if (child_stdout_read) {
            ::CloseHandle(child_stdout_read);
        }
        if (child_stdout_write) {
            ::CloseHandle(child_stdout_write);
        }
        result.success = false;
        result.error = "Failed to create renderer output pipe";
        return result;
    }

    const auto arguments = rendererArguments(req, renderer_cmd_);
    std::string command_line;
    for (const auto& argument : arguments) {
        if (!command_line.empty()) {
            command_line.push_back(' ');
        }
        command_line += quoteWindowsArgument(argument);
    }

    STARTUPINFOA startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdOutput = child_stdout_write;
    startup.hStdError = ::GetStdHandle(STD_ERROR_HANDLE);
    startup.hStdInput = ::GetStdHandle(STD_INPUT_HANDLE);
    PROCESS_INFORMATION process{};
    if (!::CreateProcessA(
            nullptr,
            command_line.data(),
            nullptr,
            nullptr,
            TRUE,
            CREATE_NO_WINDOW,
            nullptr,
            nullptr,
            &startup,
            &process)) {
        ::CloseHandle(child_stdout_read);
        ::CloseHandle(child_stdout_write);
        result.success = false;
        result.error = "Failed to launch renderer process";
        return result;
    }
    ::CloseHandle(child_stdout_write);

    std::string html;
    std::array<char, 4096> buffer{};
    bool timed_out = false;
    bool output_limit = false;
    bool child_done = false;
    const auto deadline = std::chrono::steady_clock::now() +
        std::chrono::milliseconds(req.timeout_ms > 0 ? req.timeout_ms : 1);
    while (!child_done) {
        DWORD bytes_available = 0;
        if (::PeekNamedPipe(
                child_stdout_read, nullptr, 0, nullptr,
                &bytes_available, nullptr) &&
            bytes_available > 0) {
            DWORD bytes_read = 0;
            const auto to_read = std::min<DWORD>(
                bytes_available,
                static_cast<DWORD>(buffer.size()));
            if (::ReadFile(
                    child_stdout_read, buffer.data(), to_read,
                    &bytes_read, nullptr) &&
                bytes_read > 0) {
                if (bytes_read > kMaxPageContentBytes - html.size()) {
                    output_limit = true;
                    ::TerminateProcess(process.hProcess, 1);
                    ::WaitForSingleObject(process.hProcess, INFINITE);
                    break;
                }
                html.append(buffer.data(), bytes_read);
                continue;
            }
        }

        if (::WaitForSingleObject(process.hProcess, 0) == WAIT_OBJECT_0) {
            child_done = true;
            DWORD bytes_read = 0;
            while (::ReadFile(
                       child_stdout_read, buffer.data(),
                       static_cast<DWORD>(buffer.size()),
                       &bytes_read, nullptr) &&
                   bytes_read > 0) {
                if (bytes_read > kMaxPageContentBytes - html.size()) {
                    output_limit = true;
                    break;
                }
                html.append(buffer.data(), bytes_read);
                bytes_read = 0;
            }
            break;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            timed_out = true;
            ::TerminateProcess(process.hProcess, 1);
            ::WaitForSingleObject(process.hProcess, INFINITE);
            break;
        }
        ::Sleep(1);
    }
    ::CloseHandle(child_stdout_read);

    DWORD exit_code = 1;
    ::GetExitCodeProcess(process.hProcess, &exit_code);
    ::CloseHandle(process.hThread);
    ::CloseHandle(process.hProcess);
    const auto t1  = std::chrono::steady_clock::now();
    result.elapsed_ms = static_cast<long>(
        std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count());
    if (timed_out) {
        result.error = "Renderer timed out after " +
            std::to_string(req.timeout_ms) + " ms";
    } else if (output_limit) {
        result.error = "Renderer output exceeded maximum page size";
    } else if (exit_code == 0 && !html.empty()) {
        result.success = true;
        result.html = std::move(html);
        result.status_code = 200;
    } else {
        result.error = "Renderer exited with code " +
            std::to_string(exit_code);
    }
#endif

    return result;
}

} // namespace scraper
} // namespace themis
