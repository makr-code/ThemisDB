/**
 * @file gocryptfs_backend.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.13
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "gocryptfs_backend.hpp"
#include "timed_file_operation.hpp"
#include "pipe_guard.hpp"
#include "error_codes.hpp"
#include "command_timeout_manager.hpp"
#include <cstdlib>
#include <cstdio>
#include <array>
#include <sstream>
#include <fstream>
#include <iomanip>
#include <sys/stat.h>
#if defined(__linux__) || defined(__APPLE__)
#include <sys/wait.h>
#include <unistd.h>
#include <fcntl.h>
#endif
#include <string.h>
#include <filesystem>
#include <regex>
#include <random>
#include <set>
#include <chrono>
#include <spdlog/spdlog.h>

namespace themis {
namespace plugins {
namespace user_storage {

namespace {

// ============================================================================
// BATCH 2.1.2: Command Injection Prevention
// ============================================================================

namespace CommandArgumentValidator {

/**
 * @brief Validate Path.
 * @param[in] path Input parameter.
 * @return Return value.
 * @details Calls: empty(), error(), size(), substr(), find(), invalid_chars(), std::regex_search().
 */
inline Result<std::string> validatePath(const std::string& path) {
    if (path.empty()) {
        return Result<std::string>::error("Path cannot be empty");
    }

    // Must be absolute (/) or relative with ./ prefix
    if (path[0] != '/' && (path.size() < 2 || path.substr(0, 2) != "./")) {
        return Result<std::string>::error(
            "Path must be absolute (start with /) or relative (start with ./) to prevent shell injection"
        );
    }

    // Reject path traversal attempts
    if (path.find("..") != std::string::npos) {
        return Result<std::string>::error(
            "Path traversal (..) detected in argument; this is not allowed"
        );
    }

    // Whitelist: allow only alphanumeric, underscore, dash, dot, slash, dash
    // Reject shell metacharacters: $ ` ; & | < > ( ) * ? [ ] { } \ ! " ' space tab newline
    const std::regex invalid_chars(R"([^\w\-./])");
    if (std::regex_search(path, invalid_chars)) {
        return Result<std::string>::error(
            "Path contains invalid characters (must be alphanumeric, underscore, dash, dot, or slash only)"
        );
    }

    return Result<std::string>(path);
}

/**
 * @brief Validate Hex Key.
 * @param[in] hex_key Input parameter.
 * @return Return value.
 * @details Calls: empty(), error(), valid_hex(), std::regex_match(), size().
 */
inline Result<std::string> validateHexKey(const std::string& hex_key) {
    if (hex_key.empty()) {
        return Result<std::string>::error("Hex key cannot be empty");
    }

    // Must be valid hex: [0-9a-f]+ (lowercase only)
    const std::regex valid_hex(R"(^[0-9a-f]+$)");
    if (!std::regex_match(hex_key, valid_hex)) {
        return Result<std::string>::error(
            "Hex key contains invalid characters; must be lowercase hex [0-9a-f]+"
        );
    }

    // Reasonable size limit: 256 bytes = 512 hex chars (max for typical keys)
    if (hex_key.size() > 512) {
        return Result<std::string>::error(
            "Hex key exceeds maximum length (512 characters)"
        );
    }

    return Result<std::string>(hex_key);
}

/**
 * @brief Validate Gocryptfs Flag.
 * @param[in] flag Input parameter.
 * @return Return value.
 * @details Calls: empty(), error(), find(), end().
 */
inline Result<std::string> validateGocryptfsFlag(const std::string& flag) {
    if (flag.empty()) {
        return Result<std::string>::error("Flag cannot be empty");
    }

    // Known safe flags for gocryptfs
    static const std::set<std::string> SAFE_FLAGS = {
        "-init",
        "-version",
        "-passfile",
        "-allow-other",
        "-foreground",
        "-memprofile",
        "-cpuprofile",
        "-quiet",
        "-noprealloc",
        "-speed",
        "-plaintext-names",
        "-deterministic-names",
        "-diriv",
        "-diriiv",
        "-reverse"
    };

    if (SAFE_FLAGS.find(flag) == SAFE_FLAGS.end()) {
        return Result<std::string>::error(
            "Unsupported or unsafe gocryptfs flag: " + flag
        );
    }

    return Result<std::string>(flag);
}

} // namespace CommandArgumentValidator

/**
 * @brief Secure Zero.
 * @param[in,out] ptr Input/output parameter.
 * @param[in] len Input parameter.
 * @details Implements secureZero without additional internal calls.
 */
inline void secureZero(void* ptr, size_t len) {
    volatile unsigned char* p = static_cast<volatile unsigned char*>(ptr);
    while (len--) {
        *p++ = 0;
    }
}

/**
 * @brief Generate Correlation Id.
 * @return Return value.
 * @details Calls: gen(), rd(), dis(), str().
 */
inline std::string generateCorrelationId() {
    static std::random_device rd;
    static std::mt19937 gen(rd());
    static std::uniform_int_distribution<> dis(0, 15);
    
    std::stringstream ss = {};
    ss << std::hex;
    for (int i = 0; i < 8; ++i) {
      ss << dis(gen);
    }
    ss << "-";
    for (int i = 0; i < 4; ++i) {
      ss << dis(gen);
    }
    ss << "-";
    for (int i = 0; i < 4; ++i) {
      ss << dis(gen);
    }
    ss << "-";
    for (int i = 0; i < 4; ++i) {
      ss << dis(gen);
    }
    ss << "-";
    for (int i = 0; i < 12; ++i) {
      ss << dis(gen);
    }
    
    return ss.str();
}
}

struct GocryptfsBackend::Impl {
    std::string gocryptfs_binary = {};
    bool initialized = {};
    KeyDerivationService* kdf_service;  // not owned; may be nullptr

    Impl() : gocryptfs_binary("gocryptfs"), initialized(false), kdf_service(nullptr) {}
};

GocryptfsBackend::GocryptfsBackend()
    : impl_(std::make_unique<Impl>()) {
}

GocryptfsBackend::GocryptfsBackend(KeyDerivationService* kdf_service)
    : impl_(std::make_unique<Impl>()) {
    impl_->kdf_service = kdf_service;
}

GocryptfsBackend::~GocryptfsBackend() = default;

/**
 * @brief Initialize.
 * @param[in] config_json Input parameter.
 * @return Return value.
 * @details Implements initialize without additional internal calls.
 */
Result<void> GocryptfsBackend::initialize(const std::string& config_json) {
    // For now, simple initialization
    // Could parse config_json to customize gocryptfs_binary path
    impl_->initialized = true;
    return Result<void>();
}

/**
 * @brief Check Availability.
 * @return Return value.
 * @details Calls: executeCommandSafe(), isError(), emitDiagnosticEvent(), error(), stat(), modules(), is_open(), std::getline().
 */
Result<void> GocryptfsBackend::checkAvailability() {
    // Check if gocryptfs is available in PATH
    auto result = executeCommandSafe({"which", "gocryptfs"});
    if (result.isError()) {
        DiagnosticEvent event;
        event.type = DiagnosticEvent::Type::ERROR_DETECTED;
        event.component = "gocryptfs_backend";
        event.error_code = ErrorCode::BACKEND_NOT_AVAILABLE;
        event.message = "gocryptfs binary not found in PATH";
        event.remediation = "Install gocryptfs: apt-get install gocryptfs (Ubuntu/Debian) or brew install gocryptfs (macOS)";
        emitDiagnosticEvent(event);
        
        return Result<void>::error(
            "gocryptfs not found in PATH. Please install: apt-get install gocryptfs"
        );
    }
    
    // Check FUSE availability
#ifdef __linux__
    struct stat st;
    if (stat("/dev/fuse", &st) != 0) {
        DiagnosticEvent event;
        event.type = DiagnosticEvent::Type::ERROR_DETECTED;
        event.component = "gocryptfs_backend";
        event.error_code = ErrorCode::FUSE_NOT_AVAILABLE;
        event.message = "/dev/fuse not found or not accessible";
        event.system_errno_val = errno;
        event.remediation = "Load FUSE kernel module: sudo modprobe fuse";
        emitDiagnosticEvent(event);
        
        return Result<void>::error(
            "FUSE not available. Please load fuse kernel module or install fuse"
        );
    }
    
    // Verify FUSE module is loaded
    std::ifstream modules("/proc/modules");
    if (modules.is_open()) {
        std::string line = {};
        bool fuse_found = false;
        while (std::getline(modules, line)) {
            if (line.find("fuse ") == 0) {
                fuse_found = true;
                break;
            }
        }
        if (!fuse_found) {
            auto logger = spdlog::get("user_storage_encrypted");
            if (logger) {
                logger->warn("FUSE module not in /proc/modules, but /dev/fuse exists. FUSE may be built-in.");
            }
        }
    }
#elif defined(__APPLE__)
    // On macOS, check for macFUSE or osxfuse
    auto osxfuse_check = executeCommandSafe({"pkgutil", "--pkg-info", "com.github.osxfuse.pkg.core"});
    if (osxfuse_check.isError()) {
        auto logger = spdlog::get("user_storage_encrypted");
        if (logger) {
            logger->warn("macFUSE/osxfuse not detected. Install via: https://osxfuse.github.io/");
        }
    }
#endif
    
    return Result<void>();
}

std::string GocryptfsBackend::getBackendVersion() const {
    auto result = const_cast<GocryptfsBackend*>(this)->executeCommandSafe(
        {"gocryptfs", "-version"}
    );
    if (result.isSuccess()) {
        return result.value();
    }
    return "unknown";
}

/**
 * @brief Create Container.
 * @param[in] encrypted_dir Input parameter.
 * @param[in] mount_point Input parameter.
 * @param[in] key_material Input parameter.
 * @return Return value.
 * @details Calls: CommandArgumentValidator::validatePath(), isError(), error(), directoryExists(), value(), createDirectory(), resolveKey(), executeCommandWithStdin().
 */
Result<void> GocryptfsBackend::createContainer(
    const std::string& encrypted_dir,
    const std::string& mount_point,
    const std::vector<uint8_t>& key_material
) {
    // BATCH 2.1.2: Command Injection Prevention - Validate paths early
    auto validated_encrypted = CommandArgumentValidator::validatePath(encrypted_dir);
    if (validated_encrypted.isError()) {
        return Result<void>::error(
            "Invalid encrypted_dir argument: " + validated_encrypted.error()
        );
    }
    
    auto validated_mount = CommandArgumentValidator::validatePath(mount_point);
    if (validated_mount.isError()) {
        return Result<void>::error(
            "Invalid mount_point argument: " + validated_mount.error()
        );
    }
    
    // Create directories if they don't exist
    if (!directoryExists(validated_encrypted.value())) {
        if (!createDirectory(validated_encrypted.value())) {
            return Result<void>::error("Failed to create encrypted directory: " + validated_encrypted.value());
        }
    }
    
    if (!directoryExists(validated_mount.value())) {
        if (!createDirectory(validated_mount.value())) {
            return Result<void>::error("Failed to create mount point: " + validated_mount.value());
        }
    }

    // Resolve key: derive via Argon2id when KDF is configured; also writes
    // the per-container salt file on first use.
    auto key_result = resolveKey(validated_encrypted.value(), key_material, /*create_salt=*/true);
    if (key_result.isError()) {
        return Result<void>::error(key_result.error());
    }
    const std::vector<uint8_t>& effective_key = key_result.value();

    // Initialize gocryptfs container via stdin key delivery.
    std::vector<std::string> args = {
        impl_->gocryptfs_binary,
        "-init",
        "-passfile", "/dev/stdin",
        validated_encrypted.value()
    };

    auto result = executeCommandWithStdin(args, effective_key);
    if (result.isError()) {
        return Result<void>::error("Failed to initialize gocryptfs container: " + result.error());
    }

    return Result<void>();
}

/**
 * @brief Mount Container.
 * @param[in] encrypted_dir Input parameter.
 * @param[in] mount_point Input parameter.
 * @param[in] key_material Input parameter.
 * @return Return value.
 * @details Calls: CommandArgumentValidator::validatePath(), isError(), error(), isMounted(), value(), resolveKey(), executeCommandWithStdin().
 */
Result<void> GocryptfsBackend::mountContainer(
    const std::string& encrypted_dir,
    const std::string& mount_point,
    const std::vector<uint8_t>& key_material
) {
    // BATCH 2.1.2: Command Injection Prevention - Validate paths early
    auto validated_encrypted = CommandArgumentValidator::validatePath(encrypted_dir);
    if (validated_encrypted.isError()) {
        return Result<void>::error(
            "Invalid encrypted_dir argument: " + validated_encrypted.error()
        );
    }
    
    auto validated_mount = CommandArgumentValidator::validatePath(mount_point);
    if (validated_mount.isError()) {
        return Result<void>::error(
            "Invalid mount_point argument: " + validated_mount.error()
        );
    }
    
    // Check if already mounted
    if (isMounted(validated_mount.value())) {
        return Result<void>(); // Already mounted is success
    }

    // Resolve key: derive via Argon2id when KDF is configured; reads the
    // existing per-container salt file.
    auto key_result = resolveKey(validated_encrypted.value(), key_material, /*create_salt=*/false);
    if (key_result.isError()) {
        return Result<void>::error(key_result.error());
    }
    const std::vector<uint8_t>& effective_key = key_result.value();

    // Mount gocryptfs via stdin key delivery.
    std::vector<std::string> args = {
        impl_->gocryptfs_binary,
        "-passfile", "/dev/stdin",
        validated_encrypted.value(),
        validated_mount.value()
    };

    auto result = executeCommandWithStdin(args, effective_key);
    if (result.isError()) {
        std::string error = "Failed to mount gocryptfs container: " + result.error();
        if (isMounted(validated_mount.value())) {
            auto cleanup = unmountContainer(validated_mount.value());
            if (cleanup.isError()) {
                error += "; partial-mount cleanup failed: " + cleanup.error();
            }
        }
        return Result<void>::error(error);
    }

    if (!isMounted(validated_mount.value())) {
        return Result<void>::error(
            "gocryptfs command succeeded but mount state was not established");
    }

    return Result<void>();
}

/**
 * @brief Unmount Container.
 * @param[in] mount_point Input parameter.
 * @return Return value.
 * @details Calls: isMounted(), CommandArgumentValidator::validatePath(), isError(), error(), value(), executeCommandSafe().
 */
Result<void> GocryptfsBackend::unmountContainer(const std::string& mount_point) {
    if (!isMounted(mount_point)) {
        return Result<void>(); // Not mounted is success
    }
    
    // BATCH 2.1.2: Command Injection Prevention - Validate mount_point before use in execvp
    auto validated_mount = CommandArgumentValidator::validatePath(mount_point);
    if (validated_mount.isError()) {
        return Result<void>::error(
            "Invalid mount_point argument: " + validated_mount.error()
        );
    }
    
    // Unmount using safe argument passing
#ifdef __linux__
    std::vector<std::string> args = {"fusermount", "-u", validated_mount.value()};
    auto result = executeCommandSafe(args);
#else
    std::vector<std::string> args = {"umount", validated_mount.value()};
    auto result = executeCommandSafe(args);
#endif
    
    if (result.isError()) {
        return Result<void>::error("Failed to unmount container: " + result.error());
    }
    
    return Result<void>();
}

/**
 * @brief Is Mounted.
 * @param[in] mount_point Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: mounts(), std::getline(), find(), executeCommandSafe(), isSuccess(), value().
 */
bool GocryptfsBackend::isMounted(const std::string& mount_point) {
    // Check /proc/mounts (Linux) or mount output
#ifdef __linux__
    std::ifstream mounts("/proc/mounts");
    std::string line = {};
    while (std::getline(mounts, line)) {
        if (line.find(mount_point) != std::string::npos) {
            return true;
        }
    }
    return false;
#else
    // For macOS/BSD, check mount output
    auto result = executeCommandSafe({"mount"});
    if (result.isSuccess()) {
        return result.value().find(mount_point) != std::string::npos;
    }
    return false;
#endif
}

/**
 * @brief --------------------------------------------------------------------------- Stdin key delivery (Feature 1) ---------------------------------------------------------------------------
 * @param[in] write_fd Input parameter.
 * @param[in] key_material Input parameter.
 * @return Return value.
 * @details Calls: defined(), error(), reserve(), size(), std::setfill(), std::setw(), str(), data().
 */

Result<void> GocryptfsBackend::deliverKeyViaStdin(
    int write_fd,
    const std::vector<uint8_t>& key_material
) {
#if defined(_WIN32)
    (void)write_fd;
    (void)key_material;
    return Result<void>::error("gocryptfs backend is not supported on Windows");
#else
    // BATCH 2.1.3: Performance Optimization - Replace snprintf loop with single-pass encoding
    // Build hex string + newline so gocryptfs terminates the read cleanly.
    // Performance: < 1ms for typical 32-byte key (USEG-PERF-01)
    std::string hex_key = {};
    hex_key.reserve(key_material.size() * 2 + 1);
    
    // Single-pass hex encoding using stringstream (no repeated allocations)
    std::stringstream hex_stream = {};
    hex_stream << std::hex << std::setfill('0');
    for (uint8_t byte : key_material) {
        hex_stream << std::setw(2) << static_cast<int>(byte);
    }
    hex_key = hex_stream.str();
    hex_key += '\n';

    const char* ptr   = hex_key.data();
    ssize_t     total = static_cast<ssize_t>(hex_key.size());
    ssize_t     written = 0;

    // Use timed I/O operations to prevent indefinite blocking on pipe
    TimedFileOperation timed_io(write_fd, std::chrono::seconds(5));

    while (written < total) {
        auto n = timed_io.write(ptr + written, static_cast<size_t>(total - written));
        if (!n.has_value()) {
            // Timeout or I/O error
            secureZero(hex_key.data(),hex_key.size());
            if (errno == EAGAIN) {
                return Result<void>::error("Timeout: write to key stdin pipe blocked");
            }
            return Result<void>::error("Failed to write key to stdin pipe");
        }
        if (n.value() < 0) {
            if (errno == EINTR) {
              continue;
            }
            // Securely clear before returning error.
            secureZero(hex_key.data(),hex_key.size());
            return Result<void>::error("Failed to write key to stdin pipe");
        }
        written += n.value();
    }

    // Securely clear key material from the stack buffer.
    secureZero(hex_key.data(),hex_key.size());
    return Result<void>();
#endif
}

/**
 * @brief Execute Command With Stdin.
 * @param[in] args Input parameter.
 * @param[in] key_material Input parameter.
 * @return Return value.
 * @details Calls: defined(), error(), empty(), PipeGuard::create(), isValid(), fork(), closeWrite(), closeRead().
 */
Result<std::string> GocryptfsBackend::executeCommandWithStdin(
    const std::vector<std::string>& args,
    const std::vector<uint8_t>& key_material
) {
#if defined(_WIN32)
    (void)args;
    (void)key_material;
    return Result<std::string>::error("gocryptfs backend is not supported on Windows");
#else
    if (args.empty()) {
        return Result<std::string>::error("Empty command arguments");
    }

    // stdout pipe: parent reads child output.
    auto stdout_pipe = PipeGuard::create();
    if (!stdout_pipe.isValid()) {
        return Result<std::string>::error("Failed to create stdout pipe");
    }

    // stdin pipe: parent writes key to child's stdin.
    auto stdin_pipe = PipeGuard::create();
    if (!stdin_pipe.isValid()) {
        return Result<std::string>::error("Failed to create stdin pipe");
    }

    pid_t pid = fork();
    if (pid == -1) {
        return Result<std::string>::error("Failed to fork process");
    }

    if (pid == 0) {
        // Child: wire up stdin and stdout/stderr, then exec.
        stdin_pipe.closeWrite();   // close write end of stdin pipe in child
        stdout_pipe.closeRead();   // close read end of stdout pipe in child

        if (dup2(stdin_pipe.readFd(), STDIN_FILENO) == -1)  { _exit(127); }
        if (dup2(stdout_pipe.writeFd(), STDOUT_FILENO) == -1) { _exit(127); }
        if (dup2(stdout_pipe.writeFd(), STDERR_FILENO) == -1) { _exit(127); }

        stdin_pipe.closeRead();
        stdout_pipe.closeWrite();

        std::vector<char*> c_args = {};

        c_args.reserve(args.size() + 1);
        for (const auto& arg : args) {
            c_args.push_back(const_cast<char*>(arg.c_str()));
        }
        c_args.push_back(nullptr);

        execvp(c_args[0], c_args.data());
        _exit(127);
    }

    // Parent: close child-only ends.
    stdin_pipe.closeRead();   // read end belongs to child
    stdout_pipe.closeWrite();  // write end belongs to child

    // Deliver key via stdin pipe BEFORE reading stdout to prevent deadlock.
    // A hex-encoded 32-byte key is 64 bytes — well within the pipe buffer.
    auto deliver_result = deliverKeyViaStdin(stdin_pipe.writeFd(), key_material);
    stdin_pipe.closeWrite();  // Signal EOF so gocryptfs sees end-of-passphrase.
    if (deliver_result.isError()) {
        CommandTimeoutManager::terminateProcess(pid);
        return Result<std::string>::error(deliver_result.error());
    }

    // Read child output with timeout.
    std::string output = {};
    char buffer[1024];
    TimedFileOperation read_io(stdout_pipe.readFd(), std::chrono::seconds(10));
    
    while (true) {
        auto bytes_read = read_io.read(buffer, sizeof(buffer));
        if (!bytes_read.has_value()) {
            if (errno == EAGAIN) {
                // Timeout on read
                CommandTimeoutManager::terminateProcess(pid);
                return Result<std::string>::error("Timeout: reading from child process");
            }
            // Error
            break;
        }
        if (bytes_read.value() <= 0) {
            break;  // EOF
        }
        output.append(buffer, bytes_read.value());
    }
    
    stdout_pipe.closeRead();

    int status = 0;
    if (!CommandTimeoutManager::waitForProcess(
            pid, std::chrono::seconds(10), status)) {
        return Result<std::string>::error("Command did not exit within 10 seconds");
    }

    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        int exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
        return Result<std::string>::error(
            "Command failed with exit code " + std::to_string(exit_code) + ": " + output
        );
    }

    return Result<std::string>(output);
#endif
}

// ---------------------------------------------------------------------------
// KDF helper (Feature 2)
// ---------------------------------------------------------------------------

/**
 * @brief Resolve Key.
 * @param[in] encrypted_dir Input parameter.
 * @param[in] key_material Input parameter.
 * @param[in] create_salt Input parameter.
 * @return Return value.
 * @details Calls: generateSalt(), error(), std::string(), what(), out(), write(), data(), size().
 */
Result<std::vector<uint8_t>> GocryptfsBackend::resolveKey(
    const std::string& encrypted_dir,
    const std::vector<uint8_t>& key_material,
    bool create_salt
) {
    if (!impl_->kdf_service) {
        // No KDF configured: use key_material directly.
        return Result<std::vector<uint8_t>>(key_material);
    }

    const std::string salt_file = encrypted_dir + "/.themis_kdf_salt";

    std::vector<uint8_t> salt;

    if (create_salt) {
        // Generate a fresh 16-byte salt and persist it.
        try {
            salt = impl_->kdf_service->generateSalt(16);
        } catch (const std::exception& ex) {
            return Result<std::vector<uint8_t>>::error(
                std::string("Salt generation failed: ") + ex.what()
            );
        }

        // Write salt as raw bytes to the salt file.
        std::ofstream out(salt_file, std::ios::binary | std::ios::trunc);
        if (!out) {
            return Result<std::vector<uint8_t>>::error(
                "Failed to create salt file: " + salt_file
            );
        }
        out.write(reinterpret_cast<const char*>(salt.data()), static_cast<std::streamsize>(salt.size()));
        if (!out) {
            return Result<std::vector<uint8_t>>::error(
                "Failed to write salt to: " + salt_file
            );
        }
    } else {
        // Load existing salt.
        std::ifstream in(salt_file, std::ios::binary);
        if (!in) {
            return Result<std::vector<uint8_t>>::error(
                "Salt file not found (was container created with KDF?): " + salt_file
            );
        }
        salt.resize(16);
        in.read(reinterpret_cast<char*>(salt.data()), static_cast<std::streamsize>(salt.size()));
        if (!in) {
            return Result<std::vector<uint8_t>>::error(
                "Failed to read salt from: " + salt_file
            );
        }
    }

    try {
        // container_id = encrypted_dir path; user_id = empty (not in API).
        std::vector<uint8_t> derived = impl_->kdf_service->derive(
            key_material, "", encrypted_dir, salt
        );
        return Result<std::vector<uint8_t>>(std::move(derived));
    } catch (const std::exception& ex) {
        return Result<std::vector<uint8_t>>::error(
            std::string("Key derivation failed: ") + ex.what()
        );
    }
}


/**
 * @brief --------------------------------------------------------------------------- Public string-based stdin helpers (test/integration interface) ---------------------------------------------------------------------------
 * @param[in] args Input parameter.
 * @param[in] stdin_data Input parameter.
 * @return Return value.
 * @details Calls: defined(), error(), empty(), PipeGuard::create(), isValid(), fork(), closeWrite(), closeRead().
 */

Result<std::string> GocryptfsBackend::executeCommandWithStdin(
    const std::vector<std::string>& args,
    const std::string& stdin_data
) {
#if defined(_WIN32)
    (void)args;
    (void)stdin_data;
    return Result<std::string>::error("gocryptfs backend is not supported on Windows");
#else
    if (args.empty()) {
        return Result<std::string>::error("Empty command arguments");
    }

    // stdout pipe: parent reads child output.
    auto stdout_pipe = PipeGuard::create();
    if (!stdout_pipe.isValid()) {
        return Result<std::string>::error("Failed to create stdout pipe");
    }

    // stdin pipe: parent writes data to child's stdin.
    auto stdin_pipe = PipeGuard::create();
    if (!stdin_pipe.isValid()) {
        return Result<std::string>::error("Failed to create stdin pipe");
    }

    pid_t pid = fork();
    if (pid == -1) {
        return Result<std::string>::error("Failed to fork process");
    }

    if (pid == 0) {
        // Child: wire up stdin and stdout/stderr, then exec.
        stdin_pipe.closeWrite();
        stdout_pipe.closeRead();

        if (dup2(stdin_pipe.readFd(), STDIN_FILENO) == -1)  { _exit(127); }
        if (dup2(stdout_pipe.writeFd(), STDOUT_FILENO) == -1) { _exit(127); }
        if (dup2(stdout_pipe.writeFd(), STDERR_FILENO) == -1) { _exit(127); }

        stdin_pipe.closeRead();
        stdout_pipe.closeWrite();

        std::vector<char*> c_args = {};

        c_args.reserve(args.size() + 1);
        for (const auto& arg : args) {
            c_args.push_back(const_cast<char*>(arg.c_str()));
        }
        c_args.push_back(nullptr);

        execvp(c_args[0], c_args.data());
        _exit(127);
    }

    // Parent: close child-only ends.
    stdin_pipe.closeRead();
    stdout_pipe.closeWrite();

    // Write stdin_data to child's stdin with timeout.
    const char* ptr = stdin_data.c_str();
    size_t remaining = stdin_data.size();
    TimedFileOperation write_io(stdin_pipe.writeFd(), std::chrono::seconds(5));
    
    while (remaining > 0) {
        auto written = write_io.write(ptr, remaining);
        if (!written.has_value()) {
            if (errno == EAGAIN) {
                stdin_pipe.closeWrite();
                stdout_pipe.closeRead();
                CommandTimeoutManager::terminateProcess(pid);
                return Result<std::string>::error("Timeout: write to stdin pipe blocked");
            }
            stdin_pipe.closeWrite();
            stdout_pipe.closeRead();
            CommandTimeoutManager::terminateProcess(pid);
            return Result<std::string>::error("Failed to write to stdin pipe");
        }
        if (written.value() < 0) {
            if (errno == EINTR) {
              continue;
            }
            stdin_pipe.closeWrite();
            stdout_pipe.closeRead();
            CommandTimeoutManager::terminateProcess(pid);
            return Result<std::string>::error("Failed to write to stdin pipe");
        }
        ptr += written.value();
        remaining -= static_cast<size_t>(written.value());
    }
    stdin_pipe.closeWrite();  // Signal EOF to child.

    // Read child output with timeout.
    std::string output = {};
    char buffer[1024];
    TimedFileOperation read_io(stdout_pipe.readFd(), std::chrono::seconds(10));
    
    while (true) {
        auto bytes_read = read_io.read(buffer, sizeof(buffer));
        if (!bytes_read.has_value()) {
            if (errno == EAGAIN) {
                // Timeout on read
                stdout_pipe.closeRead();
                CommandTimeoutManager::terminateProcess(pid);
                return Result<std::string>::error("Timeout: reading from child process");
            }
            // Error
            break;
        }
        if (bytes_read.value() <= 0) {
            break;  // EOF
        }
        output.append(buffer, bytes_read.value());
    }
    stdout_pipe.closeRead();

    int status = 0;
    if (!CommandTimeoutManager::waitForProcess(
            pid, std::chrono::seconds(10), status)) {
        return Result<std::string>::error("Command did not exit within 10 seconds");
    }

    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        const int exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
        return Result<std::string>::error(
            "Command failed with exit code " + std::to_string(exit_code) + ": " + output
        );
    }

    return Result<std::string>(output);
#endif
}

/**
 * @brief Deliver Key Via Stdin.
 * @param[in] args Input parameter.
 * @param[in] key_hex Input parameter.
 * @return Return value.
 * @details Calls: executeCommandWithStdin().
 */
Result<std::string> GocryptfsBackend::deliverKeyViaStdin(
    const std::vector<std::string>& args,
    const std::string& key_hex
) {
    auto result = executeCommandWithStdin(args, key_hex);
    // No caller-visible copy of key_hex to clear here; the internal write
    // buffer is zeroed by explicit_bzero inside executeCommandWithStdin would
    // require refactoring.  The key material is minimally held in this frame.
    return result;
}

// ---------------------------------------------------------------------------
// Remaining helpers
// ---------------------------------------------------------------------------

/**
 * @brief Execute Command Safe.
 * @param[in] args Input parameter.
 * @return Return value.
 * @details Calls: defined(), error(), empty(), PipeGuard::create(), isValid(), fork(), closeRead(), dup2().
 */
Result<std::string> GocryptfsBackend::executeCommandSafe(
    const std::vector<std::string>& args
) {
#if defined(_WIN32)
    (void)args;
    return Result<std::string>::error("gocryptfs backend is not supported on Windows");
#else
    if (args.empty()) {
        return Result<std::string>::error("Empty command arguments");
    }
    
    // Use fork/exec for safe execution without shell
    auto pipe = PipeGuard::create();
    if (!pipe.isValid()) {
        return Result<std::string>::error("Failed to create pipe");
    }
    
    pid_t pid = fork();
    if (pid == -1) {
        return Result<std::string>::error("Failed to fork process");
    }
    
    if (pid == 0) {
        // Child process
        pipe.closeRead(); // Close read end
        
        // Redirect stdout and stderr to pipe
        dup2(pipe.writeFd(), STDOUT_FILENO);
        dup2(pipe.writeFd(), STDERR_FILENO);
        pipe.closeWrite();
        
        // Prepare arguments for execvp
        std::vector<char*> c_args = {};

        for (const auto& arg : args) {
            c_args.push_back(const_cast<char*>(arg.c_str()));
        }
        c_args.push_back(nullptr);
        
        // Execute command
        execvp(c_args[0], c_args.data());
        
        // If execvp returns, it failed
        _exit(127);
    }
    
    // Parent process
    pipe.closeWrite(); // Close write end
    
    // Read output with timeout
    std::string output = {};
    char buffer[1024];
    TimedFileOperation read_io(pipe.readFd(), std::chrono::seconds(10));
    
    while (true) {
        auto bytes_read = read_io.read(buffer, sizeof(buffer));
        if (!bytes_read.has_value()) {
            if (errno == EAGAIN) {
                // Timeout on read
                pipe.closeRead();
                CommandTimeoutManager::terminateProcess(pid);
                return Result<std::string>::error("Timeout: reading command output");
            }
            // Error
            break;
        }
        if (bytes_read.value() <= 0) {
            break;  // EOF
        }
        output.append(buffer, bytes_read.value());
    }
    pipe.closeRead();
    
    // Wait for child to finish
    int status = {};
    if (!CommandTimeoutManager::waitForProcess(
            pid, std::chrono::seconds(10), status)) {
        return Result<std::string>::error("Command did not exit within 10 seconds");
    }
    
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        int exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
        return Result<std::string>::error(
            "Command failed with exit code " + std::to_string(exit_code) + ": " + output
        );
    }
    
    return Result<std::string>(output);
#endif
}

/**
 * @brief Directory Exists.
 * @param[in] path Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: std::filesystem::is_directory().
 */
bool GocryptfsBackend::directoryExists(const std::string& path) {
    std::error_code ec = {};
    return std::filesystem::is_directory(path, ec);
}

/**
 * @brief Create Directory.
 * @param[in] path Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: std::filesystem::exists(), std::filesystem::create_directories().
 */
bool GocryptfsBackend::createDirectory(const std::string& path) {
    std::error_code ec = {};
    if (std::filesystem::exists(path, ec)) {
        return !ec;
    }
    std::filesystem::create_directories(path, ec);
    return !ec;
}

} // namespace user_storage
} // namespace plugins
} // namespace themis
