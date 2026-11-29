#include "storage/rocksdb_wrapper.h"

#include <rocksdb/env.h>
#include <rocksdb/options.h>
#include <rocksdb/utilities/transaction_db.h>

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>

#if !defined(_WIN32)
#include <cerrno>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#else
#include <windows.h>
#endif

namespace {

class LockObservingEnv final : public rocksdb::EnvWrapper {
public:
    explicit LockObservingEnv(const std::filesystem::path& db_path)
        : EnvWrapper(rocksdb::Env::Default()),
          lock_path_((db_path / "LOCK").lexically_normal()) {}

    rocksdb::Status LockFile(const std::string& filename,
                             rocksdb::FileLock** lock) override {
        const auto status = target()->LockFile(filename, lock);
        if (std::filesystem::path(filename).lexically_normal() == lock_path_) {
            attempted_ = true;
            lock_status_ = status;
        }
        return status;
    }

    bool rejectedOpenAtLock(const rocksdb::Status& open_status) const {
        return attempted_ && !lock_status_.ok() && !open_status.ok() &&
               open_status.ToString().find(lock_status_.ToString()) != std::string::npos;
    }

private:
    std::filesystem::path lock_path_;
    bool attempted_ = false;
    rocksdb::Status lock_status_;
};

// Independently require an OS-reported conflict on the actual RocksDB LOCK
// file. Access errors, missing paths, and other open failures are not locks.
bool hasConflictingOsLock(const std::filesystem::path& lock_path) {
#if defined(_WIN32)
    const auto handle = CreateFileW(lock_path.c_str(), GENERIC_READ | GENERIC_WRITE,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        return GetLastError() == ERROR_SHARING_VIOLATION;
    }
    OVERLAPPED overlapped{};
    const bool acquired = LockFileEx(handle, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY,
                                     0, MAXDWORD, MAXDWORD, &overlapped) != 0;
    const auto error = acquired ? ERROR_SUCCESS : GetLastError();
    if (acquired) UnlockFileEx(handle, 0, MAXDWORD, MAXDWORD, &overlapped);
    CloseHandle(handle);
    return !acquired && error == ERROR_LOCK_VIOLATION;
#else
    const int fd = open(lock_path.c_str(), O_RDWR);
    if (fd < 0) return false;
    struct flock lock{};
    lock.l_type = F_WRLCK;
    lock.l_whence = SEEK_SET;
    const int result = fcntl(fd, F_SETLK, &lock);
    const int error = errno;
    close(fd);
    return result == -1 && (error == EACCES || error == EAGAIN);
#endif
}

std::unique_ptr<themis::RocksDBWrapper> openDatabase(const std::string& path) {
    themis::RocksDBWrapper::Config config;
    config.db_path = path;
    config.enable_blobdb = false;
    auto db = std::make_unique<themis::RocksDBWrapper>(config);
    if (!db->open()) return nullptr;
    return db;
}

int childExitCode(int status) {
#if defined(_WIN32)
    return status;
#else
    if (status == -1 || !WIFEXITED(status)) return -1;
    return WEXITSTATUS(status);
#endif
}

int launchProbe(const std::string& executable, const std::string& path) {
#if defined(_WIN32)
    STARTUPINFOA startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    std::string command = "\"" + executable + "\" \"" + path + "\"";
    if (!CreateProcessA(executable.c_str(), command.data(), nullptr, nullptr,
                        FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                        &startup, &process)) {
        return -1;
    }
    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD exit_code = 1;
    GetExitCodeProcess(process.hProcess, &exit_code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return static_cast<int>(exit_code);
#else
    const std::string command = "\"" + executable + "\" \"" + path + "\"";
    return childExitCode(std::system(command.c_str()));
#endif
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 2) {
        const std::filesystem::path path(argv[1]);
        LockObservingEnv env(path);
        rocksdb::Options options;
        options.env = &env;
        options.create_if_missing = false;
        rocksdb::TransactionDB* raw_db = nullptr;
        const auto status = rocksdb::TransactionDB::Open(
            options, rocksdb::TransactionDBOptions{}, path.string(), &raw_db);
        std::unique_ptr<rocksdb::TransactionDB> db(raw_db);
        if (status.ok()) {
            std::cerr << "unexpectedly opened database\n";
            return 1;
        }
        if (env.rejectedOpenAtLock(status) && hasConflictingOsLock(path / "LOCK")) {
            std::cerr << "database LOCK rejected: " << status.ToString() << '\n';
            return 0;
        }
        std::cerr << "open failed without verified database LOCK conflict: "
                  << status.ToString() << '\n';
        return 2;
    }

    // Standalone two-process verification mode: this process holds the DB
    // while a second instance of this executable attempts TransactionDB::Open.
    if (argc == 4 && std::string(argv[1]) == "--hold") {
        auto holder = openDatabase(argv[2]);
        if (!holder) return 2;
        const int child_result = launchProbe(argv[3], argv[2]);
        holder->close();
        return child_result == 0 ? 0 : 1;
    }

    return 2;
}
