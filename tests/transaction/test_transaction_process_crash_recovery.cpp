#include "transaction/distributed_transaction_manager.h"
#include "sharding/epoch_fencing.h"
#include "sharding/two_phase_commit_participant.h"
#include "sharding/two_phase_commit_coordinator.h"
#include "storage/rocksdb_wrapper.h"
#include "transaction/crash_recovery_manager.h"
#include "transaction/lock_manager.h"

#include <gtest/gtest.h>
#include <rocksdb/db.h>
#include <rocksdb/write_batch.h>

#include <algorithm>
#include <cctype>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

using namespace themis::transaction;

namespace {

std::string g_executable_path;

#if defined(_WIN32)
using ProcessDescriptor = HANDLE;

std::string handleArgument(ProcessDescriptor descriptor) {
    return std::to_string(reinterpret_cast<uintptr_t>(descriptor));
}

ProcessDescriptor parseHandleArgument(const char* text) {
    const auto value = std::stoull(text);
    return reinterpret_cast<ProcessDescriptor>(static_cast<uintptr_t>(value));
}
#else
using ProcessDescriptor = int;

std::string handleArgument(ProcessDescriptor descriptor) {
    return std::to_string(descriptor);
}

ProcessDescriptor parseHandleArgument(const char* text) {
    return std::stoi(text);
}
#endif

void appendParticipantRecord(
    const std::string& wal_directory,
    const std::string& transaction_id,
    themis::sharding::WALEntryType type
) {
    themis::sharding::WALManagerConfig config;
    config.wal_directory = wal_directory;
    themis::sharding::WALManager wal(config);

    themis::sharding::WALEntry entry;
    entry.type = type;
    entry.transaction_id = transaction_id;
    entry.data = nlohmann::json::object();
    wal.append(entry);
    wal.flush();
}

std::vector<themis::sharding::WALEntry> readWal(
    const std::string& wal_directory,
    themis::sharding::WALTypeDomain domain =
        themis::sharding::WALTypeDomain::CANONICAL) {
    themis::sharding::WALManagerConfig config;
    config.wal_directory = wal_directory;
    themis::sharding::WALManager wal(config, domain);
    return wal.readRange(wal.getOldestLSN());
}

std::string makePreparePayload(
    const std::shared_ptr<themis::sharding::EpochFencingManager>& fencing_manager
) {
    const auto token = fencing_manager->makeToken();
    const auto issued_at_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        token.issued_at.time_since_epoch()).count();
    nlohmann::json payload;
    payload["operations"] = nlohmann::json::array({
        {{"type", "put"}, {"key", "participant-key"}, {"value", "durable"}},
    });
    payload["fencing_token"] = {
        {"epoch", token.epoch},
        {"issuer", token.issuer},
        {"shard_id", token.shard_id},
        {"issued_at_ms", issued_at_ms},
    };
    return payload.dump();
}

std::string makeTempDirectory(const std::string& scenario) {
    const auto path = std::filesystem::current_path() /
        ("themis_process_crash_" + scenario + "_" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if (!std::filesystem::create_directory(path)) {
        throw std::runtime_error("crash-test directory already exists");
    }
    return path.string();
}

void notifyAndWait(ProcessDescriptor descriptor, char marker) {
#if defined(_WIN32)
    DWORD written = 0;
    if (!::WriteFile(descriptor, &marker, sizeof(marker), &written, nullptr) ||
        written != sizeof(marker)) {
        return;
    }
    for (;;) {
        ::Sleep(INFINITE);
    }
#else
    if (::write(descriptor, &marker, sizeof(marker)) != sizeof(marker)) {
        return;
    }
    for (;;) {
        ::pause();
    }
#endif
}

int runHelperWalCrashChild(
    const std::string& db_path,
    const std::string& wal_path,
    ProcessDescriptor control_fd
) {
    themis::RocksDBWrapper::Config config;
    config.db_path = db_path;
    config.enable_wal = true;
    themis::RocksDBWrapper db(config);
    if (!db.open()) {
        return 51;
    }

    CrashRecoveryManager recovery(wal_path, false);
    constexpr uint64_t transaction_id = 61001;
    if (!recovery.logBegin(transaction_id, themis::IsolationLevel::READ_COMMITTED) ||
        !recovery.logOperation(
            transaction_id, "put", "process-restore", "old-value", "new-value") ||
        !db.put("process-restore", std::string("new-value")) ||
        !recovery.logOperation(
            transaction_id, "put", "process-delete", std::nullopt, "created") ||
        !db.put("process-delete", std::string("created"))) {
        return 52;
    }
    notifyAndWait(control_fd, 'H');
    return 53;
}

int runCoordinatorChild(
    const std::string& stage,
    const std::string& coordinator_wal,
    const std::string& participant_wal,
    ProcessDescriptor control_fd
) {
    DistributedTxnManagerConfig config;
    config.wal_directory = coordinator_wal;
    config.commit_timestamp_provider =
        [](const std::string&) -> std::optional<int64_t> {
            return 123456789;
        };
    config.prepare_timeout = std::chrono::minutes(2);
    config.commit_timeout = std::chrono::minutes(2);
    config.remote_phase1_dispatch =
        [&stage, participant_wal, control_fd](
            const std::string& transaction_id,
            const std::string&,
            const std::string&,
            const std::set<std::string>&) {
            if (stage == "after_decision") {
                // This scenario creates a real participant PREPARE after coordinator recovery.
                return true;
            }
            appendParticipantRecord(
                participant_wal, transaction_id,
                themis::sharding::WALEntryType::PREPARE_TX);
            if (stage == "prepare_before_ack") {
                notifyAndWait(control_fd, 'V');
            }
            return true;
        };
    config.remote_phase2_dispatch =
        [&stage, participant_wal, control_fd](
            const std::string& transaction_id,
            const std::string&,
            const std::string&,
            bool do_commit,
            std::optional<int64_t> commit_timestamp_ns) {
            if (do_commit && commit_timestamp_ns != 123456789) {
                return false;
            }
            if (stage == "after_decision") {
                notifyAndWait(control_fd, 'D');
            }
            if (stage == "during_commit" || stage == "after_ack" ||
                stage == "normal") {
                appendParticipantRecord(
                    participant_wal, transaction_id,
                    do_commit ? themis::sharding::WALEntryType::COMMIT_TX
                              : themis::sharding::WALEntryType::ABORT_TX);
            }
            if (stage == "during_commit") {
                notifyAndWait(control_fd, 'C');
            }
            return true;
        };

    const auto coordinator_id = stage == "after_decision"
        ? "coordinator-process"
        : "process-crash-coordinator";
    DistributedTransactionManager coordinator(coordinator_id, config);
    Participant participant;
    participant.node_id = "participant-1";
    participant.endpoint = "process://participant-1";
    participant.affected_keys = {"record-1"};
    const auto transaction_id = coordinator.beginDistributed({participant});

    if (stage == "before_prepare") {
        notifyAndWait(control_fd, 'B');
    }

    const auto prepared = coordinator.prepareDistributed(transaction_id);
    if (!prepared.ok) {
        return 2;
    }
    if (stage == "before_prepare") {
        return 3;
    }
    if (stage == "after_prepare") {
        notifyAndWait(control_fd, 'P');
    }

    const auto committed = coordinator.commitDistributed(transaction_id);
    if (!committed.ok) {
        return 4;
    }
    if (stage == "after_ack") {
        notifyAndWait(control_fd, 'A');
    }
    return 0;
}

int runParticipantChild(
    const std::string& stage,
    const std::string& participant_wal,
    const std::string& transaction_id,
    ProcessDescriptor control_fd
) {
    themis::sharding::TwoPhaseCommitParticipant::Config config;
    config.wal_directory = participant_wal;
    themis::sharding::EpochFencingConfig fencing_config;
    fencing_config.shard_id = "participant-process";
    fencing_config.node_id = "coordinator-process";
    config.fencing_manager =
        std::make_shared<themis::sharding::EpochFencingManager>(fencing_config);
    themis::sharding::TwoPhaseCommitParticipant participant(
        "participant-process", config,
        [](const std::string&, const nlohmann::json&) { return true; },
        [&stage, control_fd](
            const std::string& coordinator_id, const std::string&,
            const nlohmann::json&, int64_t) {
            if (coordinator_id != "coordinator-process") {
                return false;
            }
            if (stage == "during_commit") {
                notifyAndWait(control_fd, 'A');
            }
            return true;
        },
        [](const std::string&) {});
    const auto payload = makePreparePayload(config.fencing_manager);

    if (stage == "prepare") {
        if (!participant.onPrepare(transaction_id, "coordinator-process", payload)) {
            return 10;
        }
        notifyAndWait(control_fd, 'P');
        return 0;
    }

    if (stage == "before_prepare") {
        notifyAndWait(control_fd, 'B');
        return 0;
    }

    if (stage == "after_prepare") {
        if (!participant.onPrepare(transaction_id, "coordinator-process", payload)) {
            return 13;
        }
        notifyAndWait(control_fd, 'P');
        return 0;
    }

    if (stage == "recover_prepared") {
        if (participant.recoverFromWAL() != 1 ||
            participant.getTransactionState(transaction_id) !=
                themis::sharding::ParticipantTxnState::PREPARED) {
            return 18;
        }
        notifyAndWait(control_fd, 'P');
        return 0;
    }

    if (stage == "during_commit" || stage == "after_ack") {
        if (!participant.onPrepare(transaction_id, "coordinator-process", payload)) {
            return 14;
        }
        if (!participant.onCommitFromCoordinator(
                transaction_id, "coordinator-process", 123456789)) {
            return 15;
        }
        if (stage == "after_ack") {
            notifyAndWait(control_fd, 'C');
        }
        return 0;
    }

    if (stage == "recover_commit") {
        if (participant.recoverFromWAL() != 1 ||
            participant.getTransactionState(transaction_id) !=
                themis::sharding::ParticipantTxnState::PREPARED ||
            !participant.onCommitFromCoordinator(
                transaction_id, "coordinator-process", 123456789) ||
            participant.getTransactionState(transaction_id) !=
                themis::sharding::ParticipantTxnState::COMMITTED) {
            return 11;
        }
        notifyAndWait(control_fd, 'C');
        return 0;
    }

    if (stage == "verify_committed") {
        participant.recoverFromWAL();
        if (participant.getTransactionState(transaction_id) !=
            themis::sharding::ParticipantTxnState::COMMITTED) {
            return 16;
        }
        notifyAndWait(control_fd, 'V');
        return 0;
    }

    return 12;
}

int runReplicaChild(
    const std::string& stage,
    const std::string& replica_wal,
    const std::string& transaction_id,
    ProcessDescriptor control_fd
) {
    if (stage == "verify_commit" || stage == "verify_prepare" ||
        stage == "verify_empty") {
        const auto entries = readWal(replica_wal);
        const auto expected_type = stage == "verify_commit"
            ? themis::sharding::WALEntryType::COMMIT_TX
            : themis::sharding::WALEntryType::PREPARE_TX;
        const auto has_expected_entry = std::any_of(
            entries.begin(), entries.end(),
            [&transaction_id, expected_type](const auto& entry) {
                return entry.transaction_id == transaction_id &&
                       entry.type == expected_type;
            });
        const bool valid = stage == "verify_empty"
            ? std::none_of(entries.begin(), entries.end(),
                [&transaction_id](const auto& entry) {
                    return entry.transaction_id == transaction_id;
                })
            : has_expected_entry;
        if (!valid) {
            return 17;
        }
        notifyAndWait(control_fd, 'V');
        return 0;
    }

    if (stage == "before_prepare") {
        notifyAndWait(control_fd, 'B');
        return 0;
    }

    const auto type = stage == "after_prepare"
        ? themis::sharding::WALEntryType::PREPARE_TX
        : themis::sharding::WALEntryType::COMMIT_TX;
    appendParticipantRecord(replica_wal, transaction_id, type);
    const char marker = stage == "after_prepare" ? 'P'
        : stage == "after_decision" ? 'D'
        : stage == "during_commit" ? 'C' : 'A';
    notifyAndWait(control_fd, marker);
    return 0;
}

class ChildProcessGuard {
#if defined(_WIN32)
public:
    ChildProcessGuard(HANDLE process, HANDLE read_handle)
        : process_(process), read_handle_(read_handle) {}
    ChildProcessGuard(const ChildProcessGuard&) = delete;
    ChildProcessGuard& operator=(const ChildProcessGuard&) = delete;
    ChildProcessGuard(ChildProcessGuard&& other) noexcept
        : process_(std::exchange(other.process_, static_cast<HANDLE>(nullptr))),
          read_handle_(std::exchange(other.read_handle_, static_cast<HANDLE>(nullptr))) {}

    ~ChildProcessGuard() {
        terminateAndReap();
        if (read_handle_) {
            ::CloseHandle(read_handle_);
        }
    }

    bool waitForMarker(
        char& marker,
        std::chrono::seconds timeout = std::chrono::seconds(15)
    ) const {
        const auto deadline = std::chrono::steady_clock::now() +
            timeout;
        for (;;) {
            DWORD available = 0;
            if (::PeekNamedPipe(read_handle_, nullptr, 0, nullptr, &available, nullptr) &&
                available != 0) {
                DWORD read = 0;
                return ::ReadFile(read_handle_, &marker, sizeof(marker), &read, nullptr) &&
                       read == sizeof(marker);
            }
            DWORD exit_code = STILL_ACTIVE;
            if (process_ &&
                (!::GetExitCodeProcess(process_, &exit_code) || exit_code != STILL_ACTIVE)) {
                return false;
            }
            if (std::chrono::steady_clock::now() >= deadline) {
                return false;
            }
            ::Sleep(10);
        }
    }

    std::optional<DWORD> exitCode() const {
        DWORD exit_code = STILL_ACTIVE;
        if (!process_ || !::GetExitCodeProcess(process_, &exit_code) ||
            exit_code == STILL_ACTIVE) {
            return std::nullopt;
        }
        return exit_code;
    }

    void terminateAndReap() {
        if (!process_) {
            return;
        }
        DWORD exit_code = 0;
        if (::GetExitCodeProcess(process_, &exit_code) && exit_code == STILL_ACTIVE) {
            ::TerminateProcess(process_, 0xDEADBEEF);
        }
        ::WaitForSingleObject(process_, INFINITE);
        ::CloseHandle(process_);
        process_ = nullptr;
    }

private:
    HANDLE process_ = nullptr;
    HANDLE read_handle_ = nullptr;
};

std::wstring wideFromUtf8(const std::string& value) {
    if (value.empty()) {
        return {};
    }
    const int length = ::MultiByteToWideChar(
        CP_UTF8, 0, value.data(), static_cast<int>(value.size()), nullptr, 0);
    if (length <= 0) {
        throw std::runtime_error("could not convert process argument to UTF-16");
    }
    std::wstring converted(static_cast<size_t>(length), L'\0');
    ::MultiByteToWideChar(
        CP_UTF8, 0, value.data(), static_cast<int>(value.size()),
        converted.data(), length);
    return converted;
}

std::wstring quoteCommandLineArgument(const std::string& argument) {
    const auto wide = wideFromUtf8(argument);
    if (!wide.empty() &&
        wide.find_first_of(L" \t\n\r\v\"") == std::wstring::npos) {
        return wide;
    }
    std::wstring quoted = L"\"";
    size_t slashes = 0;
    for (const wchar_t ch : wide) {
        if (ch == L'\\') {
            ++slashes;
        } else if (ch == L'"') {
            quoted.append(slashes * 2 + 1, L'\\');
            quoted.push_back(L'"');
            slashes = 0;
        } else {
            quoted.append(slashes, L'\\');
            quoted.push_back(ch);
            slashes = 0;
        }
    }
    quoted.append(slashes * 2, L'\\');
    quoted.push_back(L'"');
    return quoted;
}

ChildProcessGuard launchWindowsChild(
    std::vector<std::string> arguments,
    HANDLE control_read,
    const std::vector<HANDLE>& inherited_handles
) {
    std::wstring command_line;
    command_line += quoteCommandLineArgument(g_executable_path);
    for (const auto& argument : arguments) {
        command_line.push_back(L' ');
        command_line += quoteCommandLineArgument(argument);
    }

    SIZE_T attribute_size = 0;
    ::InitializeProcThreadAttributeList(nullptr, 1, 0, &attribute_size);
    if (::GetLastError() != ERROR_INSUFFICIENT_BUFFER) {
        throw std::runtime_error("could not size child process attributes");
    }
    std::vector<unsigned char> attribute_storage(attribute_size);
    auto* attributes =
        reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attribute_storage.data());
    if (!::InitializeProcThreadAttributeList(attributes, 1, 0, &attribute_size)) {
        throw std::runtime_error("could not initialize child process attributes");
    }
    if (!::UpdateProcThreadAttribute(
            attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
            const_cast<HANDLE*>(inherited_handles.data()),
            inherited_handles.size() * sizeof(HANDLE), nullptr, nullptr)) {
        ::DeleteProcThreadAttributeList(attributes);
        throw std::runtime_error("could not configure inherited child handles");
    }

    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.lpAttributeList = attributes;
    PROCESS_INFORMATION process{};
    const auto executable = wideFromUtf8(g_executable_path);
    const BOOL created = ::CreateProcessW(
        executable.c_str(), command_line.data(), nullptr, nullptr, TRUE,
        EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW, nullptr, nullptr,
        &startup.StartupInfo, &process);
    const DWORD error = created ? 0 : ::GetLastError();
    ::DeleteProcThreadAttributeList(attributes);
    if (!created) {
        throw std::runtime_error(
            "could not create crash-test child; error " + std::to_string(error));
    }
    ::CloseHandle(process.hThread);
    return ChildProcessGuard(process.hProcess, control_read);
}

ChildProcessGuard startPipeChild(
    std::vector<std::string> arguments,
    const std::vector<HANDLE>& additional_handles
) {
    SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
    HANDLE read_handle = nullptr;
    HANDLE write_handle = nullptr;
    if (!::CreatePipe(&read_handle, &write_handle, &security, 0)) {
        throw std::runtime_error("could not create process control pipe");
    }
    ::SetHandleInformation(read_handle, HANDLE_FLAG_INHERIT, 0);
    arguments.push_back(handleArgument(write_handle));
    auto inherited = additional_handles;
    inherited.push_back(write_handle);
    try {
        auto child = launchWindowsChild(
            std::move(arguments), read_handle, inherited);
        ::CloseHandle(write_handle);
        return child;
    } catch (...) {
        ::CloseHandle(read_handle);
        ::CloseHandle(write_handle);
        throw;
    }
}

ChildProcessGuard startCoordinatorChild(
    const std::string& stage,
    const std::string& coordinator_wal,
    const std::string& participant_wal
) {
    return startPipeChild(
        {"--dtm-crash-child", stage, coordinator_wal, participant_wal}, {});
}

ChildProcessGuard startHelperWalChild(
    const std::string& db_path,
    const std::string& wal_path
) {
    return startPipeChild(
        {"--helper-wal-crash-child", db_path, wal_path}, {});
}

ChildProcessGuard startParticipantChild(
    const std::string& stage,
    const std::string& participant_wal,
    const std::string& transaction_id = "participant-process-recovery"
) {
    return startPipeChild(
        {"--participant-crash-child", stage, participant_wal, transaction_id}, {});
}

ChildProcessGuard startReplicaChild(
    const std::string& stage,
    const std::string& replica_wal,
    const std::string& transaction_id
) {
    return startPipeChild(
        {"--replica-crash-child", stage, replica_wal, transaction_id}, {});
}
#else
public:
    ChildProcessGuard(pid_t pid, int read_fd) : pid_(pid), read_fd_(read_fd) {}
    ChildProcessGuard(const ChildProcessGuard&) = delete;
    ChildProcessGuard& operator=(const ChildProcessGuard&) = delete;
    ChildProcessGuard(ChildProcessGuard&& other) noexcept
        : pid_(std::exchange(other.pid_, -1)),
          read_fd_(std::exchange(other.read_fd_, -1)) {}

    ~ChildProcessGuard() {
        terminateAndReap();
        if (read_fd_ >= 0) {
            ::close(read_fd_);
        }
    }

    bool waitForMarker(
        char& marker,
        std::chrono::seconds timeout = std::chrono::seconds(15)
    ) const {
        pollfd descriptor{read_fd_, POLLIN, 0};
        const int timeout_ms = static_cast<int>(
            std::chrono::milliseconds(timeout).count());
        const int result = ::poll(&descriptor, 1, timeout_ms);
        return result > 0 && (descriptor.revents & POLLIN) != 0 &&
               ::read(read_fd_, &marker, sizeof(marker)) == sizeof(marker);
    }

    std::optional<int> exitCode() const {
        siginfo_t info{};
        if (::waitid(P_PID, static_cast<id_t>(pid_),
                     &info, WEXITED | WNOHANG | WNOWAIT) != 0 ||
            info.si_pid == 0 || info.si_code != CLD_EXITED) {
            return std::nullopt;
        }
        return info.si_status;
    }

    void terminateAndReap() {
        if (pid_ <= 0) {
            return;
        }
        ::kill(pid_, SIGKILL);
        int status = 0;
        while (::waitpid(pid_, &status, 0) < 0 && errno == EINTR) {
        }
        pid_ = -1;
    }

private:
    pid_t pid_ = -1;
    int read_fd_ = -1;
};

ChildProcessGuard startCoordinatorChild(
    const std::string& stage,
    const std::string& coordinator_wal,
    const std::string& participant_wal
) {
    int pipe_fds[2];
    if (::pipe(pipe_fds) != 0) {
        throw std::runtime_error("could not create process control pipe");
    }
    const int flags = ::fcntl(pipe_fds[1], F_GETFD);
    if (flags < 0 || ::fcntl(pipe_fds[1], F_SETFD, flags & ~FD_CLOEXEC) < 0) {
        ::close(pipe_fds[0]);
        ::close(pipe_fds[1]);
        throw std::runtime_error("could not preserve process control pipe");
    }

    const pid_t pid = ::fork();
    if (pid < 0) {
        ::close(pipe_fds[0]);
        ::close(pipe_fds[1]);
        throw std::runtime_error("could not fork crash-test child");
    }
    if (pid == 0) {
        ::close(pipe_fds[0]);
        const auto fd = std::to_string(pipe_fds[1]);
        char* const arguments[] = {
            const_cast<char*>(g_executable_path.c_str()),
            const_cast<char*>("--dtm-crash-child"),
            const_cast<char*>(stage.c_str()),
            const_cast<char*>(coordinator_wal.c_str()),
            const_cast<char*>(participant_wal.c_str()),
            const_cast<char*>(fd.c_str()),
            nullptr
        };
        ::execv(g_executable_path.c_str(), arguments);
        ::_exit(127);
    }

    ::close(pipe_fds[1]);
    return ChildProcessGuard(pid, pipe_fds[0]);
}

ChildProcessGuard startParticipantChild(
    const std::string& stage,
    const std::string& participant_wal,
    const std::string& transaction_id = "participant-process-recovery"
) {
    int pipe_fds[2];
    if (::pipe(pipe_fds) != 0) {
        throw std::runtime_error("could not create participant control pipe");
    }
    const int flags = ::fcntl(pipe_fds[1], F_GETFD);
    if (flags < 0 || ::fcntl(pipe_fds[1], F_SETFD, flags & ~FD_CLOEXEC) < 0) {
        ::close(pipe_fds[0]);
        ::close(pipe_fds[1]);
        throw std::runtime_error("could not preserve participant control pipe");
    }

    const pid_t pid = ::fork();
    if (pid < 0) {
        ::close(pipe_fds[0]);
        ::close(pipe_fds[1]);
        throw std::runtime_error("could not fork participant child");
    }
    if (pid == 0) {
        ::close(pipe_fds[0]);
        const auto fd = std::to_string(pipe_fds[1]);
        char* const arguments[] = {
            const_cast<char*>(g_executable_path.c_str()),
            const_cast<char*>("--participant-crash-child"),
            const_cast<char*>(stage.c_str()),
            const_cast<char*>(participant_wal.c_str()),
            const_cast<char*>(transaction_id.c_str()),
            const_cast<char*>(fd.c_str()),
            nullptr
        };
        ::execv(g_executable_path.c_str(), arguments);
        ::_exit(127);
    }

    ::close(pipe_fds[1]);
    return ChildProcessGuard(pid, pipe_fds[0]);
}

ChildProcessGuard startReplicaChild(
    const std::string& stage,
    const std::string& replica_wal,
    const std::string& transaction_id
) {
    int pipe_fds[2];
    if (::pipe(pipe_fds) != 0) {
        throw std::runtime_error("could not create replica control pipe");
    }
    const int flags = ::fcntl(pipe_fds[1], F_GETFD);
    if (flags < 0 || ::fcntl(pipe_fds[1], F_SETFD, flags & ~FD_CLOEXEC) < 0) {
        ::close(pipe_fds[0]);
        ::close(pipe_fds[1]);
        throw std::runtime_error("could not preserve replica control pipe");
    }

    const pid_t pid = ::fork();
    if (pid < 0) {
        ::close(pipe_fds[0]);
        ::close(pipe_fds[1]);
        throw std::runtime_error("could not fork replica child");
    }
    if (pid == 0) {
        ::close(pipe_fds[0]);
        const auto fd = std::to_string(pipe_fds[1]);
        char* const arguments[] = {
            const_cast<char*>(g_executable_path.c_str()),
            const_cast<char*>("--replica-crash-child"),
            const_cast<char*>(stage.c_str()),
            const_cast<char*>(replica_wal.c_str()),
            const_cast<char*>(transaction_id.c_str()),
            const_cast<char*>(fd.c_str()),
            nullptr
        };
        ::execv(g_executable_path.c_str(), arguments);
        ::_exit(127);
    }

    ::close(pipe_fds[1]);
    return ChildProcessGuard(pid, pipe_fds[0]);
}

ChildProcessGuard startHelperWalChild(
    const std::string& db_path,
    const std::string& wal_path
) {
    int pipe_fds[2];
    if (::pipe(pipe_fds) != 0) {
        throw std::runtime_error("could not create helper-WAL control pipe");
    }
    const int flags = ::fcntl(pipe_fds[1], F_GETFD);
    if (flags < 0 || ::fcntl(pipe_fds[1], F_SETFD, flags & ~FD_CLOEXEC) < 0) {
        ::close(pipe_fds[0]);
        ::close(pipe_fds[1]);
        throw std::runtime_error("could not preserve helper-WAL control pipe");
    }

    const pid_t pid = ::fork();
    if (pid < 0) {
        ::close(pipe_fds[0]);
        ::close(pipe_fds[1]);
        throw std::runtime_error("could not fork helper-WAL crash child");
    }
    if (pid == 0) {
        ::close(pipe_fds[0]);
        const auto fd = std::to_string(pipe_fds[1]);
        char* const arguments[] = {
            const_cast<char*>(g_executable_path.c_str()),
            const_cast<char*>("--helper-wal-crash-child"),
            const_cast<char*>(db_path.c_str()),
            const_cast<char*>(wal_path.c_str()),
            const_cast<char*>(fd.c_str()),
            nullptr
        };
        ::execv(g_executable_path.c_str(), arguments);
        ::_exit(127);
    }

    ::close(pipe_fds[1]);
    return ChildProcessGuard(pid, pipe_fds[0]);
}
#endif

// DIS-06 test-only transport: these pipes cross exec'd process boundaries but
// do not exercise ShardRPC gRPC/mTLS, network partitions, Raft, or replication.
// Only the RequestHandler boundary is proxied; production coordinator,
// participant, WAL, LockManager and RocksDB execute without transport substitutes
// in production code. The older DTM/replica cases above remain WAL-only evidence.
class ProcessPipe {
public:
    ProcessPipe() {
#if defined(_WIN32)
        SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
        if (!::CreatePipe(&reader_, &writer_, &security, 0)) {
            throw std::runtime_error("could not create canonical 2PC pipe");
        }
#else
        if (::pipe(fds_) != 0) {
            throw std::runtime_error("could not create canonical 2PC pipe");
        }
        for (const int fd : fds_) {
            if (::fcntl(fd, F_SETFD, FD_CLOEXEC) < 0) {
                closeRead();
                closeWrite();
                throw std::runtime_error("could not protect canonical 2PC pipe");
            }
        }
#endif
    }
    ~ProcessPipe() { closeRead(); closeWrite(); }
    ProcessPipe(const ProcessPipe&) = delete;
    ProcessPipe& operator=(const ProcessPipe&) = delete;
    ProcessDescriptor reader() const {
#if defined(_WIN32)
        return reader_;
#else
        return fds_[0];
#endif
    }
    ProcessDescriptor writer() const {
#if defined(_WIN32)
        return writer_;
#else
        return fds_[1];
#endif
    }
    void closeRead() {
#if defined(_WIN32)
        closeDescriptor(reader_);
#else
        closeDescriptor(fds_[0]);
#endif
    }
    void closeWrite() {
#if defined(_WIN32)
        closeDescriptor(writer_);
#else
        closeDescriptor(fds_[1]);
#endif
    }

private:
#if !defined(_WIN32)
    static void closeDescriptor(int& fd) {
        if (fd >= 0) {
            ::close(fd);
            fd = -1;
        }
    }
#else
    static void closeDescriptor(HANDLE& handle) {
        if (handle) {
            ::CloseHandle(handle);
            handle = nullptr;
        }
    }
    HANDLE reader_ = nullptr;
    HANDLE writer_ = nullptr;
#endif
#if !defined(_WIN32)
    int fds_[2]{-1, -1};
#endif
};

void writePacket(ProcessDescriptor fd, const nlohmann::json& packet) {
    const auto bytes = packet.dump() + "\n";
    size_t written = 0;
    while (written < bytes.size()) {
        const auto remaining = static_cast<size_t>(bytes.size() - written);
#if defined(_WIN32)
        DWORD count = 0;
        if (!::WriteFile(
                fd, bytes.data() + written, static_cast<DWORD>(remaining),
                &count, nullptr) || count == 0) {
            throw std::runtime_error("canonical 2PC pipe write failed");
        }
#else
        const auto count = ::write(fd, bytes.data() + written, remaining);
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            throw std::runtime_error("canonical 2PC pipe write failed");
        }
#endif
        written += static_cast<size_t>(count);
    }
}

nlohmann::json readPacket(
    ProcessDescriptor fd,
    std::optional<std::chrono::milliseconds> timeout =
        std::chrono::seconds(30)
) {
    std::string bytes;
    const auto deadline = timeout
        ? std::optional{std::chrono::steady_clock::now() + *timeout}
        : std::nullopt;
    while (bytes.size() < 1024 * 1024) {
        if (deadline && std::chrono::steady_clock::now() >= *deadline) {
            throw std::runtime_error("canonical 2PC pipe response timed out");
        }
#if defined(_WIN32)
        DWORD available = 0;
        if (!::PeekNamedPipe(fd, nullptr, 0, nullptr, &available, nullptr)) {
            throw std::runtime_error("canonical 2PC pipe closed");
        }
        if (available == 0) {
            ::Sleep(10);
            continue;
        }
        char byte = '\0';
        DWORD read = 0;
        if (!::ReadFile(fd, &byte, 1, &read, nullptr) || read != 1) {
            throw std::runtime_error("canonical 2PC pipe read failed");
        }
#else
        pollfd descriptor{fd, POLLIN, 0};
        int timeout_ms = -1;
        if (deadline) {
            timeout_ms = static_cast<int>(std::max<int64_t>(
                0, std::chrono::duration_cast<std::chrono::milliseconds>(
                    *deadline - std::chrono::steady_clock::now()).count()));
        }
        const auto ready = ::poll(&descriptor, 1, timeout_ms);
        if (ready < 0 && errno == EINTR) {
            continue;
        }
        char byte = '\0';
        if (ready <= 0 || ::read(fd, &byte, 1) != 1) {
            throw std::runtime_error("canonical 2PC pipe closed or timed out");
        }
#endif
        if (byte == '\n') {
            return nlohmann::json::parse(bytes);
        }
        bytes.push_back(byte);
    }
    throw std::runtime_error("canonical 2PC pipe packet exceeds limit");
}

ChildProcessGuard startCanonicalChild(
    std::vector<std::string> arguments,
    const std::vector<ProcessDescriptor>& inherited_fds
) {
#if defined(_WIN32)
    ProcessPipe control;
    ::SetHandleInformation(control.reader(), HANDLE_FLAG_INHERIT, 0);
    HANDLE parent_read = nullptr;
    if (!::DuplicateHandle(
            ::GetCurrentProcess(), control.reader(), ::GetCurrentProcess(),
            &parent_read, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
        throw std::runtime_error("could not duplicate canonical child control pipe");
    }
    arguments.push_back(handleArgument(control.writer()));
    auto inherited = inherited_fds;
    inherited.push_back(control.writer());
    try {
        auto child = launchWindowsChild(arguments, parent_read, inherited);
        control.closeWrite();
        return child;
    } catch (...) {
        ::CloseHandle(parent_read);
        throw;
    }
#else
    ProcessPipe control;
    arguments.insert(arguments.begin(), g_executable_path);
    arguments.push_back(std::to_string(control.writer()));
    std::vector<char*> argv;
    for (auto& argument : arguments) {
        argv.push_back(argument.data());
    }
    argv.push_back(nullptr);
    const auto pid = ::fork();
    if (pid < 0) {
        throw std::runtime_error("could not fork canonical 2PC child");
    }
    if (pid == 0) {
        for (const int fd : inherited_fds) {
            if (::fcntl(fd, F_SETFD, 0) < 0) {
                ::_exit(126);
            }
        }
        if (::fcntl(control.writer(), F_SETFD, 0) < 0) {
            ::_exit(126);
        }
        ::execv(g_executable_path.c_str(), argv.data());
        ::_exit(127);
    }
    // Transfer the read end to the existing process-reaping guard.
    const int read_fd = ::dup(control.reader());
    if (read_fd < 0) {
        ChildProcessGuard cleanup(pid, -1);
        throw std::runtime_error("could not retain canonical child control pipe");
    }
    ::fcntl(read_fd, F_SETFD, FD_CLOEXEC);
    return ChildProcessGuard(pid, read_fd);
#endif
}

class PipeRequestHandler final : public themis::sharding::ShardRPCServer::RequestHandler {
public:
    PipeRequestHandler(ProcessDescriptor request_fd, ProcessDescriptor response_fd,
                       std::string stage = {}, ProcessDescriptor control_fd =
#if defined(_WIN32)
                           nullptr
#else
                           -1
#endif
    )
        : request_fd_(request_fd), response_fd_(response_fd),
          stage_(std::move(stage)), control_fd_(control_fd) {}

    nlohmann::json request(const nlohmann::json& message) {
        writePacket(request_fd_, message);
        return readPacket(response_fd_);
    }
    bool onPrepare(const std::string& id, const std::string& coordinator,
                   const std::string& payload) override {
        if (stage_ == "before_prepare") {
            notifyAndWait(control_fd_, 'B');
        }
        return request({{"method", "prepare"}, {"id", id},
                        {"coordinator", coordinator}, {"payload", payload}}).at("ok");
    }
    bool onCommit(const std::string&) override { return false; }
    bool onAbort(const std::string&) override { return false; }
    bool onCommitFromCoordinator(
        const std::string& id, const std::string& coordinator_id) override {
        return false;
    }
    bool onCommitFromCoordinator(
        const std::string& id,
        const std::string& coordinator_id,
        int64_t commit_timestamp_ns) override {
        return phaseTwo(
            "commit", id, coordinator_id, commit_timestamp_ns);
    }
    bool onAbortFromCoordinator(
        const std::string& id, const std::string& coordinator_id) override {
        return phaseTwo("abort", id, coordinator_id);
    }
    themis::sharding::ShardRPCServer::HealthInfo onHealthCheck() override { return {}; }

private:
    bool phaseTwo(
        const std::string& method,
        const std::string& id,
        const std::string& coordinator_id,
        std::optional<int64_t> commit_timestamp_ns = std::nullopt) {
        if (coordinator_id != "canonical-coordinator") {
            return false;
        }
        if (stage_ == "crash_decision") {
            notifyAndWait(control_fd_, 'D');
        }
        nlohmann::json message{
            {"method", method}, {"id", id}, {"coordinator", coordinator_id}};
        if (commit_timestamp_ns) {
            message["commit_timestamp_ns"] = *commit_timestamp_ns;
        }
        const bool acknowledged = request(message).at("ok");
        // The participant really receives and durably applies the decision;
        // this fault drops its reply, never fabricates a successful ACK.
        return acknowledged && stage_ != "drop_ack";
    }
    ProcessDescriptor request_fd_;
    ProcessDescriptor response_fd_;
    std::string stage_;
    ProcessDescriptor control_fd_;
};

class ParticipantProcess {
public:
    ParticipantProcess(const std::string& root, const std::string& shard)
        : startup_diagnostic_path_(
              prepareStartupDiagnosticPath(root, shard)),
          process_(startCanonicalChild(
              {"--canonical-participant", root, shard,
               handleArgument(requests_.reader()), handleArgument(replies_.writer()),
               startup_diagnostic_path_},
              {requests_.reader(), replies_.writer()})),
          handler_(requests_.writer(), replies_.reader()) {
        requests_.closeRead();
        replies_.closeWrite();
        char marker = '\0';
        if (!process_.waitForMarker(marker, std::chrono::seconds(60)) ||
            marker != 'S') {
            const auto exit_code = process_.exitCode();
            const auto diagnostic =
                readStartupDiagnostic(startup_diagnostic_path_);
            throw std::runtime_error(
                "canonical participant " + shard +
                " did not become ready within 60s; exit_code=" +
                (exit_code ? std::to_string(*exit_code) : "none/timeout") +
                (diagnostic.empty()
                    ? ""
                    : "; startup_error=" + diagnostic));
        }
    }
    PipeRequestHandler& handler() { return handler_; }
    nlohmann::json descriptor(const std::string& shard) const {
#if defined(_WIN32)
        return {{"shard", shard}, {"request", handleArgument(requests_.writer())},
                {"reply", handleArgument(replies_.reader())}};
#else
        return {{"shard", shard}, {"request", requests_.writer()},
                {"reply", replies_.reader()}};
#endif
    }
    void crash() { process_.terminateAndReap(); }

private:
    static std::string prepareStartupDiagnosticPath(
        const std::string& root,
        const std::string& shard
    ) {
        const auto path =
            std::filesystem::path(root) / (shard + "-startup-error.txt");
        std::error_code error;
        std::filesystem::remove(path, error);
        if (error) {
            throw std::runtime_error(
                "could not clear canonical participant startup diagnostic: " +
                error.message());
        }
        return path.string();
    }

    static std::string readStartupDiagnostic(const std::string& path) {
        std::ifstream input(path, std::ios::binary);
        if (!input) {
            return {};
        }
        return std::string(
            std::istreambuf_iterator<char>(input),
            std::istreambuf_iterator<char>());
    }

    ProcessPipe requests_;
    ProcessPipe replies_;
    std::string startup_diagnostic_path_;
    ChildProcessGuard process_;
    PipeRequestHandler handler_;
};

int runCanonicalParticipant(const std::string& root, const std::string& shard,
                            ProcessDescriptor request_fd, ProcessDescriptor reply_fd,
                            ProcessDescriptor control_fd,
                            const std::string& startup_diagnostic_path) {
    using namespace themis::sharding;
    rocksdb::Options options;
    options.create_if_missing = true;
    std::unique_ptr<rocksdb::DB> db;
    rocksdb::Status opened;
    const auto open_deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(5);
    do {
        opened = rocksdb::DB::Open(options, root + "/" + shard + "-db", &db);
        if (opened.ok()) {
            break;
        }
        auto message = opened.ToString();
        std::transform(message.begin(), message.end(), message.begin(),
                       [](unsigned char ch) {
                           return static_cast<char>(std::tolower(ch));
                       });
        const bool lock_still_releasing =
            message.find("lock") != std::string::npos ||
            message.find("busy") != std::string::npos;
        if (!lock_still_releasing ||
            std::chrono::steady_clock::now() >= open_deadline) {
            break;
        }
        db.reset();
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    } while (true);
    if (!opened.ok()) {
        const auto diagnostic =
            "canonical participant DB open failed for " + shard +
            ": " + opened.ToString();
        std::cerr << diagnostic << '\n';
        std::ofstream output(
            startup_diagnostic_path,
            std::ios::binary | std::ios::trunc);
        output << diagnostic;
        output.close();
        return 30;
    }
    themis::LockManager locks;
    constexpr themis::LockManager::TransactionId owner = 1;
    const std::string key = "process-key";
    TwoPhaseCommitParticipant::Config config;
    config.wal_directory = root + "/" + shard + "-wal";
    // Zero deterministically expires PREPARE without sleep-based timing.
    config.prepare_timeout = std::chrono::milliseconds(0);
    EpochFencingConfig fencing;
    fencing.shard_id = shard;
    fencing.node_id = "canonical-coordinator";
    fencing.auto_stonith = false;
    config.fencing_manager = std::make_shared<EpochFencingManager>(fencing);
    size_t apply_calls = 0;
    TwoPhaseCommitParticipant participant(
        shard, config,
        [&](const std::string&, const nlohmann::json& ops) {
            if (ops.empty() || ops.at(0).value("reject", false)) {
                return false;
            }
            return locks.acquireLock(owner, key, themis::LockType::EXCLUSIVE,
                                     std::chrono::milliseconds(0)).status ==
                   themis::LockStatus::GRANTED;
        },
        [&](const std::string& coordinator_id,
            const std::string& id, const nlohmann::json& ops, int64_t) {
            if (coordinator_id != "canonical-coordinator") {
                return false;
            }
            // Test wiring to a real durable store, not the shard server's full
            // TransactionManager/index/MVCC integration.
            ++apply_calls;
            std::string existing;
            const auto prior = db->Get(rocksdb::ReadOptions{}, "applied/" + id, &existing);
            if (prior.ok()) {
                return true;
            }
            if (!prior.IsNotFound()) {
                return false;
            }
            rocksdb::WriteBatch batch;
            batch.Put(key, ops.at(0).at("value").get<std::string>());
            batch.Put("applied/" + id, "1");
            rocksdb::WriteOptions write_options;
            write_options.sync = true;
            return db->Write(write_options, &batch).ok();
        },
        [&](const std::string&) { locks.releaseAllLocks(owner); });
    const char ready = 'S';
    bool marker_written = false;
#if defined(_WIN32)
    DWORD written = 0;
    marker_written =
        ::WriteFile(control_fd, &ready, 1, &written, nullptr) && written == 1;
#else
    marker_written = ::write(control_fd, &ready, 1) == 1;
#endif
    if (!marker_written) {
        return 31;
    }
    for (;;) {
        // Participant servers stay alive while a sequential coordinator works
        // on another shard. A bounded coordinator-side response wait remains;
        // an idle participant must not self-terminate and force a false ABORT.
        const auto message = readPacket(request_fd, std::nullopt);
        const auto method = message.at("method").get<std::string>();
        const auto id = message.at("id").get<std::string>();
        nlohmann::json response;
        if (method == "prepare") {
            response["ok"] = participant.onPrepare(
                id, message.at("coordinator"), message.at("payload"));
        } else if (method == "commit") {
            if (message.contains("commit_timestamp_ns")) {
                response["ok"] = participant.onCommitFromCoordinator(
                    id, message.value("coordinator", std::string{}),
                    message.at("commit_timestamp_ns").get<int64_t>());
            } else {
                response["ok"] = false;
            }
        } else if (method == "abort") {
            response["ok"] = participant.onAbortFromCoordinator(
                id, message.value("coordinator", std::string{}));
        } else if (method == "inspect") {
            response["timeouts_aborted"] = participant.abortTimedOutTransactions();
            response["ready"] = participant.onHealthCheck().is_healthy;
            const auto state = participant.getTransactionState(id);
            response["state"] = state ? static_cast<int>(*state) : -1;
            response["locked"] = locks.holdsLock(owner, key, themis::LockType::EXCLUSIVE);
            const auto probe = locks.acquireLock(
                2, key, themis::LockType::EXCLUSIVE, std::chrono::milliseconds(0));
            response["conflict_blocked"] = probe.status != themis::LockStatus::GRANTED;
            locks.releaseAllLocks(2);
            std::string value;
            const auto found = db->Get(rocksdb::ReadOptions{}, key, &value);
            response["value"] = found.ok() ? value : "";
            response["applied"] = db->Get(
                rocksdb::ReadOptions{}, "applied/" + id, &value).ok();
            response["apply_calls"] = apply_calls;
        } else {
            return 32;
        }
        writePacket(reply_fd, response);
    }
}

int runCanonicalCoordinator(const std::string& stage, const std::string& root,
                            bool do_commit, const nlohmann::json& endpoints,
                            ProcessDescriptor control_fd) {
    using namespace themis::sharding;
    TwoPhaseCommitCoordinator::Config config;
    config.wal_directory = root + "/canonical-coordinator-wal";
    config.commit_timestamp_provider = [](const std::string&) {
        return std::optional<int64_t>{123456789};
    };
    config.fencing_token_provider = [](const std::string& shard) -> std::optional<EpochToken> {
        EpochToken token;
        token.epoch = 1;
        token.issuer = "canonical-coordinator";
        token.shard_id = shard;
        token.issued_at = std::chrono::system_clock::now();
        return token;
    };
    TwoPhaseCommitCoordinator coordinator("canonical-coordinator", config);
    std::vector<std::unique_ptr<PipeRequestHandler>> proxies;
    for (const auto& endpoint : endpoints) {
        if (stage == "missing_participant" && endpoint.at("shard") == "b") {
            continue;
        }
#if defined(_WIN32)
        const auto request = parseHandleArgument(
            endpoint.at("request").get<std::string>().c_str());
        const auto reply = parseHandleArgument(
            endpoint.at("reply").get<std::string>().c_str());
#else
        const auto request = endpoint.at("request").get<ProcessDescriptor>();
        const auto reply = endpoint.at("reply").get<ProcessDescriptor>();
#endif
        proxies.push_back(std::make_unique<PipeRequestHandler>(
            request, reply, stage, control_fd));
        coordinator.registerParticipant(endpoint.at("shard"), proxies.back().get());
    }
    const std::string id = do_commit ? "canonical-commit" : "canonical-abort";
    if (stage == "crash_decision" || stage == "before_prepare" ||
        stage == "after_prepare") {
        const auto ops = nlohmann::json::array({
            {{"type", "put"}, {"key", "process-key"}, {"value", "durable-value"}}
        });
        auto second_ops = ops;
        second_ops[0]["reject"] = !do_commit && stage == "crash_decision";
        if (stage == "after_prepare") {
            if (!coordinator.prepare(id, {{"a", ops}, {"b", second_ops}})) {
                return 43;
            }
            notifyAndWait(control_fd, 'P');
        }
        (void)coordinator.commit(id, {{"a", ops}, {"b", second_ops}});
        return 40; // The selected crash barrier must stop the process.
    }
    if (coordinator.isReady()) {
        return 44; // Startup WAL must block readiness before any recovery RPC.
    }
    const auto report = GlobalTwoPhaseCommitRecoveryManager::recoverAll({&coordinator});
    const bool expect_ack = stage == "recover_ack";
    if (report.resolved != (expect_ack ? 1u : 0u) ||
        report.in_doubt_after != (expect_ack ? 0u : 1u) ||
        report.ready_for_service != expect_ack ||
        coordinator.isReady() != expect_ack ||
        coordinator.getRecoverableTransactions().empty() != expect_ack) {
        return 41;
    }
    notifyAndWait(control_fd, expect_ack ? 'R' : 'U');
    return 0;
}

ChildProcessGuard startCanonicalCoordinator(
    const std::string& stage, const std::string& root, bool do_commit,
    const ParticipantProcess& first, const ParticipantProcess& second
) {
    const auto endpoints = nlohmann::json::array({
        first.descriptor("a"), second.descriptor("b")});
    std::vector<ProcessDescriptor> fds;
    for (const auto& endpoint : endpoints) {
#if defined(_WIN32)
        fds.push_back(parseHandleArgument(
            endpoint.at("request").get<std::string>().c_str()));
        fds.push_back(parseHandleArgument(
            endpoint.at("reply").get<std::string>().c_str()));
#else
        fds.push_back(endpoint.at("request").get<ProcessDescriptor>());
        fds.push_back(endpoint.at("reply").get<ProcessDescriptor>());
#endif
    }
    return startCanonicalChild(
        {"--canonical-coordinator", stage, root, do_commit ? "commit" : "abort",
         endpoints.dump()}, fds);
}

class CrashDirectory {
public:
    explicit CrashDirectory(const std::string& scenario) : path(makeTempDirectory(scenario)) {}
    ~CrashDirectory() {
        std::error_code error;
        for (int attempt = 0; attempt < 40; ++attempt) {
            std::filesystem::remove_all(path, error);
            if (!error) {
                break;
            }
#if defined(_WIN32)
            if (error.value() != ERROR_SHARING_VIOLATION &&
                error.value() != ERROR_LOCK_VIOLATION) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
#else
            break;
#endif
        }
        if (error) {
            ADD_FAILURE() << "Could not remove crash-test directory " << path
                          << ": " << error.message();
        }
    }
    const std::string path;
};
} // namespace

TEST(TransactionProcessCrashRecovery, HelperWalReplaysLatestIdIncarnationAfterProcessKill) {
    CrashDirectory directory("local_helper_wal");
    const auto db_path = std::filesystem::path(directory.path) / "db";
    const auto wal_path = std::filesystem::path(directory.path) / "helper.wal";
    constexpr uint64_t transaction_id = 61001;

    {
        themis::RocksDBWrapper::Config config;
        config.db_path = db_path.string();
        config.enable_wal = true;
        themis::RocksDBWrapper db(config);
        ASSERT_TRUE(db.open());
        ASSERT_TRUE(db.put("process-restore", std::string("old-value")));

        // Establish an older terminal incarnation of the same ID. Recovery
        // must not subtract this COMMIT from the child's later unfinished BEGIN.
        CrashRecoveryManager prior(wal_path.string(), false);
        ASSERT_TRUE(prior.logBegin(
            transaction_id, themis::IsolationLevel::READ_COMMITTED));
        ASSERT_TRUE(prior.logOperation(
            transaction_id, "put", "process-restore",
            "stale-old-value", "stale-new-value"));
        ASSERT_TRUE(prior.logCommit(transaction_id));
    }

    auto child = startHelperWalChild(db_path.string(), wal_path.string());
    char marker = '\0';
    const auto ready = child.waitForMarker(marker);
    ASSERT_TRUE(ready) << "helper child exit code="
                       << (child.exitCode()
                               ? std::to_string(*child.exitCode())
                               : "still-running");
    ASSERT_EQ(marker, 'H');
    child.terminateAndReap();

    {
        themis::RocksDBWrapper::Config config;
        config.db_path = db_path.string();
        config.enable_wal = true;
        themis::RocksDBWrapper db(config);
        ASSERT_TRUE(db.open());

        const auto restore_before = db.get("process-restore");
        const auto delete_before = db.get("process-delete");
        ASSERT_TRUE(restore_before);
        ASSERT_TRUE(delete_before);
        ASSERT_TRUE(restore_before.value().has_value());
        ASSERT_TRUE(delete_before.value().has_value());
        EXPECT_EQ(
            std::string(
                restore_before.value()->begin(),
                restore_before.value()->end()),
            "new-value");
        EXPECT_EQ(
            std::string(
                delete_before.value()->begin(),
                delete_before.value()->end()),
            "created");

        CrashRecoveryManager recovery(wal_path.string(), false);
        ASSERT_TRUE(recovery.needsRecovery());
        EXPECT_EQ(recovery.getInFlightTransactionIds(),
                  std::vector<uint64_t>({transaction_id}));
        const auto result = recovery.recover(db);
        EXPECT_TRUE(result.success) << result.message;
        EXPECT_EQ(result.in_flight_found, 1u);
        EXPECT_EQ(result.rolled_back, 1u);
        EXPECT_EQ(result.operations_undone, 2u);
        EXPECT_EQ(result.rolled_back_ids,
                  std::vector<uint64_t>({transaction_id}));
        EXPECT_FALSE(recovery.needsRecovery());
        EXPECT_EQ(recovery.pendingTransactionCount(), 0u);

        const auto restored = db.get("process-restore");
        ASSERT_TRUE(restored);
        ASSERT_TRUE(restored.value().has_value());
        EXPECT_EQ(
            std::string(
                restored.value()->begin(),
                restored.value()->end()),
            "old-value");
        { const auto missing = db.get("process-delete"); ASSERT_TRUE(missing); EXPECT_FALSE(missing.value().has_value()); }

        size_t aborts = 0;
        size_t checkpoints = 0;
        for (const auto& entry : recovery.readAllEntries()) {
            aborts += entry.type == CrashRecoveryManager::EntryType::ABORT &&
                      entry.txn_id == transaction_id;
            checkpoints += entry.type ==
                           CrashRecoveryManager::EntryType::CHECKPOINT;
        }
        EXPECT_EQ(aborts, 1u);
        EXPECT_EQ(checkpoints, 1u);
    }

    {
        themis::RocksDBWrapper::Config config;
        config.db_path = db_path.string();
        config.enable_wal = true;
        themis::RocksDBWrapper db(config);
        ASSERT_TRUE(db.open());
        CrashRecoveryManager restarted(wal_path.string(), false);
        const auto entry_count = restarted.readAllEntries().size();
        ASSERT_FALSE(restarted.needsRecovery());
        const auto result = restarted.recover(db);
        EXPECT_TRUE(result.success);
        EXPECT_EQ(result.in_flight_found, 0u);
        EXPECT_EQ(result.rolled_back, 0u);
        EXPECT_EQ(result.operations_undone, 0u);
        EXPECT_EQ(restarted.readAllEntries().size(), entry_count);

        const auto restored = db.get("process-restore");
        ASSERT_TRUE(restored);
        ASSERT_TRUE(restored.value().has_value());
        EXPECT_EQ(
            std::string(
                restored.value()->begin(),
                restored.value()->end()),
            "old-value");
        { const auto missing = db.get("process-delete"); ASSERT_TRUE(missing); EXPECT_FALSE(missing.value().has_value()); }
    }
}

TEST(TransactionProcessCrashRecovery, HelperWalMissingIsCleanInitialState) {
    CrashDirectory directory("local_helper_wal_missing");
    const auto db_path = std::filesystem::path(directory.path) / "db";
    const auto wal_path = std::filesystem::path(directory.path) / "missing.wal";

    themis::RocksDBWrapper::Config config;
    config.db_path = db_path.string();
    config.enable_wal = true;
    themis::RocksDBWrapper db(config);
    ASSERT_TRUE(db.open());

    CrashRecoveryManager recovery(wal_path.string(), false);
    EXPECT_FALSE(recovery.needsRecovery());
    const auto result = recovery.recover(db);
    EXPECT_TRUE(result.success) << result.message;
    EXPECT_EQ(result.in_flight_found, 0u);
    EXPECT_EQ(recovery.pruneLog(), 0u);
    EXPECT_EQ(recovery.getMetrics().wal_prune_count, 0u);
    EXPECT_FALSE(std::filesystem::exists(wal_path));
}

TEST(TransactionProcessCrashRecovery, HelperWalRejectsUnsupportedRecordsBeforeAppend) {
    CrashDirectory directory("local_helper_wal_writer_schema");
    const auto wal_path =
        std::filesystem::path(directory.path) / "helper.wal";
    CrashRecoveryManager recovery(wal_path.string(), false);

    EXPECT_FALSE(recovery.logBegin(
        62002, static_cast<themis::IsolationLevel>(2)));
    EXPECT_FALSE(std::filesystem::exists(wal_path));
    ASSERT_TRUE(recovery.logBegin(
        62002, themis::IsolationLevel::READ_COMMITTED));
    EXPECT_FALSE(recovery.logOperation(
        62002, "update", "schema-key", std::nullopt, "new-value"));
    ASSERT_TRUE(recovery.logCommit(62002));

    EXPECT_FALSE(recovery.needsRecovery());
    const auto entries = recovery.readAllEntries();
    ASSERT_EQ(entries.size(), 2u);
    EXPECT_EQ(entries[0].type, CrashRecoveryManager::EntryType::BEGIN);
    EXPECT_EQ(entries[1].type, CrashRecoveryManager::EntryType::COMMIT);
    EXPECT_EQ(recovery.getMetrics().total_begins_logged, 1u);
    EXPECT_EQ(recovery.getMetrics().total_operations_logged, 0u);
}

TEST(TransactionProcessCrashRecovery,
     HelperWalRejectsDuplicateAndOrphanTerminalLifecycleRecords) {
    CrashDirectory directory("local_helper_wal_lifecycle");
    const auto wal_path =
        std::filesystem::path(directory.path) / "helper.wal";
    CrashRecoveryManager recovery(wal_path.string(), false);

    EXPECT_FALSE(recovery.logOperation(
        62010, "put", "orphan-key", std::nullopt, "orphan-value"));
    EXPECT_EQ(recovery.logCommitResult(62010),
              CrashRecoveryManager::PublicationResult::UncertainFailure);
    EXPECT_EQ(recovery.logAbortResult(62010),
              CrashRecoveryManager::PublicationResult::UncertainFailure);

    ASSERT_TRUE(recovery.logBegin(
        62010, themis::IsolationLevel::READ_COMMITTED));
    EXPECT_FALSE(recovery.logBegin(
        62010, themis::IsolationLevel::SERIALIZABLE));
    ASSERT_TRUE(recovery.logOperation(
        62010, "put", "active-key", std::nullopt, "active-value"));
    EXPECT_EQ(recovery.logCommitResult(62010),
              CrashRecoveryManager::PublicationResult::Published);
    EXPECT_FALSE(recovery.logAbort(62010));

    EXPECT_FALSE(recovery.logOperation(
        62010, "del", "terminal-key", "terminal-value", std::nullopt));
    EXPECT_EQ(recovery.logCommitResult(62010),
              CrashRecoveryManager::PublicationResult::Published);

    const auto entries = recovery.readAllEntries();
    ASSERT_EQ(entries.size(), 3u);
    EXPECT_EQ(entries[0].type, CrashRecoveryManager::EntryType::BEGIN);
    EXPECT_EQ(entries[1].type, CrashRecoveryManager::EntryType::OPERATION);
    EXPECT_EQ(entries[2].type, CrashRecoveryManager::EntryType::COMMIT);
}

TEST(TransactionProcessCrashRecovery,
     HelperWalPruneReplacesValidWalAndPreservesInFlightRecords) {
    CrashDirectory directory("local_helper_wal_prune_success");
    const auto wal_path =
        std::filesystem::path(directory.path) / "helper.wal";
    CrashRecoveryManager recovery(wal_path.string(), false);

    ASSERT_TRUE(recovery.logBegin(
        62003, themis::IsolationLevel::READ_COMMITTED));
    ASSERT_TRUE(recovery.logOperation(
        62003, "put", "completed-key", std::nullopt, "completed-value"));
    ASSERT_TRUE(recovery.logCommit(62003));
    ASSERT_TRUE(recovery.logBegin(
        62004, themis::IsolationLevel::READ_COMMITTED));
    ASSERT_TRUE(recovery.logOperation(
        62004, "put", "in-flight-key", "old-value", "new-value"));

    EXPECT_EQ(recovery.pruneLog(), 3u);
    EXPECT_EQ(recovery.getMetrics().wal_prune_count, 1u);
    const auto entries = recovery.readAllEntries();
    ASSERT_EQ(entries.size(), 2u);
    EXPECT_EQ(entries[0].txn_id, 62004u);
    EXPECT_EQ(entries[0].type, CrashRecoveryManager::EntryType::BEGIN);
    EXPECT_EQ(entries[1].txn_id, 62004u);
    EXPECT_EQ(entries[1].type, CrashRecoveryManager::EntryType::OPERATION);
    EXPECT_TRUE(recovery.needsRecovery());
    const auto in_flight = recovery.getInFlightTransactionIds();
    ASSERT_EQ(in_flight.size(), 1u);
    EXPECT_EQ(in_flight.front(), 62004u);
}

TEST(TransactionProcessCrashRecovery,
     HelperWalRecoversOverlappingOperationsInGlobalReverseOrder) {
    CrashDirectory directory("local_helper_wal_global_reverse");
    const auto db_path = std::filesystem::path(directory.path) / "db";
    const auto wal_path =
        std::filesystem::path(directory.path) / "helper.wal";

    themis::RocksDBWrapper::Config config;
    config.db_path = db_path.string();
    config.enable_wal = true;
    themis::RocksDBWrapper db(config);
    ASSERT_TRUE(db.open());
    ASSERT_TRUE(db.put("shared-key", std::string("final-value")));

    {
        CrashRecoveryManager writer(wal_path.string(), false);
        ASSERT_TRUE(writer.logBegin(
            62006, themis::IsolationLevel::READ_COMMITTED));
        ASSERT_TRUE(writer.logOperation(
            62006, "put", "shared-key", "base-value", "middle-value"));
        ASSERT_TRUE(writer.logBegin(
            62007, themis::IsolationLevel::READ_COMMITTED));
        ASSERT_TRUE(writer.logOperation(
            62007, "put", "shared-key", "middle-value", "final-value"));
    }

    ASSERT_TRUE(db.put("shared-key", std::string("final-value")));
    CrashRecoveryManager recovery(wal_path.string(), false);
    const auto result = recovery.recover(db);
    EXPECT_TRUE(result.success) << result.message;
    EXPECT_EQ(result.in_flight_found, 2u);
    EXPECT_EQ(result.operations_undone, 2u);
    EXPECT_EQ(result.rolled_back, 2u);

    const auto restored = db.get("shared-key");
    ASSERT_TRUE(restored);
    ASSERT_TRUE(restored.value().has_value());
    EXPECT_EQ(
        std::string(
            restored.value()->begin(),
            restored.value()->end()),
        "base-value");
}

TEST(TransactionProcessCrashRecovery,
     HelperWalPruneDropsCompletedIncarnationBeforeReusedId) {
    CrashDirectory directory("local_helper_wal_prune_reuse");
    const auto wal_path =
        std::filesystem::path(directory.path) / "helper.wal";
    CrashRecoveryManager recovery(wal_path.string(), false);

    ASSERT_TRUE(recovery.logBegin(
        62005, themis::IsolationLevel::READ_COMMITTED));
    ASSERT_TRUE(recovery.logOperation(
        62005, "put", "old-key", std::nullopt, "old-value"));
    ASSERT_TRUE(recovery.logCommit(62005));
    ASSERT_TRUE(recovery.logBegin(
        62005, themis::IsolationLevel::READ_COMMITTED));
    ASSERT_TRUE(recovery.logOperation(
        62005, "put", "new-key", "before", "after"));

    EXPECT_EQ(recovery.pruneLog(), 3u);
    const auto entries = recovery.readAllEntries();
    ASSERT_EQ(entries.size(), 2u);
    EXPECT_EQ(entries[0].txn_id, 62005u);
    EXPECT_EQ(entries[0].type, CrashRecoveryManager::EntryType::BEGIN);
    EXPECT_EQ(entries[1].txn_id, 62005u);
    EXPECT_EQ(entries[1].type, CrashRecoveryManager::EntryType::OPERATION);
}

TEST(TransactionProcessCrashRecovery,
     HelperWalExistingDirectoryAtPathFailsClosed) {
    CrashDirectory directory("local_helper_wal_non_file");
    const auto db_path = std::filesystem::path(directory.path) / "db";
    const auto wal_path =
        std::filesystem::path(directory.path) / "directory.wal";
    ASSERT_TRUE(std::filesystem::create_directory(wal_path));

    themis::RocksDBWrapper::Config config;
    config.db_path = db_path.string();
    config.enable_wal = true;
    themis::RocksDBWrapper db(config);
    ASSERT_TRUE(db.open());

    CrashRecoveryManager recovery(wal_path.string(), false);
    EXPECT_TRUE(recovery.needsRecovery());
    const auto result = recovery.recover(db);
    EXPECT_FALSE(result.success);
    EXPECT_FALSE(result.message.empty());
    EXPECT_EQ(recovery.pruneLog(), 0u);
    EXPECT_TRUE(std::filesystem::is_directory(wal_path));
}

TEST(TransactionProcessCrashRecovery,
     HelperWalCorruptionBlocksRecoveryAndPruningWithoutMutation) {
    CrashDirectory directory("local_helper_wal_corruption");
    const auto db_path = std::filesystem::path(directory.path) / "db";
    constexpr uint64_t transaction_id = 62001;

    themis::RocksDBWrapper::Config config;
    config.db_path = db_path.string();
    config.enable_wal = true;
    themis::RocksDBWrapper db(config);
    ASSERT_TRUE(db.open());
    ASSERT_TRUE(db.put("corruption-key", std::string("persisted-value")));

    const std::vector<std::pair<std::string, std::string>> corrupt_tails = {
        {"invalid-json", "{\"t\":\n"},
        {"missing-required-field",
         "{\"t\":1,\"txn\":62001,\"type\":1,\"op\":\"put\","
         "\"key\":\"Y29ycnVwdGlvbi1rZXk=\",\"had_old\":true}\n"},
        {"unterminated-valid-record",
         "{\"t\":1,\"txn\":62001,\"type\":2}"},
    };

    size_t index = 0;
    for (const auto& [name, tail] : corrupt_tails) {
        SCOPED_TRACE(name);
        const auto wal_path =
            std::filesystem::path(directory.path) /
            ("corrupt-" + std::to_string(index++) + ".wal");
        {
            CrashRecoveryManager writer(wal_path.string(), false);
            ASSERT_TRUE(writer.logBegin(
                transaction_id, themis::IsolationLevel::READ_COMMITTED));
            ASSERT_TRUE(writer.logOperation(
                transaction_id, "put", "corruption-key",
                "older-value", "persisted-value"));
        }
        {
            std::ofstream corrupt(wal_path, std::ios::binary | std::ios::app);
            ASSERT_TRUE(corrupt.is_open());
            corrupt.write(tail.data(),
                          static_cast<std::streamsize>(tail.size()));
            ASSERT_TRUE(corrupt.good());
        }

        std::ifstream input(wal_path, std::ios::binary);
        ASSERT_TRUE(input.is_open());
        const std::string original_bytes(
            (std::istreambuf_iterator<char>(input)),
            std::istreambuf_iterator<char>());

        CrashRecoveryManager recovery(wal_path.string(), false);
        EXPECT_TRUE(recovery.needsRecovery());
        const auto result = recovery.recover(db);
        EXPECT_FALSE(result.success);
        EXPECT_EQ(result.operations_undone, 0u);
        EXPECT_EQ(result.rolled_back, 0u);
        EXPECT_FALSE(result.message.empty());

        const auto persisted = db.get("corruption-key");
        ASSERT_TRUE(persisted);
        ASSERT_TRUE(persisted.value().has_value());
        EXPECT_EQ(
            std::string(
                persisted.value()->begin(),
                persisted.value()->end()),
            "persisted-value");

        EXPECT_EQ(recovery.pruneLog(), 0u);
        EXPECT_EQ(recovery.getMetrics().wal_prune_count, 0u);

        std::ifstream after(wal_path, std::ios::binary);
        ASSERT_TRUE(after.is_open());
        const std::string after_bytes(
            (std::istreambuf_iterator<char>(after)),
            std::istreambuf_iterator<char>());
        EXPECT_EQ(after_bytes, original_bytes);
        EXPECT_EQ(after_bytes.find("\"type\":3"), std::string::npos);
        EXPECT_EQ(after_bytes.find("\"type\":4"), std::string::npos);
    }
}

TEST(TransactionProcessCrashRecovery, ReportsCanonicalParticipantRocksDbStartupFailure) {
    CrashDirectory directory("canonical_startup_diagnostic");
    {
        std::ofstream invalid_db_path(
            std::filesystem::path(directory.path) / "a-db");
        ASSERT_TRUE(invalid_db_path.good());
        invalid_db_path << "not-a-directory";
    }

    std::string failure;
    try {
        ParticipantProcess participant(directory.path, "a");
    } catch (const std::exception& error) {
        failure = error.what();
    }

    ASSERT_FALSE(failure.empty());
    EXPECT_NE(failure.find("exit_code=30"), std::string::npos) << failure;
    EXPECT_NE(
        failure.find("startup_error=canonical participant DB open failed for a:"),
        std::string::npos) << failure;
}

TEST(TransactionProcessCrashRecovery, CanonicalDecisionsSurviveProcessCrashesAndLostAcknowledgements) {
    using namespace themis::sharding;
    for (const bool do_commit : {true, false}) {
        SCOPED_TRACE(do_commit ? "COMMIT" : "ABORT");
        CrashDirectory directory(do_commit ? "canonical_commit" : "canonical_abort");
        const auto& root = directory.path;
        const std::string id = do_commit ? "canonical-commit" : "canonical-abort";
        const auto coordinator_wal = root + "/canonical-coordinator-wal";
        auto first = std::make_unique<ParticipantProcess>(root, "a");
        auto second = std::make_unique<ParticipantProcess>(root, "b");
        auto coordinator = startCanonicalCoordinator(
            "crash_decision", root, do_commit, *first, *second);
        char marker = '\0';
        ASSERT_TRUE(coordinator.waitForMarker(marker));
        ASSERT_EQ(marker, 'D');
        coordinator.terminateAndReap();

        const auto assert_decision = [&](bool completed) {
            const auto entries = readWal(coordinator_wal);
            size_t commits = 0, aborts = 0, completions = 0;
            for (const auto& entry : entries) {
                if (entry.transaction_id != id) {
                    continue;
                }
                const auto phase = entry.data.value("phase", std::string{});
                commits += entry.type == WALEntryType::COMMIT_TX && phase == "decision";
                aborts += entry.type == WALEntryType::ABORT_TX && phase == "decision";
                completions += phase == "complete";
            }
            EXPECT_EQ(commits, do_commit ? 1u : 0u);
            EXPECT_EQ(aborts, do_commit ? 0u : 1u);
            EXPECT_EQ(completions, completed ? 1u : 0u);
        };
        assert_decision(false);
        const auto assert_prepared = [&] {
            const auto inspection = first->handler().request(
                {{"method", "inspect"}, {"id", id}});
            EXPECT_EQ(inspection.at("state"), static_cast<int>(ParticipantTxnState::PREPARED));
            EXPECT_TRUE(inspection.at("locked").get<bool>());
            EXPECT_TRUE(inspection.at("conflict_blocked").get<bool>());
            EXPECT_FALSE(inspection.at("ready").get<bool>());
            EXPECT_EQ(inspection.at("timeouts_aborted"), 0);
            EXPECT_FALSE(inspection.at("applied").get<bool>());
        };
        assert_prepared();
        // A genuine SIGKILL/re-exec restores PREPARE and its real lock callback.
        first->crash();
        second->crash();
        const auto prepared_entries = readWal(
            root + "/a-wal", themis::sharding::WALTypeDomain::PARTICIPANT_2PC);
        EXPECT_EQ(std::count_if(prepared_entries.begin(), prepared_entries.end(),
            [&](const auto& entry) {
                return entry.transaction_id == id && entry.type == WALEntryType::PREPARE_TX;
            }), 1);
        EXPECT_TRUE(std::none_of(prepared_entries.begin(), prepared_entries.end(),
            [&](const auto& entry) {
                return entry.transaction_id == id &&
                    (entry.type == WALEntryType::COMMIT_TX ||
                     entry.type == WALEntryType::ABORT_TX);
            }));
        first = std::make_unique<ParticipantProcess>(root, "a");
        second = std::make_unique<ParticipantProcess>(root, "b");
        assert_prepared();
        assert_decision(false); // Expiration did not replace the durable decision.

        auto unavailable = startCanonicalCoordinator(
            "missing_participant", root, do_commit, *first, *second);
        ASSERT_TRUE(unavailable.waitForMarker(marker));
        ASSERT_EQ(marker, 'U');
        unavailable.terminateAndReap();
        assert_decision(false);
        if (do_commit) {
            const auto still_prepared = second->handler().request(
                {{"method", "inspect"}, {"id", id}});
            EXPECT_EQ(still_prepared.at("state"),
                      static_cast<int>(ParticipantTxnState::PREPARED));
            EXPECT_TRUE(still_prepared.at("locked").get<bool>());
            EXPECT_TRUE(still_prepared.at("conflict_blocked").get<bool>());
            EXPECT_FALSE(still_prepared.at("ready").get<bool>());
            EXPECT_EQ(still_prepared.at("timeouts_aborted"), 0);
        }
        auto lost_ack = startCanonicalCoordinator(
            "drop_ack", root, do_commit, *first, *second);
        ASSERT_TRUE(lost_ack.waitForMarker(marker));
        ASSERT_EQ(marker, 'U');
        lost_ack.terminateAndReap();
        assert_decision(false); // Real participant apply alone is not completion.

        const auto terminal = do_commit ? ParticipantTxnState::COMMITTED
                                        : ParticipantTxnState::ABORTED;
        for (auto* participant : {first.get(), second.get()}) {
            auto state = participant->handler().request({{"method", "inspect"}, {"id", id}});
            EXPECT_EQ(state.at("state"), static_cast<int>(terminal));
            EXPECT_FALSE(state.at("locked").get<bool>());
            EXPECT_FALSE(state.at("conflict_blocked").get<bool>());
            EXPECT_TRUE(state.at("ready").get<bool>());
            EXPECT_EQ(state.at("applied").get<bool>(), do_commit);
            EXPECT_EQ(state.at("value"), do_commit ? "durable-value" : "");
            EXPECT_EQ(state.at("apply_calls"), do_commit ? 1u : 0u);
            EXPECT_TRUE(do_commit
                ? participant->handler().onCommitFromCoordinator(
                    id, "canonical-coordinator", 123456789)
                : participant->handler().onAbortFromCoordinator(
                    id, "canonical-coordinator"));
            // An opposite terminal message must neither rewrite nor undo it.
            EXPECT_FALSE(do_commit
                ? participant->handler().onAbortFromCoordinator(
                    id, "canonical-coordinator")
                : participant->handler().onCommitFromCoordinator(
                    id, "canonical-coordinator", 987654321));
            state = participant->handler().request({{"method", "inspect"}, {"id", id}});
            EXPECT_EQ(state.at("state"), static_cast<int>(terminal));
            EXPECT_EQ(state.at("apply_calls"), do_commit ? 1u : 0u);
        }

        // Restart again after apply but before a coordinator completion record.
        first->crash();
        second->crash();
        first = std::make_unique<ParticipantProcess>(root, "a");
        second = std::make_unique<ParticipantProcess>(root, "b");
        auto recovered = startCanonicalCoordinator(
            "recover_ack", root, do_commit, *first, *second);
        ASSERT_TRUE(recovered.waitForMarker(marker));
        ASSERT_EQ(marker, 'R');
        recovered.terminateAndReap();
        assert_decision(true);
        for (auto* participant : {first.get(), second.get()}) {
            const auto state = participant->handler().request(
                {{"method", "inspect"}, {"id", id}});
            EXPECT_EQ(state.at("state"), static_cast<int>(terminal));
            EXPECT_EQ(state.at("applied").get<bool>(), do_commit);
            EXPECT_EQ(state.at("apply_calls"), 0);
            EXPECT_FALSE(state.at("locked").get<bool>());
        }
    }
}

TEST(TransactionProcessCrashRecovery, CanonicalPredecisionCrashesRecoverAbortAfterParticipantRestart) {
    using namespace themis::sharding;
    for (const std::string stage : {"before_prepare", "after_prepare"}) {
        SCOPED_TRACE(stage);
        CrashDirectory directory("canonical_" + stage);
        const auto& root = directory.path;
        const std::string id = "canonical-abort";
        auto first = std::make_unique<ParticipantProcess>(root, "a");
        auto second = std::make_unique<ParticipantProcess>(root, "b");
        auto coordinator = startCanonicalCoordinator(stage, root, false, *first, *second);
        char marker = '\0';
        ASSERT_TRUE(coordinator.waitForMarker(marker));
        ASSERT_EQ(marker, stage == "before_prepare" ? 'B' : 'P');
        coordinator.terminateAndReap();
        const bool prepared = stage == "after_prepare";
        const auto assert_in_doubt = [&] {
            for (auto* participant : {first.get(), second.get()}) {
                const auto state = participant->handler().request(
                    {{"method", "inspect"}, {"id", id}});
                EXPECT_EQ(state.at("state"),
                          prepared ? static_cast<int>(ParticipantTxnState::PREPARED) : -1);
                EXPECT_EQ(state.at("locked").get<bool>(), prepared);
                EXPECT_EQ(state.at("conflict_blocked").get<bool>(), prepared);
                EXPECT_EQ(state.at("ready").get<bool>(), !prepared);
                EXPECT_EQ(state.at("timeouts_aborted"), 0);
                EXPECT_FALSE(state.at("applied").get<bool>());
            }
        };
        assert_in_doubt();
        first->crash();
        second->crash();
        first = std::make_unique<ParticipantProcess>(root, "a");
        second = std::make_unique<ParticipantProcess>(root, "b");
        assert_in_doubt();
        const auto before_recovery = readWal(root + "/canonical-coordinator-wal");
        EXPECT_TRUE(std::none_of(before_recovery.begin(), before_recovery.end(),
            [&](const auto& entry) {
                return entry.transaction_id == id &&
                    (entry.type == WALEntryType::COMMIT_TX ||
                     entry.type == WALEntryType::ABORT_TX);
            }));

        auto recovered = startCanonicalCoordinator(
            "recover_ack", root, false, *first, *second);
        ASSERT_TRUE(recovered.waitForMarker(marker));
        ASSERT_EQ(marker, 'R');
        recovered.terminateAndReap();
        for (auto* participant : {first.get(), second.get()}) {
            const auto state = participant->handler().request(
                {{"method", "inspect"}, {"id", id}});
            EXPECT_EQ(state.at("state"), static_cast<int>(ParticipantTxnState::ABORTED));
            EXPECT_FALSE(state.at("locked").get<bool>());
            EXPECT_FALSE(state.at("conflict_blocked").get<bool>());
            EXPECT_TRUE(state.at("ready").get<bool>());
            EXPECT_FALSE(state.at("applied").get<bool>());
            EXPECT_EQ(state.at("apply_calls"), 0);
        }
        const auto recovered_entries = readWal(root + "/canonical-coordinator-wal");
        size_t abort_decisions = 0, completions = 0;
        for (const auto& entry : recovered_entries) {
            if (entry.transaction_id == id) {
                EXPECT_NE(entry.type, WALEntryType::COMMIT_TX);
                abort_decisions += entry.type == WALEntryType::ABORT_TX &&
                    entry.data.value("phase", std::string{}) == "decision";
                completions += entry.data.value("phase", std::string{}) == "complete";
            }
        }
        EXPECT_EQ(abort_decisions, 1u);
        EXPECT_EQ(completions, 1u);
    }
}

TEST(TransactionProcessCrashRecovery, RecoversDecisionBoundariesAcrossCoordinatorRestart) {
    struct Scenario {
        const char* stage;
        char marker;
        bool expected_commit;
        bool expected_recovery;
    };
    const std::vector<Scenario> scenarios = {
        {"before_prepare", 'B', false, true},
        {"prepare_before_ack", 'V', false, true},
        {"after_prepare", 'P', false, true},
        {"after_decision", 'D', true, true},
        {"during_commit", 'C', true, true},
        {"after_ack", 'A', true, false}
    };

    for (const auto& scenario : scenarios) {
        SCOPED_TRACE(scenario.stage);
        CrashDirectory directory(scenario.stage);
        const auto& root = directory.path;
        const auto coordinator_wal = (std::filesystem::path(root) / "coordinator").string();
        const auto participant_wal = (std::filesystem::path(root) / "participant").string();
        std::filesystem::create_directories(coordinator_wal);
        std::filesystem::create_directories(participant_wal);

        auto child = startCoordinatorChild(
            scenario.stage, coordinator_wal, participant_wal);
        char marker = '\0';
        ASSERT_TRUE(child.waitForMarker(marker))
            << "coordinator child did not reach crash point " << scenario.stage;
        ASSERT_EQ(marker, scenario.marker);
        child.terminateAndReap();

        const auto coordinator_entries = readWal(coordinator_wal);
        ASSERT_FALSE(coordinator_entries.empty());
        const auto transaction_id = coordinator_entries.front().transaction_id;
        ASSERT_FALSE(transaction_id.empty());

        std::atomic<bool> replayed_expected_decision{false};
        DistributedTxnManagerConfig recovery_config;
        recovery_config.wal_directory = coordinator_wal;
        recovery_config.remote_phase2_dispatch =
            [&participant_wal, &replayed_expected_decision, &scenario](
                const std::string& txn_id,
                const std::string&,
                const std::string& endpoint,
                bool do_commit,
                std::optional<int64_t> commit_timestamp_ns) {
                const bool expected = do_commit == scenario.expected_commit &&
                                      endpoint == "process://participant-1" &&
                                      (!do_commit ||
                                       commit_timestamp_ns == 123456789);
                appendParticipantRecord(
                    participant_wal, txn_id,
                    do_commit ? themis::sharding::WALEntryType::COMMIT_TX
                              : themis::sharding::WALEntryType::ABORT_TX);
                replayed_expected_decision = expected;
                return expected;
            };
        recovery_config.recovery_endpoint_resolver =
            [](const std::string& node_id) -> std::optional<std::string> {
                if (node_id == "participant-1") {
                    return "process://participant-1";
                }
                return std::nullopt;
            };

        DistributedTransactionManager restarted(
            "process-crash-coordinator", recovery_config);
        const auto report =
            GlobalTwoPhaseCommitRecoveryManager::recoverAll({&restarted});
        EXPECT_EQ(report.resolved, scenario.expected_recovery ? 1u : 0u);
        EXPECT_EQ(report.in_doubt_after, 0u);
        EXPECT_TRUE(report.ready_for_service);
        EXPECT_EQ(replayed_expected_decision.load(), scenario.expected_recovery);
        EXPECT_TRUE(restarted.getRecoverableTransactions().empty());

        const auto final_participant_entries = readWal(
            participant_wal, themis::sharding::WALTypeDomain::PARTICIPANT_2PC);
        std::optional<themis::sharding::WALEntryType> final_decision;
        for (const auto& entry : final_participant_entries) {
            if (entry.transaction_id == transaction_id &&
                (entry.type == themis::sharding::WALEntryType::COMMIT_TX ||
                 entry.type == themis::sharding::WALEntryType::ABORT_TX)) {
                final_decision = entry.type;
            }
        }
        ASSERT_TRUE(final_decision.has_value());
        EXPECT_EQ(*final_decision,
                  scenario.expected_commit
                      ? themis::sharding::WALEntryType::COMMIT_TX
                      : themis::sharding::WALEntryType::ABORT_TX);
    }
}

TEST(TransactionProcessCrashRecovery, ParticipantProcessRestartRecoversPreparedTransaction) {
    CrashDirectory directory("participant_restart");
    const auto& root = directory.path;
    const auto participant_wal = (std::filesystem::path(root) / "participant").string();
    std::filesystem::create_directories(participant_wal);

    auto crashed_participant = startParticipantChild("prepare", participant_wal);
    char marker = '\0';
    ASSERT_TRUE(crashed_participant.waitForMarker(marker));
    ASSERT_EQ(marker, 'P');
    crashed_participant.terminateAndReap();

    auto restarted_participant =
        startParticipantChild("recover_commit", participant_wal);
    ASSERT_TRUE(restarted_participant.waitForMarker(marker));
    EXPECT_EQ(marker, 'C');
    restarted_participant.terminateAndReap();

    const auto entries = readWal(
        participant_wal, themis::sharding::WALTypeDomain::PARTICIPANT_2PC);
    bool saw_prepare = false;
    bool saw_commit = false;
    for (const auto& entry : entries) {
        if (entry.transaction_id != "participant-process-recovery") {
            continue;
        }
        saw_prepare = saw_prepare ||
            entry.type == themis::sharding::WALEntryType::PREPARE_TX;
        saw_commit = saw_commit ||
            entry.type == themis::sharding::WALEntryType::COMMIT_TX;
    }
    EXPECT_TRUE(saw_prepare);
    EXPECT_TRUE(saw_commit);
}

TEST(TransactionProcessCrashRecovery, ParticipantCrashMatrixRecoversDurableDecision) {
    struct Scenario {
        const char* stage;
        char marker;
        bool has_prepare;
    };
    const std::vector<Scenario> scenarios = {
        {"before_prepare", 'B', false},
        {"after_prepare", 'P', true},
        {"during_commit", 'A', true},
        {"after_ack", 'C', true}
    };

    for (const auto& scenario : scenarios) {
        SCOPED_TRACE(scenario.stage);
        CrashDirectory directory(scenario.stage);
        const auto& root = directory.path;
        const auto participant_wal = (std::filesystem::path(root) / "participant").string();
        std::filesystem::create_directories(participant_wal);
        const auto transaction_id = std::string("participant-matrix-") + scenario.stage;

        auto crashed_participant =
            startParticipantChild(scenario.stage, participant_wal, transaction_id);
        char marker = '\0';
        ASSERT_TRUE(crashed_participant.waitForMarker(marker));
        ASSERT_EQ(marker, scenario.marker);
        crashed_participant.terminateAndReap();

        const auto entries_before_recovery = readWal(
            participant_wal, themis::sharding::WALTypeDomain::PARTICIPANT_2PC);
        if (!scenario.has_prepare) {
            EXPECT_TRUE(entries_before_recovery.empty());
            continue;
        }

        const bool decision_already_durable = std::string(scenario.stage) == "after_ack";
        auto recovered_participant = startParticipantChild(
            decision_already_durable ? "verify_committed" : "recover_commit",
            participant_wal, transaction_id);
        ASSERT_TRUE(recovered_participant.waitForMarker(marker));
        EXPECT_EQ(marker, decision_already_durable ? 'V' : 'C');
        recovered_participant.terminateAndReap();

        const auto entries_after_recovery = readWal(
            participant_wal, themis::sharding::WALTypeDomain::PARTICIPANT_2PC);
        EXPECT_TRUE(std::any_of(
            entries_after_recovery.begin(), entries_after_recovery.end(),
            [&transaction_id](const auto& entry) {
                return entry.transaction_id == transaction_id &&
                       entry.type == themis::sharding::WALEntryType::COMMIT_TX;
            }));
    }
}

TEST(TransactionProcessCrashRecovery,
     CombinedCrashReplaysTheSameDurableDecisionTimestamp) {
    CrashDirectory directory("combined_crash_matrix");
    const auto& root = directory.path;
    const auto coordinator_wal = (std::filesystem::path(root) / "coordinator").string();
    const auto participant_wal = (std::filesystem::path(root) / "participant").string();
    const auto replica_wal = (std::filesystem::path(root) / "replica").string();
    std::filesystem::create_directories(coordinator_wal);
    std::filesystem::create_directories(participant_wal);
    std::filesystem::create_directories(replica_wal);

    auto crashed_coordinator =
        startCoordinatorChild("after_decision", coordinator_wal, participant_wal);
    char marker = '\0';
    ASSERT_TRUE(crashed_coordinator.waitForMarker(marker));
    ASSERT_EQ(marker, 'D');
    crashed_coordinator.terminateAndReap();

    const auto coordinator_entries = readWal(coordinator_wal);
    ASSERT_FALSE(coordinator_entries.empty());
    const auto transaction_id = coordinator_entries.front().transaction_id;
    ASSERT_FALSE(transaction_id.empty());

    auto crashed_participant =
        startParticipantChild("after_prepare", participant_wal, transaction_id);
    ASSERT_TRUE(crashed_participant.waitForMarker(marker));
    ASSERT_EQ(marker, 'P');
    crashed_participant.terminateAndReap();

    auto recovered_prepared_participant =
        startParticipantChild("recover_prepared", participant_wal, transaction_id);
    ASSERT_TRUE(recovered_prepared_participant.waitForMarker(marker));
    ASSERT_EQ(marker, 'P');
    recovered_prepared_participant.terminateAndReap();

    {
        themis::sharding::TwoPhaseCommitParticipant::Config participant_config;
        participant_config.wal_directory = participant_wal;
        themis::sharding::EpochFencingConfig fencing_config;
        fencing_config.shard_id = "participant-process";
        fencing_config.node_id = "coordinator-process";
        participant_config.fencing_manager =
            std::make_shared<themis::sharding::EpochFencingManager>(fencing_config);
        themis::sharding::TwoPhaseCommitParticipant recovered_participant(
            "participant-process", participant_config,
            [](const std::string&, const nlohmann::json&) { return true; },
            [](const std::string&, const std::string&,
               const nlohmann::json&, int64_t) { return true; },
            [](const std::string&) {});
        ASSERT_EQ(recovered_participant.recoverFromWAL(), 1u);
        ASSERT_EQ(recovered_participant.getTransactionState(transaction_id),
                  themis::sharding::ParticipantTxnState::PREPARED);

        DistributedTxnManagerConfig recovery_config;
        recovery_config.wal_directory = coordinator_wal;
        recovery_config.recovery_endpoint_resolver =
            [](const std::string& node_id) -> std::optional<std::string> {
                return node_id == "participant-1"
                    ? std::optional<std::string>("process://participant-1")
                    : std::nullopt;
            };
        recovery_config.remote_phase2_dispatch =
            [&recovered_participant](const std::string& txn_id,
                                     const std::string&,
                                     const std::string& endpoint,
                                     bool do_commit,
                                     std::optional<int64_t>
                                         commit_timestamp_ns) {
                if (endpoint != "process://participant-1" || !do_commit) {
                    return false;
                }
                return commit_timestamp_ns == 123456789 &&
                       recovered_participant.onCommitFromCoordinator(
                           txn_id, "coordinator-process",
                           *commit_timestamp_ns);
            };

        DistributedTransactionManager restarted_coordinator(
            "combined-crash-coordinator", recovery_config);
        const auto recovery_report =
            GlobalTwoPhaseCommitRecoveryManager::recoverAll({&restarted_coordinator});
        ASSERT_EQ(recovery_report.resolved, 1u);
        EXPECT_EQ(recovery_report.in_doubt_after, 0u);
        EXPECT_TRUE(recovery_report.ready_for_service);
        EXPECT_EQ(recovered_participant.getTransactionState(transaction_id),
                  themis::sharding::ParticipantTxnState::COMMITTED);
    }

    auto crashed_replica =
        startReplicaChild("during_commit", replica_wal, transaction_id);
    ASSERT_TRUE(crashed_replica.waitForMarker(marker));
    ASSERT_EQ(marker, 'C');
    crashed_replica.terminateAndReap();

    auto restarted_participant =
        startParticipantChild("verify_committed", participant_wal, transaction_id);
    ASSERT_TRUE(restarted_participant.waitForMarker(marker));
    EXPECT_EQ(marker, 'V');
    restarted_participant.terminateAndReap();

    auto restarted_replica =
        startReplicaChild("verify_commit", replica_wal, transaction_id);
    ASSERT_TRUE(restarted_replica.waitForMarker(marker));
    EXPECT_EQ(marker, 'V');
    restarted_replica.terminateAndReap();
}

TEST(TransactionProcessCrashRecovery, ReplicaProcessCrashMatrixRecoversCommittedDecision) {
    struct Scenario {
        const char* stage;
        char marker;
        bool expected_prepare;
        bool expected_commit;
    };
    const std::vector<Scenario> scenarios = {
        {"before_prepare", 'B', false, false},
        {"after_prepare", 'P', true, false},
        {"after_decision", 'D', false, true},
        {"during_commit", 'C', false, true},
        {"after_ack", 'A', false, true}
    };

    for (const auto& scenario : scenarios) {
        SCOPED_TRACE(scenario.stage);
        CrashDirectory directory(scenario.stage);
        const auto& root = directory.path;
        const auto replica_wal = (std::filesystem::path(root) / "replica").string();
        std::filesystem::create_directories(replica_wal);
        const auto transaction_id = std::string("replica-matrix-") + scenario.stage;

        auto crashed_replica =
            startReplicaChild(scenario.stage, replica_wal, transaction_id);
        char marker = '\0';
        ASSERT_TRUE(crashed_replica.waitForMarker(marker));
        ASSERT_EQ(marker, scenario.marker);
        crashed_replica.terminateAndReap();

        const auto entries = readWal(replica_wal);
        const auto has_type = [&entries, &transaction_id](
            themis::sharding::WALEntryType type) {
            return std::any_of(
                entries.begin(), entries.end(),
                [&transaction_id, type](const auto& entry) {
                    return entry.transaction_id == transaction_id && entry.type == type;
                });
        };
        EXPECT_EQ(has_type(themis::sharding::WALEntryType::PREPARE_TX),
                  scenario.expected_prepare);
        EXPECT_EQ(has_type(themis::sharding::WALEntryType::COMMIT_TX),
                  scenario.expected_commit);

        const auto recovery_stage = scenario.expected_commit ? "verify_commit"
            : scenario.expected_prepare ? "verify_prepare" : "verify_empty";
        auto recovered_replica =
            startReplicaChild(recovery_stage, replica_wal, transaction_id);
        ASSERT_TRUE(recovered_replica.waitForMarker(marker));
        EXPECT_EQ(marker, 'V');
        recovered_replica.terminateAndReap();
    }
}

int main(int argc, char** argv) {
#if !defined(_WIN32)
    ::signal(SIGPIPE, SIG_IGN);
#endif
    if (argc == 5 && std::string(argv[1]) == "--helper-wal-crash-child") {
        try {
            return runHelperWalCrashChild(
                argv[2], argv[3], parseHandleArgument(argv[4]));
        } catch (const std::exception& error) {
            std::cerr << "helper WAL crash child: " << error.what() << '\n';
            return 54;
        }
    }
    if (argc == 8 && std::string(argv[1]) == "--canonical-participant") {
        try {
            return runCanonicalParticipant(
                argv[2], argv[3], parseHandleArgument(argv[4]),
                parseHandleArgument(argv[5]), parseHandleArgument(argv[7]),
                argv[6]);
        } catch (const std::exception& error) {
            std::cerr << "canonical participant: " << error.what() << '\n';
            return 33;
        }
    }
    if (argc == 7 && std::string(argv[1]) == "--canonical-coordinator") {
        try {
            return runCanonicalCoordinator(
                argv[2], argv[3], std::string(argv[4]) == "commit",
                nlohmann::json::parse(argv[5]), parseHandleArgument(argv[6]));
        } catch (const std::exception& error) {
            std::cerr << "canonical coordinator: " << error.what() << '\n';
            return 42;
        }
    }
    if (argc == 6 && std::string(argv[1]) == "--dtm-crash-child") {
        try {
            return runCoordinatorChild(
                argv[2], argv[3], argv[4], parseHandleArgument(argv[5]));
        } catch (...) {
            return 5;
        }
    }
    if (argc == 6 && std::string(argv[1]) == "--participant-crash-child") {
        try {
            return runParticipantChild(
                argv[2], argv[3], argv[4], parseHandleArgument(argv[5]));
        } catch (...) {
            return 6;
        }
    }
    if (argc == 6 && std::string(argv[1]) == "--replica-crash-child") {
        try {
            return runReplicaChild(
                argv[2], argv[3], argv[4], parseHandleArgument(argv[5]));
        } catch (...) {
            return 7;
        }
    }
    g_executable_path = std::filesystem::absolute(argv[0]).string();
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
