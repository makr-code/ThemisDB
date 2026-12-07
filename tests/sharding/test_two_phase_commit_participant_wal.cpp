/**
 * @file test_two_phase_commit_participant_wal.cpp
 * @brief Participant COMMIT timestamp validation across durable WAL restart.
 */
#include <gtest/gtest.h>

#include "sharding/metadata_wal.h"
#include "sharding/two_phase_commit_coordinator.h"
#include "sharding/two_phase_commit_participant.h"
#include "sharding/participant_wal_codec.h"
#include "sharding/wal_manager.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#if defined(__linux__)
#include <cerrno>
#include <sys/wait.h>
#include <unistd.h>
#endif
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX 1
#endif
#include <windows.h>
#endif

using namespace themis::sharding;

namespace {

std::string g_executable_path;

class TemporaryWal {
public:
    TemporaryWal() {
        const auto root = std::filesystem::temp_directory_path();
        for (size_t attempt = 0;; ++attempt) {
            path_ = root / ("themis_participant_timestamp_" +
                std::to_string(std::chrono::steady_clock::now()
                                   .time_since_epoch().count()) +
                "_" + std::to_string(attempt));
            std::error_code error;
            if (std::filesystem::create_directory(path_, error)) {
                return;
            }
            if (error) {
                throw std::filesystem::filesystem_error(
                    "create participant WAL directory", path_, error);
            }
        }
    }

    ~TemporaryWal() {
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }

    std::string path() const { return path_.string(); }

private:
    std::filesystem::path path_;
};

class ScopedEnvironmentVariable {
public:
    ScopedEnvironmentVariable(std::string name, std::string value)
        : name_(std::move(name)) {
        if (const char* previous = std::getenv(name_.c_str())) {
            previous_ = previous;
            had_previous_ = true;
        }
#if defined(_WIN32)
        if (_putenv_s(name_.c_str(), value.c_str()) != 0) {
            throw std::runtime_error("cannot set test environment variable");
        }
#else
        if (::setenv(name_.c_str(), value.c_str(), 1) != 0) {
            throw std::runtime_error("cannot set test environment variable");
        }
#endif
    }

    ~ScopedEnvironmentVariable() {
#if defined(_WIN32)
        (void)_putenv_s(name_.c_str(),
                        had_previous_ ? previous_.c_str() : "");
#else
        if (had_previous_) {
            (void)::setenv(name_.c_str(), previous_.c_str(), 1);
        } else {
            (void)::unsetenv(name_.c_str());
        }
#endif
    }

    ScopedEnvironmentVariable(const ScopedEnvironmentVariable&) = delete;
    ScopedEnvironmentVariable& operator=(
        const ScopedEnvironmentVariable&) = delete;

private:
    std::string name_;
    std::string previous_;
    bool had_previous_{false};
};

#if defined(_WIN32)
class SharedWalChildGuard {
public:
    SharedWalChildGuard(HANDLE process, HANDLE marker_pipe)
        : process_(process), marker_pipe_(marker_pipe) {}
    SharedWalChildGuard(const SharedWalChildGuard&) = delete;
    SharedWalChildGuard& operator=(const SharedWalChildGuard&) = delete;
    SharedWalChildGuard(SharedWalChildGuard&& other) noexcept
        : process_(std::exchange(
              other.process_, static_cast<HANDLE>(nullptr))),
          marker_pipe_(std::exchange(
              other.marker_pipe_, static_cast<HANDLE>(nullptr))) {}

    ~SharedWalChildGuard() {
        (void)terminateAndReap();
        if (marker_pipe_) {
            ::CloseHandle(marker_pipe_);
            marker_pipe_ = nullptr;
        }
    }

    bool readMarker(std::string& marker,
                    std::chrono::seconds timeout =
                        std::chrono::seconds(15)) {
        marker.clear();
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while (std::chrono::steady_clock::now() < deadline) {
            DWORD available = 0;
            if (::PeekNamedPipe(
                    marker_pipe_, nullptr, 0, nullptr, &available, nullptr) &&
                available != 0) {
                char byte = '\0';
                DWORD read = 0;
                if (!::ReadFile(
                        marker_pipe_, &byte, 1, &read, nullptr) ||
                    read != 1) {
                    return false;
                }
                if (byte == '\n') {
                    if (!marker.empty() && marker.back() == '\r') {
                        marker.pop_back();
                    }
                    return true;
                }
                if (marker.size() >= 4096) {
                    return false;
                }
                marker.push_back(byte);
                continue;
            }
            DWORD exit_code = STILL_ACTIVE;
            if (!process_ ||
                !::GetExitCodeProcess(process_, &exit_code) ||
                exit_code != STILL_ACTIVE) {
                return false;
            }
            ::Sleep(10);
        }
        return false;
    }

    bool terminateAndReap() {
        if (!process_) {
            return true;
        }
        DWORD exit_code = STILL_ACTIVE;
        if (!::GetExitCodeProcess(process_, &exit_code)) {
            ::CloseHandle(process_);
            process_ = nullptr;
            return false;
        }
        if (exit_code == STILL_ACTIVE &&
            !::TerminateProcess(process_, 0xDEADBEEF)) {
            ::CloseHandle(process_);
            process_ = nullptr;
            return false;
        }
        const auto wait =
            ::WaitForSingleObject(process_, 10000);
        if (wait != WAIT_OBJECT_0) {
            ::TerminateProcess(process_, 0xDEADBEEF);
            (void)::WaitForSingleObject(process_, 1000);
            ::CloseHandle(process_);
            process_ = nullptr;
            return false;
        }
        ::CloseHandle(process_);
        process_ = nullptr;
        return true;
    }

private:
    HANDLE process_{nullptr};
    HANDLE marker_pipe_{nullptr};
};

std::wstring wideArgument(const std::string& value) {
    if (value.empty()) {
        return {};
    }
    const int length = ::MultiByteToWideChar(
        CP_UTF8, 0, value.data(), static_cast<int>(value.size()),
        nullptr, 0);
    if (length <= 0) {
        throw std::runtime_error("cannot convert process argument");
    }
    std::wstring converted(static_cast<size_t>(length), L'\0');
    if (::MultiByteToWideChar(
            CP_UTF8, 0, value.data(), static_cast<int>(value.size()),
            converted.data(), length) != length) {
        throw std::runtime_error("cannot convert process argument");
    }
    return converted;
}

std::wstring quoteWindowsArgument(const std::string& value) {
    const auto wide = wideArgument(value);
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

SharedWalChildGuard startSharedWalWriter(
    const std::string& directory,
    const std::string& worker_switch =
        "--shared-wal-process-writer") {
    SECURITY_ATTRIBUTES security{
        sizeof(security), nullptr, TRUE};
    HANDLE marker_read = nullptr;
    HANDLE marker_write = nullptr;
    if (!::CreatePipe(
            &marker_read, &marker_write, &security, 0)) {
        throw std::runtime_error("cannot create shared WAL marker pipe");
    }
    if (!::SetHandleInformation(
            marker_read, HANDLE_FLAG_INHERIT, 0)) {
        ::CloseHandle(marker_read);
        ::CloseHandle(marker_write);
        throw std::runtime_error(
            "cannot make parent marker pipe non-inheritable");
    }

    SIZE_T attribute_size = 0;
    ::InitializeProcThreadAttributeList(
        nullptr, 1, 0, &attribute_size);
    if (::GetLastError() != ERROR_INSUFFICIENT_BUFFER) {
        ::CloseHandle(marker_read);
        ::CloseHandle(marker_write);
        throw std::runtime_error(
            "cannot size child handle inheritance attributes");
    }
    std::vector<unsigned char> attribute_storage(attribute_size);
    auto* attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(
        attribute_storage.data());
    if (!::InitializeProcThreadAttributeList(
            attributes, 1, 0, &attribute_size)) {
        ::CloseHandle(marker_read);
        ::CloseHandle(marker_write);
        throw std::runtime_error(
            "cannot initialize child handle inheritance attributes");
    }
    HANDLE inherited[] = {marker_write};
    if (!::UpdateProcThreadAttribute(
            attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
            inherited, sizeof(inherited), nullptr, nullptr)) {
        ::DeleteProcThreadAttributeList(attributes);
        ::CloseHandle(marker_read);
        ::CloseHandle(marker_write);
        throw std::runtime_error(
            "cannot restrict child inherited handles");
    }

    std::wstring command =
        quoteWindowsArgument(g_executable_path) + L" " +
        wideArgument(worker_switch) + L" " +
        quoteWindowsArgument(directory) + L" " +
        std::to_wstring(reinterpret_cast<uintptr_t>(marker_write));
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.lpAttributeList = attributes;
    PROCESS_INFORMATION process{};
    auto executable = wideArgument(g_executable_path);
    const BOOL created = ::CreateProcessW(
        executable.c_str(), command.data(), nullptr, nullptr, TRUE,
        EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW, nullptr,
        nullptr, &startup.StartupInfo, &process);
    const DWORD create_error = created ? 0 : ::GetLastError();
    ::DeleteProcThreadAttributeList(attributes);
    ::CloseHandle(marker_write);
    if (!created) {
        ::CloseHandle(marker_read);
        throw std::runtime_error(
            "cannot create shared WAL child; error " +
            std::to_string(create_error));
    }
    ::CloseHandle(process.hThread);
    return SharedWalChildGuard(process.hProcess, marker_read);
}

HANDLE parseWindowsHandle(const char* text) {
    const std::string value(text);
    size_t consumed = 0;
    const auto numeric = std::stoull(value, &consumed, 0);
    if (consumed != value.size() ||
        numeric > std::numeric_limits<uintptr_t>::max()) {
        throw std::invalid_argument("invalid inherited process handle");
    }
    return reinterpret_cast<HANDLE>(
        static_cast<uintptr_t>(numeric));
}

void writeSharedWalMarker(HANDLE pipe, const std::string& marker) {
    const std::string line = marker + "\n";
    DWORD written = 0;
    if (!::WriteFile(
            pipe, line.data(),
            static_cast<DWORD>(line.size()), &written, nullptr) ||
        written != line.size()) {
        throw std::runtime_error("cannot publish child marker");
    }
}

int runWindowsSharedWalWriter(
    const std::string& directory, HANDLE marker_pipe) {
    try {
        WALManagerSharedConfig shared_config;
        shared_config.wal_directory = directory;
        shared_config.sync_on_write = true;
        shared_config.streams = {
            {"participant/a",
             std::string(kParticipant2PCSharedWALCodec), "shard-a"},
            {"participant/b",
             std::string(kParticipant2PCSharedWALCodec), "shard-b"}
        };
        auto owner_result =
            WALManagerSharedOwner::open(shared_config);
        if (!owner_result) {
            writeSharedWalMarker(
                marker_pipe, "OPEN_FAILED " +
                    owner_result.error().context());
            return 10;
        }
        auto owner = std::move(*owner_result);

        WALManagerConfig config;
        config.shared_owner = owner;
        config.shared_codec_id =
            std::string(kParticipant2PCSharedWALCodec);
        config.sync_on_write = true;
        config.shared_stream_id = "participant/a";
        config.shared_shard_id = "shard-a";
        WALManager a(config, WALTypeDomain::PARTICIPANT_2PC);
        config.shared_stream_id = "participant/b";
        config.shared_shard_id = "shard-b";
        WALManager b(config, WALTypeDomain::PARTICIPANT_2PC);

        const auto append_ack = [&](WALManager& manager,
                                    const std::string& stream,
                                    const std::string& shard,
                                    const std::string& transaction) {
            WALEntry entry;
            entry.type = WALEntryType::COMMIT_TX;
            entry.transaction_id = transaction;
            entry.data = nlohmann::json::object();
            const auto lsn = manager.append(entry);
            if (!manager.flushDurable()) {
                throw std::runtime_error(
                    "shared WAL append did not confirm durable flush");
            }
            writeSharedWalMarker(
                marker_pipe, "ACK " + stream + " " + shard + " " +
                    transaction + " " + std::to_string(lsn.offset));
            return lsn;
        };

        const auto a1 = append_ack(
            a, "participant/a", "shard-a", "process-txn-a-1");
        const auto b1 = append_ack(
            b, "participant/b", "shard-b", "process-txn-b-1");
        const auto a2 = append_ack(
            a, "participant/a", "shard-a", "process-txn-a-2");
        if (a1.offset != 2 || b1.offset != 3 || a2.offset != 4) {
            return 11;
        }
        if (!a.flushDurable() || !b.flushDurable()) {
            return 12;
        }
        writeSharedWalMarker(marker_pipe, "READY 4");
        ::Sleep(INFINITE);
        return 0;
    } catch (const std::exception& error) {
        writeSharedWalMarker(
            marker_pipe, "FAILED " + std::string(error.what()));
        return 13;
    }
}

int runWindowsSharedCoordinatorWriter(
    const std::string& directory, HANDLE marker_pipe) {
    try {
        constexpr int64_t commit_timestamp_ns = 424242;
        WALManagerSharedConfig shared_config;
        shared_config.wal_directory = directory;
        shared_config.segment_size = 512;
        shared_config.sync_on_write = true;
        shared_config.streams = {
            {"coordinator",
             std::string(kCoordinator2PCSharedWALCodec), "coord-process"},
            {"metadata",
             std::string(kMetadataSharedWALCodec), "metadata-process"},
            {"participant",
             std::string(kParticipant2PCSharedWALCodec), "shard-process"}
        };
        auto owner_result =
            WALManagerSharedOwner::open(shared_config);
        if (!owner_result) {
            writeSharedWalMarker(
                marker_pipe, "OPEN_FAILED " +
                    owner_result.error().context());
            return 20;
        }
        auto owner = std::move(*owner_result);

        themisdb::sharding::MetadataWALConfig metadata_config;
        metadata_config.shared_wal_owner = owner;
        metadata_config.shared_wal_stream_id = "metadata";
        metadata_config.shard_id = "metadata-process";
        metadata_config.snapshot_directory =
            (std::filesystem::path(directory) / "metadata-snapshots").string();
        metadata_config.sync_on_write = true;
        metadata_config.wal_directory.clear();
        themisdb::sharding::MetadataWAL metadata(metadata_config);
        if (!metadata.initialize()) {
            writeSharedWalMarker(marker_pipe, "METADATA_INIT_FAILED");
            return 21;
        }
        const auto metadata_lsn = metadata.logPut(
            themisdb::sharding::MetadataPartitionKey::SCHEMA,
            "process-schema",
            nlohmann::json{{"columns", nlohmann::json::array({"id", "name"})}},
            7);
        if (metadata_lsn != LSN(1, 2)) {
            writeSharedWalMarker(marker_pipe, "METADATA_LSN_FAILED");
            return 22;
        }
        metadata.flush();

        TwoPhaseCommitParticipant::Config participant_config;
        participant_config.shared_wal_owner = owner;
        participant_config.shared_wal_stream_id = "participant";
        participant_config.sync_wal_writes = true;
        EpochFencingConfig fencing_config;
        fencing_config.shard_id = "shard-process";
        fencing_config.node_id = "coord-process";
        fencing_config.auto_stonith = false;
        participant_config.fencing_manager =
            std::make_shared<EpochFencingManager>(fencing_config);

        bool lock_held = false;
        size_t apply_calls = 0;
        TwoPhaseCommitParticipant participant(
            "shard-process",
            participant_config,
            [&lock_held](
                const std::string&, const nlohmann::json& operations) {
                if (operations != nlohmann::json::array(
                        {nlohmann::json{{"put", "process-key"}}}) ||
                    lock_held) {
                    return false;
                }
                lock_held = true;
                return true;
            },
            [&apply_calls, &lock_held](
                const std::string& coordinator_id,
                const std::string& transaction_id,
                const nlohmann::json& operations,
                int64_t timestamp_ns) {
                if (coordinator_id != "coord-process" ||
                    transaction_id != "process-coordinator-txn" ||
                    operations != nlohmann::json::array(
                        {nlohmann::json{{"put", "process-key"}}}) ||
                    timestamp_ns != commit_timestamp_ns || !lock_held) {
                    return false;
                }
                ++apply_calls;
                return true;
            },
            [&lock_held](const std::string&) { lock_held = false; });

        TwoPhaseCommitCoordinator::Config coordinator_config;
        coordinator_config.shared_wal_owner = owner;
        coordinator_config.shared_wal_stream_id = "coordinator";
        coordinator_config.sync_wal_writes = true;
        coordinator_config.fencing_token_provider =
            [](const std::string& shard_id) {
                EpochToken token;
                token.epoch = 1;
                token.issuer = "coord-process";
                token.shard_id = shard_id;
                token.issued_at = std::chrono::system_clock::now();
                return std::optional<EpochToken>{token};
            };
        coordinator_config.commit_timestamp_provider =
            [](const std::string&) {
                return std::optional<int64_t>{commit_timestamp_ns};
            };

        TwoPhaseCommitCoordinator coordinator(
            "coord-process", coordinator_config);
        coordinator.registerParticipant("shard-process", &participant);
        const auto outcome = coordinator.commit(
            "process-coordinator-txn",
            {{"shard-process",
              nlohmann::json::array(
                  {nlohmann::json{{"put", "process-key"}}})}});
        if (!outcome.committed() ||
            apply_calls != 1u || lock_held ||
            participant.getTransactionState("process-coordinator-txn") !=
                ParticipantTxnState::COMMITTED ||
            owner->lastSequence() != 8u ||
            owner->segmentCount() < 2u) {
            writeSharedWalMarker(
                marker_pipe, "COMMIT_FAILED " + outcome.reason);
            return 23;
        }

        // This marker is after the coordinator decision, participant phase-two
        // acknowledgement, participant COMMIT, metadata flush, and durable
        // coordinator completion. The child performs no cleanup or unwind
        // before the parent terminates it.
        writeSharedWalMarker(
            marker_pipe,
            "ACK mixed coord-process process-coordinator-txn 8 424242");
        ::Sleep(INFINITE);
        return 0;
    } catch (const std::exception& error) {
        writeSharedWalMarker(
            marker_pipe, "FAILED " + std::string(error.what()));
        return 24;
    }
}
#endif

void persistCommit(const std::string& directory,
                   const std::optional<nlohmann::json>& timestamp) {
    WALManagerConfig config;
    config.wal_directory = directory;
    config.sync_on_write = true;
    WALManager wal(config, WALTypeDomain::PARTICIPANT_2PC);
    WALEntry entry;
    entry.transaction_id = "txn";
    entry.type = WALEntryType::COMMIT_TX;
    entry.data = nlohmann::json::object();
    if (timestamp) {
        entry.data["commit_timestamp"] = *timestamp;
    }
    ASSERT_GT(wal.append(entry).offset, 0u);
    ASSERT_TRUE(wal.flushDurable());
}

void appendLittleEndian16(std::string& output, uint16_t value) {
    for (int shift = 0; shift < 16; shift += 8) {
        output.push_back(static_cast<char>((value >> shift) & 0xff));
    }
}

void appendLittleEndian32(std::string& output, uint32_t value) {
    for (int shift = 0; shift < 32; shift += 8) {
        output.push_back(static_cast<char>((value >> shift) & 0xff));
    }
}

std::string encodeParticipantSharedEnvelope(
    std::string_view stream_id,
    std::string_view shard_id,
    const std::vector<uint8_t>& payload) {
    constexpr uint32_t kSharedEnvelopeMagic = 0x454c5754;
    constexpr uint16_t kSharedEnvelopeVersion = 2;
    const auto codec_id = kParticipant2PCSharedWALCodec;
    std::string envelope;
    appendLittleEndian32(envelope, kSharedEnvelopeMagic);
    appendLittleEndian16(envelope, kSharedEnvelopeVersion);
    appendLittleEndian16(envelope, 0);
    appendLittleEndian32(
        envelope, static_cast<uint32_t>(stream_id.size()));
    appendLittleEndian32(
        envelope, static_cast<uint32_t>(codec_id.size()));
    appendLittleEndian32(
        envelope, static_cast<uint32_t>(shard_id.size()));
    appendLittleEndian32(
        envelope, static_cast<uint32_t>(payload.size()));
    envelope.append(stream_id);
    envelope.append(codec_id);
    envelope.append(shard_id);
    envelope.append(payload.begin(), payload.end());
    return envelope;
}

void persistPrepare(const std::string& directory) {
    WALManagerConfig config;
    config.wal_directory = directory;
    config.sync_on_write = true;
    WALManager wal(config, WALTypeDomain::PARTICIPANT_2PC);
    WALEntry prepare;
    prepare.transaction_id = "txn";
    prepare.type = WALEntryType::PREPARE_TX;
    prepare.data = {
        {"transaction_id", "txn"},
        {"coordinator_shard", "coord"},
        {"shard_id", "shard"},
        {"vote", true},
        {"operations", nlohmann::json::array()},
        {"fencing_token", {
            {"epoch", 1},
            {"issuer", "coord"},
            {"shard_id", "shard"},
            {"issued_at_ms", 1}
        }}
    };
    ASSERT_GT(wal.append(prepare).offset, 0u);
    ASSERT_TRUE(wal.flushDurable());
}

void persistCommitIntent(const std::string& directory, int64_t timestamp) {
    WALManagerConfig config;
    config.wal_directory = directory;
    config.sync_on_write = true;
    WALManager wal(config, WALTypeDomain::PARTICIPANT_2PC);
    WALEntry intent;
    intent.transaction_id = "txn";
    intent.type = WALEntryType::COMMIT_INTENT;
    intent.data = {
        {"transaction_id", "txn"},
        {"coordinator_shard", "coord"},
        {"shard_id", "shard"},
        {"phase", "commit_intent"},
        {"commit_timestamp", timestamp}
    };
    ASSERT_GT(wal.append(intent).offset, 0u);
    ASSERT_TRUE(wal.flushDurable());
}

TEST(TwoPhaseCommitParticipantWalTimestampTest, ConflictingCommitIntentBlocksRestart) {
    TemporaryWal directory;
    persistPrepare(directory.path());
    persistCommitIntent(directory.path(), 123);
    persistCommitIntent(directory.path(), 456);

    TwoPhaseCommitParticipant::Config config;
    config.wal_directory = directory.path();
    EXPECT_THROW(TwoPhaseCommitParticipant("shard", config), std::runtime_error);
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     CommitIntentTypeIsExclusiveToParticipantDomain) {
    TemporaryWal directory;
    persistPrepare(directory.path());
    persistCommitIntent(directory.path(), 123);

    WALEntry intent;
    intent.type = WALEntryType::COMMIT_INTENT;
    intent.transaction_id = "txn";
    intent.data = nlohmann::json::object();
    const auto serialized = intent.serialize();
    ASSERT_FALSE(serialized.empty());
    EXPECT_EQ(serialized.front(),
              static_cast<uint8_t>(WALEntryType::COMMIT_INTENT));
    EXPECT_GT(serialized.front(),
              static_cast<uint8_t>(WALEntryType::PREPARE_TX));
    EXPECT_THROW(WALEntry::deserialize(
                     serialized, WALTypeDomain::CANONICAL),
                 std::runtime_error);
    EXPECT_NO_THROW(WALEntry::deserialize(
        serialized, WALTypeDomain::PARTICIPANT_2PC));
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedParticipantRejectsMalformedCoordinatorBeforePhysicalAppend) {
    TemporaryWal directory;
    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = directory.path();
    shared_config.streams = {
        {"participant/a",
         std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    auto owner_result = WALManagerSharedOwner::open(shared_config);
    ASSERT_TRUE(owner_result) << owner_result.error().context();
    auto owner = std::move(*owner_result);

    WALManagerConfig manager_config;
    manager_config.shared_owner = owner;
    manager_config.shared_stream_id = "participant/a";
    manager_config.shared_codec_id =
        std::string(kParticipant2PCSharedWALCodec);
    manager_config.shared_shard_id = "shard-a";
    WALManager manager(
        manager_config, WALTypeDomain::PARTICIPANT_2PC);

    WALEntry malformed;
    malformed.type = WALEntryType::PREPARE_TX;
    malformed.transaction_id = "malformed-coordinator";
    malformed.data = {
        {"coordinator_shard", 17},
        {"shard_id", "shard-a"},
        {"vote", true},
        {"operations", nlohmann::json::array()}
    };
    EXPECT_THROW(
        (void)decodeParticipantWALEntry(malformed),
        std::runtime_error);
    EXPECT_THROW(manager.append(malformed), std::runtime_error);
    EXPECT_EQ(owner->lastSequence(), 1u);
    EXPECT_TRUE(manager.hasCompleteRecoveryReplay());

    WALEntry compatible;
    compatible.type = WALEntryType::COMMIT_TX;
    compatible.transaction_id = "owner-still-healthy";
    compatible.data = nlohmann::json::object();
    EXPECT_EQ(manager.append(compatible), LSN(1, 2));
    EXPECT_EQ(owner->lastSequence(), 2u);
    EXPECT_TRUE(manager.flushDurable());
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedParticipantStateRejectsInvalidTransitionsBeforePhysicalAppend) {
    TemporaryWal directory;
    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = directory.path();
    shared_config.streams = {
        {"participant/a",
         std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    auto owner_result = WALManagerSharedOwner::open(shared_config);
    ASSERT_TRUE(owner_result) << owner_result.error().context();
    auto owner = std::move(*owner_result);

    WALManagerConfig manager_config;
    manager_config.shared_owner = owner;
    manager_config.shared_stream_id = "participant/a";
    manager_config.shared_codec_id =
        std::string(kParticipant2PCSharedWALCodec);
    manager_config.shared_shard_id = "shard-a";
    WALManager manager(
        manager_config, WALTypeDomain::PARTICIPANT_2PC);

    WALEntry entry;
    entry.transaction_id = "stateful";
    entry.type = WALEntryType::COMMIT_INTENT;
    entry.data = {
        {"coordinator_shard", "coord-a"},
        {"shard_id", "shard-a"},
        {"commit_timestamp", 123}
    };
    EXPECT_THROW(manager.append(entry), std::runtime_error);
    EXPECT_EQ(owner->lastSequence(), 1u);
    EXPECT_TRUE(manager.hasCompleteRecoveryReplay());

    entry.type = WALEntryType::PREPARE_TX;
    entry.data = {
        {"coordinator_shard", "coord-a"},
        {"shard_id", "shard-a"},
        {"vote", true},
        {"operations", nlohmann::json::array()}
    };
    EXPECT_EQ(manager.append(entry), LSN(1, 2));

    entry.type = WALEntryType::COMMIT_INTENT;
    entry.data = {
        {"coordinator_shard", "coord-a"},
        {"shard_id", "shard-a"},
        {"commit_timestamp", 123}
    };
    EXPECT_EQ(manager.append(entry), LSN(1, 3));

    entry.data["commit_timestamp"] = 456;
    EXPECT_THROW(manager.append(entry), std::runtime_error);
    EXPECT_EQ(owner->lastSequence(), 3u);
    EXPECT_TRUE(manager.hasCompleteRecoveryReplay());

    entry.type = WALEntryType::COMMIT_TX;
    entry.data = {
        {"coordinator_shard", "coord-a"},
        {"shard_id", "shard-a"},
        {"commit_timestamp", 123}
    };
    EXPECT_EQ(manager.append(entry), LSN(1, 4));

    entry.type = WALEntryType::ABORT_TX;
    entry.data = {
        {"coordinator_shard", "coord-a"},
        {"shard_id", "shard-a"}
    };
    EXPECT_THROW(manager.append(entry), std::runtime_error);
    EXPECT_EQ(owner->lastSequence(), 4u);
    EXPECT_TRUE(manager.hasCompleteRecoveryReplay());
    EXPECT_TRUE(manager.flushDurable());
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     ConsumerPreservesHistoricalMalformedDuplicatePrepareTolerance) {
    TemporaryWal directory;
    {
        WALManagerConfig wal_config;
        wal_config.wal_directory = directory.path();
        wal_config.sync_on_write = true;
        WALManager wal(
            wal_config, WALTypeDomain::PARTICIPANT_2PC);

        WALEntry prepare;
        prepare.type = WALEntryType::PREPARE_TX;
        prepare.transaction_id = "duplicate-prepare";
        prepare.data = {{"vote", false}};
        ASSERT_GT(wal.append(prepare).offset, 0u);

        WALEntry malformed_duplicate = prepare;
        malformed_duplicate.data = {
            {"coordinator_shard", 17},
            {"vote", 1},
            {"operations", 42},
            {"fencing_token", 5}
        };
        ASSERT_GT(wal.append(malformed_duplicate).offset, 0u);
        ASSERT_TRUE(wal.flushDurable());
    }

    TwoPhaseCommitParticipant::Config participant_config;
    participant_config.wal_directory = directory.path();
    EXPECT_NO_THROW({
        TwoPhaseCommitParticipant participant(
            "shard-a", participant_config);
        EXPECT_EQ(
            participant.getTransactionState("duplicate-prepare"),
            ParticipantTxnState::ABORTED);
    });
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedParticipantOwnerRejectsRawFramedMalformedCoordinatorOnReopen) {
    TemporaryWal directory;
    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = directory.path();
    shared_config.streams = {
        {"participant/a",
         std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    {
        auto owner = WALManagerSharedOwner::open(shared_config);
        ASSERT_TRUE(owner) << owner.error().context();
    }

    WALEntry malformed;
    malformed.type = WALEntryType::PREPARE_TX;
    malformed.lsn = LSN(1, 2);
    malformed.timestamp = 1;
    malformed.transaction_id = "raw-malformed-coordinator";
    malformed.data = {{"coordinator_shard", false}};
    const auto payload = malformed.serialize();
    const auto envelope = encodeParticipantSharedEnvelope(
        "participant/a", "shard-a", payload);

    themis::WALStorage::Config raw_config;
    raw_config.dir = directory.path();
    raw_config.fsync_on_write = true;
    raw_config.reject_incomplete_tail = true;
    raw_config.max_value_bytes = 1024 * 1024;
    raw_config.max_key_bytes = 4096;
    auto raw = themis::WALStorage::open(raw_config);
    ASSERT_TRUE(raw) << raw.error().context();
    const auto sequence = (*raw)->appendPut(
        "themis.shared_wal.entry.v2", envelope);
    ASSERT_TRUE(sequence);
    EXPECT_EQ(*sequence, 2u);
    ASSERT_TRUE((*raw)->flush());
    raw->reset();

    const auto reopened = WALManagerSharedOwner::open(shared_config);
    EXPECT_FALSE(reopened);
    if (!reopened) {
        EXPECT_NE(
            reopened.error().context().find("shared WAL codec rejected record"),
            std::string::npos);
    }
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedParticipantOwnerRejectsOrphanCommitIntentOnReopen) {
    TemporaryWal directory;
    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = directory.path();
    shared_config.streams = {
        {"participant/a",
         std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    {
        auto owner = WALManagerSharedOwner::open(shared_config);
        ASSERT_TRUE(owner) << owner.error().context();
    }

    WALEntry orphan_intent;
    orphan_intent.type = WALEntryType::COMMIT_INTENT;
    orphan_intent.lsn = LSN(1, 2);
    orphan_intent.timestamp = 1;
    orphan_intent.transaction_id = "raw-orphan-intent";
    orphan_intent.data = {
        {"coordinator_shard", "coord-a"},
        {"shard_id", "shard-a"},
        {"commit_timestamp", 123}
    };
    const auto envelope = encodeParticipantSharedEnvelope(
        "participant/a", "shard-a", orphan_intent.serialize());

    themis::WALStorage::Config raw_config;
    raw_config.dir = directory.path();
    raw_config.fsync_on_write = true;
    raw_config.reject_incomplete_tail = true;
    raw_config.max_value_bytes = 1024 * 1024;
    raw_config.max_key_bytes = 4096;
    auto raw = themis::WALStorage::open(raw_config);
    ASSERT_TRUE(raw) << raw.error().context();
    const auto sequence = (*raw)->appendPut(
        "themis.shared_wal.entry.v2", envelope);
    ASSERT_TRUE(sequence);
    EXPECT_EQ(*sequence, 2u);
    ASSERT_TRUE((*raw)->flush());
    raw->reset();

    const auto reopened = WALManagerSharedOwner::open(shared_config);
    EXPECT_FALSE(reopened);
    if (!reopened) {
        EXPECT_NE(
            reopened.error().context().find(
                "COMMIT intent has no matching PREPARE"),
            std::string::npos);
    }
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedParticipantOwnerRejectsConflictingIntentOnReopen) {
    TemporaryWal directory;
    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = directory.path();
    shared_config.streams = {
        {"participant/a",
         std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    {
        auto owner = WALManagerSharedOwner::open(shared_config);
        ASSERT_TRUE(owner) << owner.error().context();
    }

    themis::WALStorage::Config raw_config;
    raw_config.dir = directory.path();
    raw_config.fsync_on_write = true;
    raw_config.reject_incomplete_tail = true;
    raw_config.max_value_bytes = 1024 * 1024;
    raw_config.max_key_bytes = 4096;
    auto raw = themis::WALStorage::open(raw_config);
    ASSERT_TRUE(raw) << raw.error().context();

    WALEntry entry;
    entry.transaction_id = "raw-conflicting-intent";
    entry.timestamp = 1;
    entry.type = WALEntryType::PREPARE_TX;
    entry.data = {
        {"coordinator_shard", "coord-a"},
        {"shard_id", "shard-a"},
        {"vote", true},
        {"operations", nlohmann::json::array()}
    };
    uint64_t expected_sequence = 1;
    const auto append_raw = [&]() {
        entry.lsn = LSN(1, ++expected_sequence);
        const auto envelope = encodeParticipantSharedEnvelope(
            "participant/a", "shard-a", entry.serialize());
        const auto sequence = (*raw)->appendPut(
            "themis.shared_wal.entry.v2", envelope);
        ASSERT_TRUE(sequence);
        EXPECT_EQ(*sequence, expected_sequence);
    };
    append_raw();
    entry.type = WALEntryType::COMMIT_INTENT;
    entry.data = {
        {"coordinator_shard", "coord-a"},
        {"shard_id", "shard-a"},
        {"commit_timestamp", 123}
    };
    append_raw();
    entry.data["commit_timestamp"] = 456;
    append_raw();
    ASSERT_TRUE((*raw)->flush());
    raw->reset();

    const auto reopened = WALManagerSharedOwner::open(shared_config);
    EXPECT_FALSE(reopened);
    if (!reopened) {
        EXPECT_NE(
            reopened.error().context().find(
                "COMMIT intent conflicts for raw-conflicting-intent"),
            std::string::npos);
    }
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedParticipantCodecPreservesCompatibleHistoricalRecordForms) {
    TemporaryWal directory;
    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = directory.path();
    shared_config.streams = {
        {"participant/a",
         std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    {
        auto owner_result = WALManagerSharedOwner::open(shared_config);
        ASSERT_TRUE(owner_result) << owner_result.error().context();
        WALManagerConfig manager_config;
        manager_config.shared_owner = std::move(*owner_result);
        manager_config.shared_stream_id = "participant/a";
        manager_config.shared_codec_id =
            std::string(kParticipant2PCSharedWALCodec);
        manager_config.shared_shard_id = "shard-a";
        WALManager manager(
            manager_config, WALTypeDomain::PARTICIPANT_2PC);

        WALEntry entry;
        entry.type = WALEntryType::COMMIT_TX;
        entry.transaction_id = "legacy-commit-without-timestamp";
        entry.data = nlohmann::json::object();
        EXPECT_EQ(manager.append(entry), LSN(1, 2));

        entry.type = WALEntryType::ABORT_TX;
        entry.transaction_id = "historical-orphan-terminal";
        entry.data = nlohmann::json::object();
        EXPECT_EQ(manager.append(entry), LSN(1, 3));

        entry.type = WALEntryType::PREPARE_TX;
        entry.transaction_id = "historical-negative-vote";
        entry.data = {
            {"vote", false},
            {"fencing_token", "historical-non-object-is-ignored"}};
        EXPECT_EQ(manager.append(entry), LSN(1, 4));

        entry.data = {
            {"coordinator_shard", 17},
            {"vote", 1},
            {"operations", 42},
            {"fencing_token", 5}};
        EXPECT_EQ(manager.append(entry), LSN(1, 5));

        entry.type = WALEntryType::CHECKPOINT;
        entry.transaction_id.clear();
        entry.data = nlohmann::json::array({"payload-neutral"});
        EXPECT_EQ(manager.append(entry), LSN(1, 6));

        EXPECT_TRUE(manager.flushDurable());
    }

    auto reopened = WALManagerSharedOwner::open(shared_config);
    ASSERT_TRUE(reopened) << reopened.error().context();
    EXPECT_EQ((*reopened)->lastSequence(), 6u);
}

TEST(TwoPhaseCommitParticipantWalTimestampTest, OrphanedCommitIntentBlocksRestart) {
    TemporaryWal directory;
    persistCommitIntent(directory.path(), 123);

    TwoPhaseCommitParticipant::Config config;
    config.wal_directory = directory.path();
    EXPECT_THROW(TwoPhaseCommitParticipant("shard", config), std::runtime_error);
}

TEST(TwoPhaseCommitParticipantWalTimestampTest, CanonicalDirectoryCannotOpenAsParticipant) {
    TemporaryWal directory;
    {
        WALManagerConfig config;
        config.wal_directory = directory.path();
        config.sync_on_write = true;
        WALManager canonical(config, WALTypeDomain::CANONICAL);
        WALEntry foreign;
        foreign.type = WALEntryType::INSERT;
        foreign.transaction_id = "foreign";
        foreign.data = {{"key", "wrong-stream"}};
        ASSERT_GT(canonical.append(foreign).offset, 0u);
        ASSERT_TRUE(canonical.flushDurable());
    }

    TwoPhaseCommitParticipant::Config config;
    config.wal_directory = directory.path();
    EXPECT_THROW(TwoPhaseCommitParticipant("shard", config), std::runtime_error);
}

TEST(TwoPhaseCommitParticipantWalTimestampTest, MalformedCommitBlocksRestart) {
    using json = nlohmann::json;
    for (const auto& value : std::vector<json>{
             nullptr, 0, -1, (std::numeric_limits<int64_t>::min)(),
             false, true, "12", 1.0, 12.75, 1e100,
             uint64_t{(std::numeric_limits<int64_t>::max)()} + 1,
             (std::numeric_limits<uint64_t>::max)()}) {
        SCOPED_TRACE(value.dump());
        TemporaryWal directory;
        persistCommit(directory.path(), value);
        TwoPhaseCommitParticipant::Config config;
        config.wal_directory = directory.path();
        try {
            TwoPhaseCommitParticipant participant("shard", config);
            FAIL() << "corrupt timestamp did not fail recovery";
        } catch (const std::runtime_error& error) {
            EXPECT_NE(std::string(error.what()).find(
                          "invalid participant COMMIT WAL timestamp for txn"),
                      std::string::npos);
        } catch (...) {
            FAIL() << "corrupt timestamp failed without the recovery diagnostic";
        }
    }
}

TEST(TwoPhaseCommitParticipantWalTimestampTest, BoundariesAndMissingTimestampSurviveRestart) {
    using json = nlohmann::json;
    for (const auto& value : std::vector<std::optional<json>>{
             std::nullopt, json(1), json((std::numeric_limits<int64_t>::max)())}) {
        SCOPED_TRACE(value ? value->dump() : "missing");
        TemporaryWal directory;
        persistCommit(directory.path(), value);
        TwoPhaseCommitParticipant::Config config;
        config.wal_directory = directory.path();
        for (int restart = 0; restart < 2; ++restart) {
            TwoPhaseCommitParticipant participant("shard", config);
            EXPECT_EQ(participant.getTransactionState("txn"),
                      ParticipantTxnState::COMMITTED);
            EXPECT_TRUE(participant.onCommit("txn"));
            EXPECT_EQ(participant.recoverFromWAL(), 0u);
        }
    }
}

TEST(TwoPhaseCommitParticipantWalTimestampTest, LaterMalformedCommitBlocksRestart) {
    TemporaryWal directory;
    {
        WALManagerConfig config;
        config.wal_directory = directory.path();
        config.sync_on_write = true;
        WALManager wal(config, WALTypeDomain::PARTICIPANT_2PC);
        WALEntry entry;
        entry.transaction_id = "txn";
        entry.type = WALEntryType::COMMIT_TX;
        entry.data = {{"commit_timestamp", 1}};
        ASSERT_GT(wal.append(entry).offset, 0u);
        entry.data["commit_timestamp"] = 12.75;
        ASSERT_GT(wal.append(entry).offset, 0u);
        ASSERT_TRUE(wal.flushDurable());
    }
    TwoPhaseCommitParticipant::Config config;
    config.wal_directory = directory.path();
    EXPECT_THROW(TwoPhaseCommitParticipant("shard", config), std::runtime_error);
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedOwnerPreservesTwoParticipantStreamsAcrossReopen) {
    TemporaryWal directory;
    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = directory.path();
    shared_config.sync_on_write = true;
    shared_config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"},
        {"participant/b", std::string(kParticipant2PCSharedWALCodec), "shard-b"}
    };

    {
        auto owner_result =
            WALManagerSharedOwner::open(shared_config);
        ASSERT_TRUE(owner_result);
        auto owner = std::move(*owner_result);
        EXPECT_FALSE(WALManagerSharedOwner::open(shared_config));

        WALManagerConfig a_config;
        a_config.sync_on_write = true;
        a_config.shared_owner = owner;
        a_config.shared_stream_id = "participant/a";
        a_config.shared_shard_id = "shard-a";
        a_config.shared_codec_id =
            std::string(kParticipant2PCSharedWALCodec);
        WALManager a(a_config, WALTypeDomain::PARTICIPANT_2PC);
        EXPECT_THROW(
            (WALManager(a_config, WALTypeDomain::PARTICIPANT_2PC)),
            std::runtime_error);

        WALManagerConfig b_config = a_config;
        b_config.shared_stream_id = "participant/b";
        b_config.shared_shard_id = "shard-b";
        WALManager b(b_config, WALTypeDomain::PARTICIPANT_2PC);

        WALEntry commit;
        commit.type = WALEntryType::COMMIT_TX;
        commit.data = nlohmann::json::object();
        commit.transaction_id = "txn-a-1";
        const LSN a1 = a.append(commit);
        commit.transaction_id = "txn-b-1";
        const LSN b1 = b.append(commit);
        commit.transaction_id = "txn-a-2";
        const LSN a2 = a.append(commit);

        EXPECT_EQ(a1.offset, 2u);
        EXPECT_EQ(b1.offset, 3u);
        EXPECT_EQ(a2.offset, 4u);
        EXPECT_TRUE(a.read(a1).has_value());
        EXPECT_FALSE(a.read(b1).has_value());
        EXPECT_TRUE(b.read(b1).has_value());
        EXPECT_EQ(owner->lastSequence(), 4u);
        EXPECT_THROW(a.checkpoint(), std::runtime_error);
        EXPECT_THROW(a.truncate(a2), std::runtime_error);
    }

    auto reopened_result =
        WALManagerSharedOwner::open(shared_config);
    ASSERT_TRUE(reopened_result);
    auto reopened = std::move(*reopened_result);

    TwoPhaseCommitParticipant::Config participant_config;
    participant_config.shared_wal_owner = reopened;
    participant_config.sync_wal_writes = true;
    participant_config.shared_wal_stream_id = "participant/a";
    TwoPhaseCommitParticipant participant_a(
        "shard-a", participant_config);

    participant_config.shared_wal_stream_id = "participant/b";
    TwoPhaseCommitParticipant participant_b(
        "shard-b", participant_config);

    EXPECT_EQ(participant_a.getTransactionState("txn-a-1"),
              ParticipantTxnState::COMMITTED);
    EXPECT_EQ(participant_a.getTransactionState("txn-a-2"),
              ParticipantTxnState::COMMITTED);
    EXPECT_FALSE(participant_a.getTransactionState("txn-b-1").has_value());
    EXPECT_EQ(participant_b.getTransactionState("txn-b-1"),
              ParticipantTxnState::COMMITTED);
    EXPECT_FALSE(participant_b.getTransactionState("txn-a-1").has_value());
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedOwnerSerializesConcurrentParticipantAppends) {
    TemporaryWal directory;
    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = directory.path();
    shared_config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"},
        {"participant/b", std::string(kParticipant2PCSharedWALCodec), "shard-b"}
    };
    std::vector<uint64_t> sequences(100, 0);
    {
        auto owner_result = WALManagerSharedOwner::open(shared_config);
        ASSERT_TRUE(owner_result);
        auto owner = std::move(*owner_result);

        WALManagerConfig manager_config;
        manager_config.shared_owner = owner;
        manager_config.shared_stream_id = "participant/a";
        manager_config.shared_shard_id = "shard-a";
        manager_config.shared_codec_id =
            std::string(kParticipant2PCSharedWALCodec);
        WALManager a(manager_config, WALTypeDomain::PARTICIPANT_2PC);
        manager_config.shared_stream_id = "participant/b";
        manager_config.shared_shard_id = "shard-b";
        WALManager b(manager_config, WALTypeDomain::PARTICIPANT_2PC);

        auto append_range = [&sequences](WALManager& manager, size_t begin) {
            for (size_t i = begin; i < begin + 50; ++i) {
                WALEntry entry;
                entry.type = WALEntryType::COMMIT_TX;
                entry.transaction_id = "txn-" + std::to_string(i);
                entry.data = nlohmann::json::object();
                sequences[i] = manager.append(entry).offset;
            }
        };
        std::thread first(append_range, std::ref(a), 0);
        std::thread second(append_range, std::ref(b), 50);
        first.join();
        second.join();

        EXPECT_EQ(owner->lastSequence(), 101u);
    }
    auto sorted_sequences = sequences;
    std::sort(sorted_sequences.begin(), sorted_sequences.end());
    for (size_t index = 0; index < sorted_sequences.size(); ++index) {
        EXPECT_EQ(sorted_sequences[index], index + 2);
    }

    auto reopened_result =
        WALManagerSharedOwner::open(shared_config);
    ASSERT_TRUE(reopened_result);
    auto reopened = std::move(*reopened_result);
    for (const auto& stream : {"participant/a", "participant/b"}) {
        WALManagerConfig manager_config;
        manager_config.shared_owner = reopened;
        manager_config.shared_stream_id = stream;
        manager_config.shared_shard_id =
            std::string_view(stream) == "participant/a" ? "shard-a" : "shard-b";
        manager_config.shared_codec_id =
            std::string(kParticipant2PCSharedWALCodec);
        WALManager manager(manager_config, WALTypeDomain::PARTICIPANT_2PC);
        for (const auto& record : manager.readRange(LSN(1, 0))) {
            const auto suffix =
                std::stoull(record.transaction_id.substr(4));
            EXPECT_EQ(record.lsn.offset, sequences[suffix]);
            const auto point = manager.read(record.lsn);
            ASSERT_TRUE(point.has_value());
            EXPECT_EQ(point->lsn, record.lsn);
        }
    }
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedOwnerLiveCapacityMatchesStrictReopenLimits) {
    for (const auto limit_kind : {0, 1}) {
        SCOPED_TRACE(limit_kind);
        TemporaryWal directory;
        WALEntry entry;
        entry.type = WALEntryType::COMMIT_TX;
        entry.transaction_id = "bounded";
        entry.data = nlohmann::json::object();

        WALManagerSharedConfig shared_config;
        shared_config.wal_directory = directory.path();
        shared_config.streams = {
            {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"},
            {"participant/b", std::string(kParticipant2PCSharedWALCodec), "shard-b"}
        };
        if (limit_kind == 0) {
            // One durable manifest plus one user record.
            shared_config.max_recovery_records = 2;
        } else {
            const auto manifest_bytes =
                20u + 12u +
                std::string("participant/a").size() +
                kParticipant2PCSharedWALCodec.size() +
                std::string("shard-a").size() +
                12u +
                std::string("participant/b").size() +
                kParticipant2PCSharedWALCodec.size() +
                std::string("shard-b").size();
            shared_config.max_recovery_bytes =
                manifest_bytes + entry.size();
        }

        {
            auto owner_result =
                WALManagerSharedOwner::open(shared_config);
            ASSERT_TRUE(owner_result);
            auto owner = std::move(*owner_result);
            WALManagerConfig manager_config;
            manager_config.shared_owner = owner;
            manager_config.shared_stream_id = "participant/a";
            manager_config.shared_shard_id = "shard-a";
            manager_config.shared_codec_id =
                std::string(kParticipant2PCSharedWALCodec);
            WALManager manager(manager_config,
                               WALTypeDomain::PARTICIPANT_2PC);

            EXPECT_EQ(manager.append(entry).offset, 2u);
            entry.transaction_id = "must-not-commit";
            EXPECT_THROW(manager.append(entry), std::runtime_error);
            EXPECT_EQ(owner->lastSequence(), 2u);
            EXPECT_FALSE(manager.read(LSN(1, 3)).has_value());
        }

        auto reopened_result =
            WALManagerSharedOwner::open(shared_config);
        ASSERT_TRUE(reopened_result);
        auto reopened = std::move(*reopened_result);
        WALManagerConfig manager_config;
        manager_config.shared_owner = reopened;
        manager_config.shared_stream_id = "participant/a";
        manager_config.shared_shard_id = "shard-a";
        manager_config.shared_codec_id =
            std::string(kParticipant2PCSharedWALCodec);
        WALManager manager(manager_config, WALTypeDomain::PARTICIPANT_2PC);
        EXPECT_TRUE(manager.read(LSN(1, 2)).has_value());
        EXPECT_FALSE(manager.read(LSN(1, 3)).has_value());
    }
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     ConsumerRecoveryFailurePoisonsSharedOwner) {
    TemporaryWal directory;
    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = directory.path();
    shared_config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"},
        {"participant/b", std::string(kParticipant2PCSharedWALCodec), "shard-b"}
    };
    auto owner_result = WALManagerSharedOwner::open(shared_config);
    ASSERT_TRUE(owner_result);
    auto owner = std::move(*owner_result);

    WALManagerConfig config;
    config.shared_owner = owner;
    config.shared_stream_id = "participant/a";
    config.shared_shard_id = "shard-a";
    config.shared_codec_id =
        std::string(kParticipant2PCSharedWALCodec);
    auto a = std::make_unique<WALManager>(
        config, WALTypeDomain::PARTICIPANT_2PC);
    config.shared_stream_id = "participant/b";
    config.shared_shard_id = "shard-b";
    WALManager b(config, WALTypeDomain::PARTICIPANT_2PC);

    WALEntry entry;
    entry.type = WALEntryType::COMMIT_TX;
    entry.transaction_id = "must-recover";
    entry.data = nlohmann::json::object();
    (void)a->append(entry);

    // Releasing only a's lease models a consumer restart while b remains live.
    config.shared_stream_id = "participant/a";
    config.shared_shard_id = "shard-a";
    config.recovery_callback =
        [](const WALEntry&) { return false; };
    a.reset();
    EXPECT_THROW(
        WALManager(
            config, WALTypeDomain::PARTICIPANT_2PC),
        std::runtime_error);

    entry.transaction_id = "must-not-ack";
    EXPECT_THROW(b.append(entry), std::runtime_error);
    EXPECT_FALSE(b.hasCompleteRecoveryReplay());
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedManifestUsesCanonicalIdentityNotConfigurationOrder) {
    TemporaryWal directory;
    WALManagerSharedConfig config;
    config.wal_directory = directory.path();
    config.streams = {
        {"participant/b", std::string(kParticipant2PCSharedWALCodec), "shard-b"},
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    {
        auto owner = WALManagerSharedOwner::open(config);
        ASSERT_TRUE(owner);
        EXPECT_EQ((*owner)->lastSequence(), 1u);
    }

    std::reverse(config.streams.begin(), config.streams.end());
    auto reopened = WALManagerSharedOwner::open(config);
    ASSERT_TRUE(reopened);
    EXPECT_EQ((*reopened)->lastSequence(), 1u);
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedManifestBoundsRejectWithoutPhysicalPublication) {
    TemporaryWal directory;
    WALManagerSharedConfig config;
    config.wal_directory = directory.path();
    config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    config.max_manifest_bytes = 1;
    EXPECT_THROW(
        (void)WALManagerSharedOwner::open(config),
        std::invalid_argument);
    EXPECT_FALSE(std::filesystem::exists(
        std::filesystem::path(directory.path()) / "wal_000001.log"));

    config.max_manifest_bytes = 1024;
    config.max_recovery_records = 0;
    EXPECT_THROW(
        (void)WALManagerSharedOwner::open(config),
        std::invalid_argument);
    EXPECT_FALSE(std::filesystem::exists(
        std::filesystem::path(directory.path()) / "wal_000001.log"));
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     ManifestMayExceedLargestPerStreamEnvelopeAllocation) {
    TemporaryWal directory;
    WALManagerSharedConfig config;
    config.wal_directory = directory.path();
    config.max_entry_bytes = 64;
    config.max_manifest_bytes = 1024;
    for (size_t index = 0; index < 8; ++index) {
        config.streams.push_back({
            "stream-" + std::to_string(index),
            std::string(kParticipant2PCSharedWALCodec),
            "shard-" + std::to_string(index)
        });
    }

    {
        auto owner = WALManagerSharedOwner::open(config);
        ASSERT_TRUE(owner);
        EXPECT_EQ((*owner)->lastSequence(), 1u);
    }
    auto reopened = WALManagerSharedOwner::open(config);
    ASSERT_TRUE(reopened);
    EXPECT_EQ((*reopened)->lastSequence(), 1u);
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     ReopenPreservesManifestByteCapacityWithoutPoisoningOwner) {
    TemporaryWal directory;
    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = directory.path();
    shared_config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };

    WALEntry entry;
    entry.type = WALEntryType::COMMIT_TX;
    entry.transaction_id = "at-limit";
    entry.data = nlohmann::json::object();

    WALManagerConfig manager_config;
    manager_config.shared_stream_id = "participant/a";
    manager_config.shared_shard_id = "shard-a";
    manager_config.shared_codec_id =
        std::string(kParticipant2PCSharedWALCodec);

    {
        auto initial = WALManagerSharedOwner::open(shared_config);
        ASSERT_TRUE(initial);
        manager_config.shared_owner = std::move(*initial);
        WALManager manager(manager_config,
                           WALTypeDomain::PARTICIPANT_2PC);
        const auto appended = manager.append(entry);
        EXPECT_EQ(appended.offset, 2u);
    }
    manager_config.shared_owner.reset();

    uint64_t persisted_payload_bytes = 0;
    {
        themis::WALStorage::Config raw_config;
        raw_config.dir = shared_config.wal_directory;
        raw_config.max_key_bytes = 4096;
        raw_config.max_value_bytes =
            std::numeric_limits<uint32_t>::max();
        raw_config.reject_incomplete_tail = true;
        auto raw = themis::WALStorage::open(
            raw_config,
            [&persisted_payload_bytes](
                const themis::WALStorage::Entry& physical) {
                if (physical.key == "themis.shared_wal.manifest.v1") {
                    persisted_payload_bytes += physical.value.size();
                } else if (physical.key ==
                           "themis.shared_wal.entry.v2") {
                    constexpr size_t envelope_identity_bytes =
                        24 +
                        sizeof("participant/a") - 1 +
                        sizeof("themis.2pc-participant/v1") - 1 +
                        sizeof("shard-a") - 1;
                    if (physical.value.size() < envelope_identity_bytes) {
                        return false;
                    }
                    persisted_payload_bytes +=
                        physical.value.size() - envelope_identity_bytes;
                } else {
                    return false;
                }
                return true;
            });
        ASSERT_TRUE(raw) << raw.error().context();
    }
    ASSERT_GT(persisted_payload_bytes, entry.size());
    shared_config.max_recovery_bytes = persisted_payload_bytes;

    {
        auto reopened = WALManagerSharedOwner::open(shared_config);
        ASSERT_TRUE(reopened) << reopened.error().context();
        auto owner = std::move(*reopened);
        manager_config.shared_owner = owner;
        WALManager manager(manager_config,
                           WALTypeDomain::PARTICIPANT_2PC);
        entry.transaction_id = "must-not-append";
        EXPECT_THROW(manager.append(entry), std::runtime_error);
        EXPECT_FALSE(manager.read(LSN(1, 3)).has_value());
        EXPECT_TRUE(manager.hasCompleteRecoveryReplay());
        EXPECT_EQ(owner->lastSequence(), 2u);
    }
    manager_config.shared_owner.reset();

    auto reopened_again = WALManagerSharedOwner::open(shared_config);
    ASSERT_TRUE(reopened_again) << reopened_again.error().context();
    EXPECT_EQ((*reopened_again)->lastSequence(), 2u);
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedManifestRejectsMissingAdditionalOrReassignedStreams) {
    TemporaryWal directory;
    WALManagerSharedConfig config;
    config.wal_directory = directory.path();
    config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"},
        {"participant/b", std::string(kParticipant2PCSharedWALCodec), "shard-b"}
    };
    {
        auto owner = WALManagerSharedOwner::open(config);
        ASSERT_TRUE(owner);
    }

    auto missing = config;
    missing.streams.pop_back();
    EXPECT_FALSE(WALManagerSharedOwner::open(missing));

    auto additional = config;
    additional.streams.push_back(
        {"participant/c", std::string(kParticipant2PCSharedWALCodec), "shard-c"});
    EXPECT_FALSE(WALManagerSharedOwner::open(additional));

    auto reassigned = config;
    reassigned.streams.front().shard_id = "shard-c";
    EXPECT_FALSE(WALManagerSharedOwner::open(reassigned));
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedManifestRejectsCorruptionAndUnexpectedRecords) {
    TemporaryWal directory;
    WALManagerSharedConfig config;
    config.wal_directory = directory.path();
    config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    {
        auto owner = WALManagerSharedOwner::open(config);
        ASSERT_TRUE(owner);
    }

    const auto segment =
        std::filesystem::path(directory.path()) / "wal_000001.log";
    {
        std::fstream file(segment, std::ios::binary | std::ios::in |
                                       std::ios::out);
        ASSERT_TRUE(file);
        file.seekg(0, std::ios::end);
        const auto size = file.tellg();
        ASSERT_GT(size, 1);
        file.seekg(0, std::ios::beg);
        char byte = 0;
        file.read(&byte, 1);
        ASSERT_TRUE(file);
        byte ^= 1;
        file.seekp(0, std::ios::beg);
        file.write(&byte, 1);
    }
    EXPECT_FALSE(WALManagerSharedOwner::open(config));
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedManifestRejectsDuplicateManifest) {
    TemporaryWal directory;
    WALManagerSharedConfig config;
    config.wal_directory = directory.path();
    config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    {
        auto owner = WALManagerSharedOwner::open(config);
        ASSERT_TRUE(owner);
    }
    themis::WALStorage::Config storage_config;
    storage_config.dir = directory.path();
    storage_config.max_key_bytes = 4096;
    storage_config.max_value_bytes = 1024 * 1024;
    auto raw = themis::WALStorage::open(storage_config);
    ASSERT_TRUE(raw);
    auto appended = (*raw)->appendPut(
        "themis.shared_wal.manifest.v1", "unexpected");
    ASSERT_TRUE(appended);
    raw->reset();
    EXPECT_FALSE(WALManagerSharedOwner::open(config));
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedManifestRejectsMalformedInitialManifest) {
    TemporaryWal directory;
    themis::WALStorage::Config storage_config;
    storage_config.dir = directory.path();
    storage_config.max_key_bytes = 4096;
    storage_config.max_value_bytes = 1024;
    auto raw = themis::WALStorage::open(storage_config);
    ASSERT_TRUE(raw);
    auto appended = (*raw)->appendPut(
        "themis.shared_wal.manifest.v1", "not-a-versioned-manifest");
    ASSERT_TRUE(appended);
    raw->reset();

    WALManagerSharedConfig config;
    config.wal_directory = directory.path();
    config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    EXPECT_FALSE(WALManagerSharedOwner::open(config));
}

namespace {

std::vector<unsigned char> readFileBytes(
    const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("cannot open WAL fixture file");
    }
    return std::vector<unsigned char>(
        std::istreambuf_iterator<char>(input),
        std::istreambuf_iterator<char>());
}

void truncateLastCommitFooterPrefix(
    const std::filesystem::path& segment) {
    std::error_code error;
    const auto file_size =
        std::filesystem::file_size(segment, error);
    if (error) {
        throw std::filesystem::filesystem_error(
            "cannot determine WAL fixture size", segment, error);
    }
    constexpr uintmax_t kRemovedFooterBytes = 1;
    if (file_size <= kRemovedFooterBytes) {
        throw std::runtime_error("WAL fixture is too small to truncate footer");
    }
    std::filesystem::resize_file(
        segment, file_size - kRemovedFooterBytes, error);
    if (error) {
        throw std::filesystem::filesystem_error(
            "cannot truncate WAL fixture footer", segment, error);
    }
}

void expectStrictSharedReopenPreservesBytes(
    const WALManagerSharedConfig& config,
    const std::filesystem::path& segment,
    const std::vector<unsigned char>& expected_bytes) {
    for (int attempt = 0; attempt < 2; ++attempt) {
        SCOPED_TRACE(attempt);
        auto reopened =
            WALManagerSharedOwner::open(config);
        if (reopened) {
            ADD_FAILURE()
                << "strict shared recovery unexpectedly accepted a partial footer";
            reopened->reset();
        } else {
            EXPECT_FALSE(reopened.error().context().empty())
                << "failed strict recovery must provide an error context";
        }
        EXPECT_EQ(readFileBytes(segment), expected_bytes);
    }
}

}  // namespace

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     StrictRecoveryPreservesTruncatedInitialManifestFrame) {
    TemporaryWal directory;
    WALManagerSharedConfig config;
    config.wal_directory = directory.path();
    config.streams = {
        {"participant/a",
         std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };

    auto owner = WALManagerSharedOwner::open(config);
    ASSERT_TRUE(owner) << owner.error().context();
    owner->reset();

    const auto segment =
        std::filesystem::path(directory.path()) / "wal_000001.log";
    truncateLastCommitFooterPrefix(segment);
    const auto damaged_bytes = readFileBytes(segment);

    expectStrictSharedReopenPreservesBytes(
        config, segment, damaged_bytes);
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     StrictRecoveryPreservesTruncatedDataFrameAfterManifest) {
    TemporaryWal directory;
    WALManagerSharedConfig config;
    config.wal_directory = directory.path();
    config.streams = {
        {"participant/a",
         std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };

    {
        auto owner = WALManagerSharedOwner::open(config);
        ASSERT_TRUE(owner) << owner.error().context();

        WALManagerConfig manager_config;
        manager_config.shared_owner = std::move(*owner);
        manager_config.shared_stream_id = "participant/a";
        manager_config.shared_codec_id =
            std::string(kParticipant2PCSharedWALCodec);
        manager_config.shared_shard_id = "shard-a";
        WALManager manager(
            manager_config, WALTypeDomain::PARTICIPANT_2PC);

        WALEntry entry;
        entry.type = WALEntryType::COMMIT_TX;
        entry.transaction_id = "damaged-tail";
        entry.data = nlohmann::json::object();
        ASSERT_EQ(manager.append(entry).offset, 2u);
        manager_config.shared_owner.reset();
    }

    const auto segment =
        std::filesystem::path(directory.path()) / "wal_000001.log";
    truncateLastCommitFooterPrefix(segment);
    const auto damaged_bytes = readFileBytes(segment);

    expectStrictSharedReopenPreservesBytes(
        config, segment, damaged_bytes);
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedManifestRejectsOldPerStreamRegistrationFormat) {
    TemporaryWal directory;
    themis::WALStorage::Config storage_config;
    storage_config.dir = directory.path();
    storage_config.max_key_bytes = 4096;
    storage_config.max_value_bytes = 1024 * 1024;
    auto raw = themis::WALStorage::open(storage_config);
    ASSERT_TRUE(raw);
    auto appended = (*raw)->appendPut(
        "themis.shared_wal.registration.v2", "legacy-registration");
    ASSERT_TRUE(appended);
    raw->reset();

    WALManagerSharedConfig config;
    config.wal_directory = directory.path();
    config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    EXPECT_FALSE(WALManagerSharedOwner::open(config));
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     ParticipantCannotTakeOverPersistedShardStream) {
    TemporaryWal directory;
    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = directory.path();
    shared_config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    {
        auto owner_result =
            WALManagerSharedOwner::open(shared_config);
        ASSERT_TRUE(owner_result);
        auto owner = std::move(*owner_result);
        WALManagerConfig manager_config;
        manager_config.shared_owner = owner;
        manager_config.shared_stream_id = "participant/a";
        manager_config.shared_codec_id =
            std::string(kParticipant2PCSharedWALCodec);
        manager_config.shared_shard_id = "shard-a";
        WALManager manager(manager_config,
                           WALTypeDomain::PARTICIPANT_2PC);
        WALEntry commit;
        commit.type = WALEntryType::COMMIT_TX;
        commit.transaction_id = "a-only";
        commit.data = nlohmann::json::object();
        (void)manager.append(commit);
    }

    auto reopened_result =
        WALManagerSharedOwner::open(shared_config);
    ASSERT_TRUE(reopened_result);
    auto reopened = std::move(*reopened_result);
    {
        TwoPhaseCommitParticipant::Config rightful;
        rightful.shared_wal_owner = reopened;
        rightful.shared_wal_stream_id = "participant/a";
        TwoPhaseCommitParticipant participant_a("shard-a", rightful);
        EXPECT_EQ(participant_a.getTransactionState("a-only"),
                  ParticipantTxnState::COMMITTED);
        EXPECT_TRUE(participant_a.onCommit("a-only"));

        TwoPhaseCommitParticipant::Config takeover;
        takeover.shared_wal_owner = reopened;
        takeover.shared_wal_stream_id = "participant/a";
        EXPECT_THROW(
            TwoPhaseCommitParticipant("shard-b", takeover),
            std::invalid_argument);
        EXPECT_TRUE(reopened->lastSequence() >= 2u);
    }
    reopened.reset();

    auto reassigned_config = shared_config;
    reassigned_config.streams.front().shard_id = "shard-b";
    EXPECT_FALSE(WALManagerSharedOwner::open(reassigned_config));
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     EmptyStreamRegistrationPreventsLaterReassignment) {
    TemporaryWal directory;
    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = directory.path();
    shared_config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    {
        auto owner_result =
            WALManagerSharedOwner::open(shared_config);
        ASSERT_TRUE(owner_result);
        EXPECT_EQ((*owner_result)->lastSequence(), 1u);
    }

    shared_config.streams.front().shard_id = "shard-b";
    EXPECT_FALSE(WALManagerSharedOwner::open(shared_config));
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedAppendRejectsPayloadShardMismatchForEveryParticipantType) {
    TemporaryWal directory;
    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = directory.path();
    shared_config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    auto owner_result = WALManagerSharedOwner::open(shared_config);
    ASSERT_TRUE(owner_result);
    auto owner = std::move(*owner_result);
    WALManagerConfig manager_config;
    manager_config.shared_owner = owner;
    manager_config.shared_stream_id = "participant/a";
    manager_config.shared_codec_id =
        std::string(kParticipant2PCSharedWALCodec);
    manager_config.shared_shard_id = "shard-a";
    WALManager manager(manager_config, WALTypeDomain::PARTICIPANT_2PC);

    for (const auto type : {
             WALEntryType::PREPARE_TX,
             WALEntryType::COMMIT_INTENT,
             WALEntryType::COMMIT_TX,
             WALEntryType::ABORT_TX,
             WALEntryType::CHECKPOINT}) {
        SCOPED_TRACE(static_cast<unsigned>(type));
        WALEntry entry;
        entry.type = type;
        entry.transaction_id = "mismatched-shard";
        entry.data = {{"shard_id", "shard-b"}};
        EXPECT_THROW(manager.append(entry), std::runtime_error);
    }
    EXPECT_EQ(owner->lastSequence(), 1u);
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedOwnerRejectsUnknownPersistedIdentity) {
    TemporaryWal directory;
    WALManagerSharedConfig write_config;
    write_config.wal_directory = directory.path();
    write_config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"},
        {"participant/b", std::string(kParticipant2PCSharedWALCodec), "shard-b"}
    };

    {
        auto owner_result = WALManagerSharedOwner::open(write_config);
        ASSERT_TRUE(owner_result);
        auto owner = std::move(*owner_result);
        WALManagerConfig manager_config;
        manager_config.shared_owner = owner;
        manager_config.shared_stream_id = "participant/b";
        manager_config.shared_shard_id = "shard-b";
        manager_config.shared_codec_id =
            std::string(kParticipant2PCSharedWALCodec);
        WALManager manager(manager_config,
                           WALTypeDomain::PARTICIPANT_2PC);
        manager_config.shared_stream_id = "participant/a";
        manager_config.shared_shard_id = "shard-a";
        WALManager other(manager_config,
                         WALTypeDomain::PARTICIPANT_2PC);
        WALEntry entry;
        entry.type = WALEntryType::COMMIT_TX;
        entry.transaction_id = "foreign-stream";
        entry.data = nlohmann::json::object();
        (void)manager.append(entry);
        entry.transaction_id = "registered-stream";
        (void)other.append(entry);
    }

    auto wrong_codec_config = write_config;
    wrong_codec_config.streams[0].codec_id =
        "themis.2pc-participant/v2";
    EXPECT_THROW(
        (void)WALManagerSharedOwner::open(wrong_codec_config),
        std::invalid_argument);

    write_config.streams.resize(1);
    EXPECT_FALSE(WALManagerSharedOwner::open(write_config));
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedOwnerNeverInterpretsDedicatedUnmarkedWAL) {
    TemporaryWal directory;
    {
        WALManagerConfig dedicated;
        dedicated.wal_directory = directory.path();
        dedicated.sync_on_write = true;
        WALManager manager(dedicated, WALTypeDomain::PARTICIPANT_2PC);
        WALEntry entry;
        entry.type = WALEntryType::COMMIT_TX;
        entry.transaction_id = "legacy";
        entry.data = nlohmann::json::object();
        (void)manager.append(entry);
    }

    WALManagerSharedConfig shared;
    shared.wal_directory = directory.path();
    shared.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    EXPECT_FALSE(WALManagerSharedOwner::open(shared));
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     ParticipantRejectsAmbiguousSharedConfiguration) {
    TemporaryWal directory;
    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = directory.path();
    shared_config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    auto owner_result = WALManagerSharedOwner::open(shared_config);
    ASSERT_TRUE(owner_result);

    TwoPhaseCommitParticipant::Config config;
    config.wal_directory = directory.path();
    config.shared_wal_owner = std::move(*owner_result);
    config.shared_wal_stream_id = "participant/a";
    EXPECT_THROW(
        TwoPhaseCommitParticipant("shard-a", config),
        std::invalid_argument);
}

#if defined(__linux__) || defined(_WIN32)
TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedOwnerFailsClosedAfterDubiousFlush) {
    TemporaryWal directory;
    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = directory.path();
    shared_config.sync_on_write = false;
    shared_config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    auto owner_result = WALManagerSharedOwner::open(shared_config);
    ASSERT_TRUE(owner_result);
    auto owner = std::move(*owner_result);

    WALManagerConfig manager_config;
    manager_config.sync_on_write = false;
    manager_config.shared_owner = owner;
    manager_config.shared_stream_id = "participant/a";
    manager_config.shared_shard_id = "shard-a";
    manager_config.shared_codec_id =
        std::string(kParticipant2PCSharedWALCodec);
    WALManager manager(manager_config, WALTypeDomain::PARTICIPANT_2PC);

    WALEntry entry;
    entry.type = WALEntryType::COMMIT_TX;
    entry.transaction_id = "before-flush-fault";
    entry.data = nlohmann::json::object();
    (void)manager.append(entry);
    ScopedEnvironmentVariable fault(
        "THEMIS_TEST_WAL_FSYNC_FAIL_ONCE", "1");
    EXPECT_FALSE(manager.flushDurable());
    EXPECT_THROW(manager.append(entry), std::runtime_error);
}
#endif

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     InitialManifestFlushFailureBlocksPublicationWithAsyncPolicy) {
    TemporaryWal directory;
    ScopedEnvironmentVariable fault(
        "THEMIS_TEST_WAL_FSYNC_FAIL_ONCE", "1");
    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = directory.path();
    shared_config.sync_on_write = false;
    shared_config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    auto rejected = WALManagerSharedOwner::open(shared_config);
    ASSERT_FALSE(rejected);
    EXPECT_NE(rejected.error().context().find(
                  "cannot durably publish shared WAL manifest"),
              std::string::npos);
    EXPECT_TRUE(std::getenv("THEMIS_TEST_WAL_FSYNC_FAIL_ONCE") == nullptr ||
                std::string(std::getenv(
                    "THEMIS_TEST_WAL_FSYNC_FAIL_ONCE")).empty());

    // A later strict reopen may accept only if a complete valid manifest is
    // physically observable; it does not reinterpret or repair the failure.
    auto reopened = WALManagerSharedOwner::open(shared_config);
    ASSERT_TRUE(reopened) << reopened.error().context();
    EXPECT_EQ((*reopened)->lastSequence(), 1u);
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     ReopenFlushFailureBlocksOwnerPublication) {
    TemporaryWal directory;
    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = directory.path();
    shared_config.sync_on_write = false;
    shared_config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    {
        auto owner = WALManagerSharedOwner::open(shared_config);
        ASSERT_TRUE(owner);
    }

    ScopedEnvironmentVariable fault(
        "THEMIS_TEST_WAL_FSYNC_FAIL_ONCE", "1");
    auto rejected = WALManagerSharedOwner::open(shared_config);
    ASSERT_FALSE(rejected);
    EXPECT_NE(rejected.error().context().find(
                  "cannot durably publish shared WAL manifest"),
              std::string::npos);
    EXPECT_TRUE(std::getenv("THEMIS_TEST_WAL_FSYNC_FAIL_ONCE") == nullptr ||
                std::string(std::getenv(
                    "THEMIS_TEST_WAL_FSYNC_FAIL_ONCE")).empty());

    auto reopened = WALManagerSharedOwner::open(shared_config);
    ASSERT_TRUE(reopened) << reopened.error().context();
    EXPECT_EQ((*reopened)->lastSequence(), 1u);
}

#if defined(__linux__) || defined(_WIN32)
TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedOwnerFailsClosedAfterPartialWriteFault) {
    TemporaryWal directory;
    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = directory.path();
    shared_config.sync_on_write = false;
    shared_config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    {
        auto owner_result = WALManagerSharedOwner::open(shared_config);
        ASSERT_TRUE(owner_result);
        auto owner = std::move(*owner_result);

        WALManagerConfig manager_config;
        manager_config.sync_on_write = false;
        manager_config.shared_owner = owner;
        manager_config.shared_stream_id = "participant/a";
        manager_config.shared_shard_id = "shard-a";
        manager_config.shared_codec_id =
            std::string(kParticipant2PCSharedWALCodec);
        WALManager manager(
            manager_config, WALTypeDomain::PARTICIPANT_2PC);

        WALEntry entry;
        entry.type = WALEntryType::COMMIT_TX;
        entry.transaction_id = "partial-write";
        entry.data = nlohmann::json::object();
        ScopedEnvironmentVariable fault(
            "THEMIS_TEST_WAL_WRITE_FAIL_AFTER_HEADER_ONCE", "1");
        EXPECT_THROW(manager.append(entry), std::runtime_error);
        EXPECT_EQ(owner->lastSequence(), 1u);
        EXPECT_FALSE(manager.hasCompleteRecoveryReplay());
        EXPECT_THROW(manager.append(entry), std::runtime_error);
        EXPECT_EQ(owner->lastSequence(), 1u);
    }

    auto reopened_result = WALManagerSharedOwner::open(shared_config);
    ASSERT_TRUE(reopened_result) << reopened_result.error().context();
    auto reopened = std::move(*reopened_result);
    EXPECT_EQ(reopened->lastSequence(), 1u);

    WALManagerConfig recovered_config;
    recovered_config.sync_on_write = false;
    recovered_config.shared_owner = reopened;
    recovered_config.shared_stream_id = "participant/a";
    recovered_config.shared_shard_id = "shard-a";
    recovered_config.shared_codec_id =
        std::string(kParticipant2PCSharedWALCodec);
    WALManager recovered_manager(
        recovered_config, WALTypeDomain::PARTICIPANT_2PC);
    EXPECT_FALSE(recovered_manager.read(LSN(1, 2)).has_value());

    WALEntry retry;
    retry.type = WALEntryType::PREPARE_TX;
    retry.transaction_id = "after-partial-write";
    retry.data = {
        {"coordinator_shard", "coordinator-a"},
        {"shard_id", "shard-a"},
        {"vote", true},
        {"operations", nlohmann::json::array()}
    };
    EXPECT_EQ(recovered_manager.append(retry), LSN(1, 2));
    EXPECT_EQ(reopened->lastSequence(), 2u);
}
#endif

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedOwnerPoisonsOnExceptionAfterPhysicalAppend) {
#if !defined(THEMIS_TEST_BUILD)
    GTEST_SKIP() << "requires a test-isolated WALManager fault-injection build";
#endif
    TemporaryWal directory;
    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = directory.path();
    shared_config.sync_on_write = true;
    shared_config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    {
        auto owner_result = WALManagerSharedOwner::open(shared_config);
        ASSERT_TRUE(owner_result);
        auto owner = std::move(*owner_result);
        WALManagerConfig manager_config;
        manager_config.shared_owner = owner;
        manager_config.shared_stream_id = "participant/a";
        manager_config.shared_shard_id = "shard-a";
        manager_config.shared_codec_id =
            std::string(kParticipant2PCSharedWALCodec);
        WALManager manager(manager_config, WALTypeDomain::PARTICIPANT_2PC);

        WALEntry entry;
        entry.type = WALEntryType::COMMIT_TX;
        entry.transaction_id = "persisted-before-exception";
        entry.data = nlohmann::json::object();
        ScopedEnvironmentVariable fault(
            "THEMIS_TEST_WAL_THROW_AFTER_SHARED_APPEND_ONCE", "1");
        EXPECT_THROW(manager.append(entry), std::runtime_error);
        EXPECT_EQ(owner->lastSequence(), 2u);
        EXPECT_FALSE(manager.hasCompleteRecoveryReplay());
        EXPECT_THROW(manager.append(entry), std::runtime_error);
    }

    auto reopened_result =
        WALManagerSharedOwner::open(shared_config);
    ASSERT_TRUE(reopened_result);
    auto reopened = std::move(*reopened_result);
    WALManagerConfig manager_config;
    manager_config.shared_owner = reopened;
    manager_config.shared_stream_id = "participant/a";
    manager_config.shared_shard_id = "shard-a";
    manager_config.shared_codec_id =
        std::string(kParticipant2PCSharedWALCodec);
    WALManager manager(manager_config, WALTypeDomain::PARTICIPANT_2PC);
    const auto recovered = manager.read(LSN(1, 2));
    ASSERT_TRUE(recovered.has_value());
    EXPECT_EQ(recovered->transaction_id, "persisted-before-exception");
    EXPECT_EQ(recovered->lsn, LSN(1, 2));
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedOwnerPoisonBlocksCachedReadsAcrossConsumers) {
#if !defined(THEMIS_TEST_BUILD)
    GTEST_SKIP() << "requires a test-isolated WALManager fault-injection build";
#endif
    TemporaryWal directory;
    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = directory.path();
    shared_config.sync_on_write = true;
    shared_config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"},
        {"participant/b", std::string(kParticipant2PCSharedWALCodec), "shard-b"}
    };

    {
        auto owner_result = WALManagerSharedOwner::open(shared_config);
        ASSERT_TRUE(owner_result) << owner_result.error().context();
        auto owner = std::move(*owner_result);

        WALManagerConfig manager_a_config;
        manager_a_config.shared_owner = owner;
        manager_a_config.shared_stream_id = "participant/a";
        manager_a_config.shared_shard_id = "shard-a";
        manager_a_config.shared_codec_id =
            std::string(kParticipant2PCSharedWALCodec);
        WALManager manager_a(
            manager_a_config, WALTypeDomain::PARTICIPANT_2PC);

        WALManagerConfig manager_b_config;
        manager_b_config.shared_owner = owner;
        manager_b_config.shared_stream_id = "participant/b";
        manager_b_config.shared_shard_id = "shard-b";
        manager_b_config.shared_codec_id =
            std::string(kParticipant2PCSharedWALCodec);
        WALManager manager_b(
            manager_b_config, WALTypeDomain::PARTICIPANT_2PC);

        WALEntry cached_entry;
        cached_entry.type = WALEntryType::COMMIT_TX;
        cached_entry.transaction_id = "cached-before-owner-poison";
        cached_entry.data = nlohmann::json::object();
        ASSERT_EQ(manager_b.append(cached_entry), LSN(1, 2));
        ASSERT_EQ(manager_b.readRange(LSN(1, 2)).size(), 1u);

        WALEntry uncertain_entry;
        uncertain_entry.type = WALEntryType::COMMIT_TX;
        uncertain_entry.transaction_id = "owner-poison";
        uncertain_entry.data = nlohmann::json::object();
        {
            ScopedEnvironmentVariable fault(
                "THEMIS_TEST_WAL_THROW_AFTER_SHARED_APPEND_ONCE", "1");
            EXPECT_THROW(manager_a.append(uncertain_entry), std::runtime_error);
        }

        EXPECT_EQ(owner->lastSequence(), 3u);
        EXPECT_FALSE(manager_b.hasCompleteRecoveryReplay());
        EXPECT_THROW(
            manager_b.readRange(LSN(1, 2)), std::runtime_error);
        EXPECT_THROW(manager_b.read(LSN(1, 2)), std::runtime_error);
    }

    auto reopened_result = WALManagerSharedOwner::open(shared_config);
    ASSERT_TRUE(reopened_result) << reopened_result.error().context();
    auto reopened_owner = std::move(*reopened_result);
    WALManagerConfig recovered_config;
    recovered_config.shared_owner = reopened_owner;
    recovered_config.shared_stream_id = "participant/b";
    recovered_config.shared_shard_id = "shard-b";
    recovered_config.shared_codec_id =
        std::string(kParticipant2PCSharedWALCodec);
    WALManager recovered_manager(
        recovered_config, WALTypeDomain::PARTICIPANT_2PC);
    const auto recovered = recovered_manager.read(LSN(1, 2));
    ASSERT_TRUE(recovered.has_value());
    EXPECT_EQ(recovered->transaction_id, "cached-before-owner-poison");
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     ManagerPublicationExceptionPoisonsSharedOwner) {
#if !defined(THEMIS_TEST_BUILD)
    GTEST_SKIP() << "requires a test-isolated WALManager fault-injection build";
#endif
    TemporaryWal directory;
    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = directory.path();
    shared_config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"},
        {"participant/b", std::string(kParticipant2PCSharedWALCodec), "shard-b"}
    };
    {
        auto owner_result = WALManagerSharedOwner::open(shared_config);
        ASSERT_TRUE(owner_result);
        auto owner = std::move(*owner_result);
        WALManagerConfig manager_config;
        manager_config.shared_owner = owner;
        manager_config.shared_stream_id = "participant/a";
        manager_config.shared_codec_id =
            std::string(kParticipant2PCSharedWALCodec);
        manager_config.shared_shard_id = "shard-a";
        WALManager manager(manager_config, WALTypeDomain::PARTICIPANT_2PC);
        manager_config.shared_stream_id = "participant/b";
        manager_config.shared_shard_id = "shard-b";
        WALManager other(manager_config, WALTypeDomain::PARTICIPANT_2PC);

        WALEntry entry;
        entry.type = WALEntryType::COMMIT_TX;
        entry.transaction_id = "publication-failed";
        entry.data = nlohmann::json::object();
        ScopedEnvironmentVariable fault(
            "THEMIS_TEST_WAL_THROW_AFTER_SHARED_MANAGER_APPEND_ONCE", "1");
        EXPECT_THROW(manager.append(entry), std::runtime_error);
        EXPECT_EQ(owner->lastSequence(), 2u);
        EXPECT_THROW(manager.read(LSN(1, 2)), std::runtime_error);
        EXPECT_FALSE(manager.hasCompleteRecoveryReplay());
        EXPECT_THROW(manager.append(entry), std::runtime_error);
        entry.transaction_id = "other-must-not-ack";
        EXPECT_THROW(other.append(entry), std::runtime_error);
    }

    auto reopened_result =
        WALManagerSharedOwner::open(shared_config);
    ASSERT_TRUE(reopened_result);
    auto reopened = std::move(*reopened_result);
    WALManagerConfig manager_config;
    manager_config.shared_owner = reopened;
    manager_config.shared_stream_id = "participant/a";
    manager_config.shared_codec_id =
        std::string(kParticipant2PCSharedWALCodec);
    manager_config.shared_shard_id = "shard-a";
    WALManager manager(manager_config, WALTypeDomain::PARTICIPANT_2PC);
    const auto recovered = manager.read(LSN(1, 2));
    ASSERT_TRUE(recovered.has_value());
    EXPECT_EQ(recovered->transaction_id, "publication-failed");
}

#if defined(__linux__) || defined(_WIN32)
TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedOwnerInvalidatesOtherConsumersDurabilityMarker) {
    TemporaryWal directory;
    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = directory.path();
    shared_config.sync_on_write = true;
    shared_config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"},
        {"participant/b", std::string(kParticipant2PCSharedWALCodec), "shard-b"}
    };
    {
        auto owner_result = WALManagerSharedOwner::open(shared_config);
        ASSERT_TRUE(owner_result);
        auto owner = std::move(*owner_result);

        WALManagerConfig manager_config;
        manager_config.shared_owner = owner;
        manager_config.shared_stream_id = "participant/a";
        manager_config.shared_shard_id = "shard-a";
        manager_config.shared_codec_id =
            std::string(kParticipant2PCSharedWALCodec);
        WALManager a(manager_config, WALTypeDomain::PARTICIPANT_2PC);
        manager_config.shared_stream_id = "participant/b";
        manager_config.shared_shard_id = "shard-b";
        WALManager b(manager_config, WALTypeDomain::PARTICIPANT_2PC);

        WALEntry entry;
        entry.type = WALEntryType::COMMIT_TX;
        entry.transaction_id = "confirmed-a";
        entry.data = nlohmann::json::object();
        (void)a.append(entry);
        ASSERT_TRUE(a.flushDurable());

        ScopedEnvironmentVariable fault(
            "THEMIS_TEST_WAL_FSYNC_FAIL_ONCE", "1");
        entry.transaction_id = "uncertain-b";
        EXPECT_THROW(b.append(entry), std::runtime_error);
        EXPECT_EQ(owner->lastSequence(), 3u);
        EXPECT_FALSE(a.flushDurable());
        EXPECT_THROW(a.append(entry), std::runtime_error);
    }

    auto reopened_result = WALManagerSharedOwner::open(shared_config);
    ASSERT_TRUE(reopened_result) << reopened_result.error().context();
    auto reopened = std::move(*reopened_result);
    EXPECT_EQ(reopened->lastSequence(), 3u);

    WALManagerConfig recovered_config;
    recovered_config.shared_owner = reopened;
    recovered_config.shared_stream_id = "participant/a";
    recovered_config.shared_shard_id = "shard-a";
    recovered_config.shared_codec_id =
        std::string(kParticipant2PCSharedWALCodec);
    WALManager recovered_a(
        recovered_config, WALTypeDomain::PARTICIPANT_2PC);
    const auto confirmed = recovered_a.read(LSN(1, 2));
    ASSERT_TRUE(confirmed.has_value());
    EXPECT_EQ(confirmed->transaction_id, "confirmed-a");

    recovered_config.shared_stream_id = "participant/b";
    recovered_config.shared_shard_id = "shard-b";
    WALManager recovered_b(
        recovered_config, WALTypeDomain::PARTICIPANT_2PC);
    const auto uncertain = recovered_b.read(LSN(1, 3));
    ASSERT_TRUE(uncertain.has_value());
    EXPECT_EQ(uncertain->transaction_id, "uncertain-b");
}
#endif

#if defined(_WIN32)
TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedThreeDomainsRecoverAfterWindowsProcessTermination) {
    // Process-crash evidence only at the fully acknowledged mixed-domain commit
    // boundary. This does not cover interruption inside write/fsync/rotation,
    // power loss, quorum, production startup, or database apply.
    TemporaryWal directory;
    auto child = startSharedWalWriter(
        directory.path(), "--shared-coordinator-process-writer");

    std::string marker;
    ASSERT_TRUE(child.readMarker(marker)) << "mixed-domain ACK marker timed out";
    ASSERT_EQ(marker, "ACK mixed coord-process process-coordinator-txn 8 424242");

    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = directory.path();
    shared_config.segment_size = 512;
    shared_config.sync_on_write = true;
    shared_config.streams = {
        {"coordinator",
         std::string(kCoordinator2PCSharedWALCodec), "coord-process"},
        {"metadata",
         std::string(kMetadataSharedWALCodec), "metadata-process"},
        {"participant",
         std::string(kParticipant2PCSharedWALCodec), "shard-process"}
    };
    EXPECT_FALSE(WALManagerSharedOwner::open(shared_config))
        << "the live child must retain exclusive WAL-directory ownership";

    ASSERT_TRUE(child.terminateAndReap())
        << "failed to terminate and reap the coordinator writer";

    auto owner_result = WALManagerSharedOwner::open(shared_config);
    ASSERT_TRUE(owner_result) << owner_result.error().context();
    auto owner = std::move(*owner_result);
    EXPECT_EQ(owner->lastSequence(), 8u);
    EXPECT_GE(owner->segmentCount(), 2u);

    {
        WALManagerConfig coordinator_wal_config;
        coordinator_wal_config.shared_owner = owner;
        coordinator_wal_config.shared_stream_id = "coordinator";
        coordinator_wal_config.shared_codec_id =
            std::string(kCoordinator2PCSharedWALCodec);
        coordinator_wal_config.shared_shard_id = "coord-process";
        WALManager coordinator_wal(
            coordinator_wal_config, WALTypeDomain::COORDINATOR_2PC);

        const auto begin = coordinator_wal.read(LSN(1, 3));
        const auto decision = coordinator_wal.read(LSN(1, 5));
        const auto completion = coordinator_wal.read(LSN(1, 8));
        ASSERT_TRUE(begin.has_value());
        ASSERT_TRUE(decision.has_value());
        ASSERT_TRUE(completion.has_value());
        const auto history = coordinator_wal.readRange(LSN(1, 0));
        ASSERT_EQ(history.size(), 3u);
        EXPECT_EQ(history[0].lsn, LSN(1, 3));
        EXPECT_EQ(history[1].lsn, LSN(1, 5));
        EXPECT_EQ(history[2].lsn, LSN(1, 8));
        EXPECT_EQ(begin->lsn, LSN(1, 3));
        EXPECT_EQ(begin->type, WALEntryType::BEGIN_TX);
        EXPECT_EQ(begin->transaction_id, "process-coordinator-txn");
        EXPECT_EQ(begin->data.at("coordinator_id"), "coord-process");
        EXPECT_EQ(begin->data.at("shards"),
                  nlohmann::json::array({"shard-process"}));
        EXPECT_EQ(decision->lsn, LSN(1, 5));
        EXPECT_EQ(decision->type, WALEntryType::COMMIT_TX);
        EXPECT_EQ(decision->transaction_id, "process-coordinator-txn");
        EXPECT_EQ(decision->data.at("coordinator_id"), "coord-process");
        EXPECT_EQ(decision->data.at("phase"), "decision");
        EXPECT_EQ(decision->data.at("decision"), "commit");
        EXPECT_EQ(decision->data.at("commit_timestamp_ns"), 424242);
        EXPECT_EQ(completion->lsn, LSN(1, 8));
        EXPECT_EQ(completion->type, WALEntryType::COMMIT_TX);
        EXPECT_EQ(completion->transaction_id, "process-coordinator-txn");
        EXPECT_EQ(completion->data.at("coordinator_id"), "coord-process");
        EXPECT_EQ(completion->data.at("phase"), "complete");
        EXPECT_FALSE(coordinator_wal.read(LSN(1, 2)).has_value());
        EXPECT_FALSE(coordinator_wal.read(LSN(1, 4)).has_value());
        EXPECT_FALSE(coordinator_wal.read(LSN(1, 6)).has_value());
        EXPECT_FALSE(coordinator_wal.read(LSN(1, 7)).has_value());
        EXPECT_TRUE(coordinator_wal.hasCompleteRecoveryReplay());
    }

    {
        WALManagerConfig participant_wal_config;
        participant_wal_config.shared_owner = owner;
        participant_wal_config.shared_stream_id = "participant";
        participant_wal_config.shared_codec_id =
            std::string(kParticipant2PCSharedWALCodec);
        participant_wal_config.shared_shard_id = "shard-process";
        WALManager participant_wal(
            participant_wal_config, WALTypeDomain::PARTICIPANT_2PC);

        const auto prepare = participant_wal.read(LSN(1, 4));
        const auto intent = participant_wal.read(LSN(1, 6));
        const auto commit = participant_wal.read(LSN(1, 7));
        ASSERT_TRUE(prepare.has_value());
        ASSERT_TRUE(intent.has_value());
        ASSERT_TRUE(commit.has_value());
        const auto history = participant_wal.readRange(LSN(1, 0));
        ASSERT_EQ(history.size(), 3u);
        EXPECT_EQ(history[0].lsn, LSN(1, 4));
        EXPECT_EQ(history[1].lsn, LSN(1, 6));
        EXPECT_EQ(history[2].lsn, LSN(1, 7));
        EXPECT_EQ(prepare->type, WALEntryType::PREPARE_TX);
        EXPECT_EQ(prepare->transaction_id, "process-coordinator-txn");
        EXPECT_EQ(prepare->data.at("vote"), true);
        EXPECT_EQ(prepare->data.at("coordinator_shard"), "coord-process");
        EXPECT_EQ(prepare->data.at("operations"),
                  nlohmann::json::array(
                      {nlohmann::json{{"put", "process-key"}}}));
        EXPECT_EQ(intent->type, WALEntryType::COMMIT_INTENT);
        EXPECT_EQ(intent->data.at("commit_timestamp"), 424242);
        EXPECT_EQ(commit->type, WALEntryType::COMMIT_TX);
        EXPECT_EQ(commit->data.at("commit_timestamp"), 424242);
        EXPECT_FALSE(participant_wal.read(LSN(1, 2)).has_value());
        EXPECT_FALSE(participant_wal.read(LSN(1, 3)).has_value());
        EXPECT_FALSE(participant_wal.read(LSN(1, 5)).has_value());
        EXPECT_FALSE(participant_wal.read(LSN(1, 8)).has_value());
        EXPECT_TRUE(participant_wal.hasCompleteRecoveryReplay());
    }

    {
        themisdb::sharding::MetadataWALConfig metadata_config;
        metadata_config.shared_wal_owner = owner;
        metadata_config.shared_wal_stream_id = "metadata";
        metadata_config.shard_id = "metadata-process";
        metadata_config.snapshot_directory =
            (std::filesystem::path(directory.path()) /
             "metadata-snapshots")
                .string();
        metadata_config.sync_on_write = true;
        metadata_config.wal_directory.clear();
        themisdb::sharding::MetadataWAL metadata(metadata_config);
        std::vector<themisdb::sharding::MetadataWALEntry> replayed;
        ASSERT_TRUE(metadata.initialize(
            [&replayed](const themisdb::sharding::MetadataWALEntry& entry) {
                replayed.push_back(entry);
            }));
        ASSERT_EQ(replayed.size(), 1u);
        EXPECT_EQ(replayed[0].lsn, LSN(1, 2));
        EXPECT_EQ(
            replayed[0].type,
            themisdb::sharding::MetadataWALEntryType::PUT);
        EXPECT_EQ(
            replayed[0].partition,
            themisdb::sharding::MetadataPartitionKey::SCHEMA);
        EXPECT_EQ(replayed[0].key, "process-schema");
        const auto expected_metadata_value =
            nlohmann::json{
                {"columns", nlohmann::json::array({"id", "name"})}};
        EXPECT_EQ(replayed[0].value, expected_metadata_value);
        EXPECT_EQ(replayed[0].version, 7u);
        const auto entries = metadata.readEntries(LSN(1, 0));
        ASSERT_EQ(entries.size(), 1u);
        EXPECT_EQ(entries[0].lsn, replayed[0].lsn);
        EXPECT_EQ(entries[0].type, replayed[0].type);
        EXPECT_EQ(entries[0].timestamp, replayed[0].timestamp);
        EXPECT_EQ(entries[0].partition, replayed[0].partition);
        EXPECT_EQ(entries[0].key, replayed[0].key);
        EXPECT_EQ(entries[0].value, replayed[0].value);
        EXPECT_EQ(entries[0].version, replayed[0].version);
    }

    {
        TwoPhaseCommitCoordinator::Config coordinator_config;
        coordinator_config.shared_wal_owner = owner;
        coordinator_config.shared_wal_stream_id = "coordinator";
        coordinator_config.sync_wal_writes = true;
        TwoPhaseCommitCoordinator coordinator(
            "coord-process", coordinator_config);
        EXPECT_EQ(coordinator.getTransactionState("process-coordinator-txn"),
                  CoordinatorTxnState::COMPLETED);
        EXPECT_EQ(coordinator.getTransactionDecision("process-coordinator-txn"),
                  true);
        const auto recovered =
            coordinator.getTransactionRecord("process-coordinator-txn");
        ASSERT_TRUE(recovered.has_value());
        EXPECT_EQ(recovered->participant_shards,
                  std::vector<std::string>({"shard-process"}));
        EXPECT_EQ(recovered->commit_timestamp_ns,
                  std::optional<int64_t>{424242});
        EXPECT_TRUE(coordinator.isReady());

        TwoPhaseCommitParticipant::Config participant_config;
        participant_config.shared_wal_owner = owner;
        participant_config.shared_wal_stream_id = "participant";
        participant_config.sync_wal_writes = true;
        EpochFencingConfig fencing_config;
        fencing_config.shard_id = "shard-process";
        fencing_config.node_id = "coord-process";
        fencing_config.auto_stonith = false;
        participant_config.fencing_manager =
            std::make_shared<EpochFencingManager>(fencing_config);
        TwoPhaseCommitParticipant recovered_participant(
            "shard-process", participant_config);
        EXPECT_EQ(
            recovered_participant.getTransactionState(
                "process-coordinator-txn"),
            ParticipantTxnState::COMMITTED);
    }

    owner.reset();
    auto lock_released = WALManagerSharedOwner::open(shared_config);
    ASSERT_TRUE(lock_released) << lock_released.error().context();
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedWalRecoversTwoStreamsAfterWindowsProcessTermination) {
    // Process-crash evidence only at ACK boundaries. This test does not cover
    // interruption inside write/fsync, power loss, Raft quorum, network
    // replication, or database apply.
    TemporaryWal directory;
    auto child = startSharedWalWriter(directory.path());

    std::string marker;
    ASSERT_TRUE(child.readMarker(marker)) << "first child marker timed out";
    EXPECT_EQ(marker, "ACK participant/a shard-a process-txn-a-1 2");
    ASSERT_TRUE(child.readMarker(marker)) << "second child marker timed out";
    EXPECT_EQ(marker, "ACK participant/b shard-b process-txn-b-1 3");
    ASSERT_TRUE(child.readMarker(marker)) << "third child marker timed out";
    EXPECT_EQ(marker, "ACK participant/a shard-a process-txn-a-2 4");
    ASSERT_TRUE(child.readMarker(marker)) << "ready child marker timed out";
    EXPECT_EQ(marker, "READY 4");

    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = directory.path();
    shared_config.sync_on_write = true;
    shared_config.streams = {
        {"participant/a",
         std::string(kParticipant2PCSharedWALCodec), "shard-a"},
        {"participant/b",
         std::string(kParticipant2PCSharedWALCodec), "shard-b"}
    };
    auto locked_reopen = WALManagerSharedOwner::open(shared_config);
    EXPECT_FALSE(locked_reopen)
        << "a live writer process must retain exclusive directory ownership";

    ASSERT_TRUE(child.terminateAndReap())
        << "failed to terminate and reap exactly the started child handle";

    auto owner_result = WALManagerSharedOwner::open(shared_config);
    ASSERT_TRUE(owner_result) << owner_result.error().context();
    auto owner = std::move(*owner_result);
    EXPECT_EQ(owner->lastSequence(), 4u);

    {
        WALManagerConfig a_config;
        a_config.shared_owner = owner;
        a_config.shared_stream_id = "participant/a";
        a_config.shared_codec_id =
            std::string(kParticipant2PCSharedWALCodec);
        a_config.shared_shard_id = "shard-a";
        WALManager a(a_config, WALTypeDomain::PARTICIPANT_2PC);

        WALManagerConfig b_config = a_config;
        b_config.shared_stream_id = "participant/b";
        b_config.shared_shard_id = "shard-b";
        WALManager b(b_config, WALTypeDomain::PARTICIPANT_2PC);

        const auto a1 = a.read(LSN(1, 2));
        const auto a2 = a.read(LSN(1, 4));
        const auto b1 = b.read(LSN(1, 3));
        ASSERT_TRUE(a1.has_value());
        ASSERT_TRUE(a2.has_value());
        ASSERT_TRUE(b1.has_value());
        EXPECT_EQ(a1->transaction_id, "process-txn-a-1");
        EXPECT_EQ(a2->transaction_id, "process-txn-a-2");
        EXPECT_EQ(b1->transaction_id, "process-txn-b-1");
        EXPECT_EQ(a1->lsn, LSN(1, 2));
        EXPECT_EQ(a2->lsn, LSN(1, 4));
        EXPECT_EQ(b1->lsn, LSN(1, 3));
        EXPECT_FALSE(a.read(LSN(1, 3)).has_value());
        EXPECT_FALSE(b.read(LSN(1, 2)).has_value());
        EXPECT_FALSE(b.read(LSN(1, 4)).has_value());
        EXPECT_TRUE(a.hasCompleteRecoveryReplay());
        EXPECT_TRUE(b.hasCompleteRecoveryReplay());
    }

    owner.reset();
    auto lock_released = WALManagerSharedOwner::open(shared_config);
    ASSERT_TRUE(lock_released) << lock_released.error().context();

    lock_released->reset();
    auto repeated_reopen = WALManagerSharedOwner::open(shared_config);
    EXPECT_TRUE(repeated_reopen) << repeated_reopen.error().context();
}
#endif

#if defined(__linux__)
int runFreshProcessWorker(const char* directory, bool valid) {
    TwoPhaseCommitParticipant::Config config;
    config.wal_directory = directory;
    try {
        TwoPhaseCommitParticipant participant("shard", config);
        if (!valid || participant.getTransactionState("txn") !=
                          ParticipantTxnState::COMMITTED) {
            std::cerr << "unexpected participant recovery result\n";
            return EXIT_FAILURE;
        }
    } catch (const std::runtime_error& error) {
        if (valid || std::string(error.what()).find(
                         "invalid participant COMMIT WAL timestamp for txn") ==
                         std::string::npos) {
            std::cerr << "unexpected participant recovery error: " << error.what() << '\n';
            return EXIT_FAILURE;
        }
    }
    return EXIT_SUCCESS;
}

int runSharedManifestWorker(const char* directory) {
    WALManagerSharedConfig config;
    config.wal_directory = directory;
    config.sync_on_write = false;
    config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    auto owner = WALManagerSharedOwner::open(config);
    if (!owner || (*owner)->lastSequence() != 1) {
        return EXIT_FAILURE;
    }
    // open() explicitly flushed the manifest. Simulate abrupt process death
    // after publication would have become possible but before normal unwind.
    _exit(EXIT_SUCCESS);
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     AbruptExitAfterManifestPublicationReopensOneRecord) {
    TemporaryWal directory;
    const pid_t child = fork();
    ASSERT_GE(child, 0);
    if (child == 0) {
        execl("/proc/self/exe", "participant-wal-test",
              "--participant-shared-manifest-worker",
              directory.path().c_str(), static_cast<char*>(nullptr));
        _exit(127);
    }
    int status = 0;
    pid_t finished;
    do {
        finished = waitpid(child, &status, 0);
    } while (finished < 0 && errno == EINTR);
    ASSERT_EQ(finished, child);
    ASSERT_TRUE(WIFEXITED(status));
    ASSERT_EQ(WEXITSTATUS(status), 0);

    WALManagerSharedConfig config;
    config.wal_directory = directory.path();
    config.sync_on_write = false;
    config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    auto owner = WALManagerSharedOwner::open(config);
    ASSERT_TRUE(owner);
    EXPECT_EQ((*owner)->lastSequence(), 1u);
}

TEST(TwoPhaseCommitParticipantWalTimestampTest, FreshProcessRejectsCorruptCommit) {
    using json = nlohmann::json;
    for (const auto& test : std::vector<std::pair<std::optional<json>, bool>>{
             {json(12.75), false},
             {std::nullopt, true},
             {json(1), true},
             {json((std::numeric_limits<int64_t>::max)()), true}}) {
        SCOPED_TRACE(test.first ? test.first->dump() : "missing");
        TemporaryWal directory;
        persistCommit(directory.path(), test.first);
        const auto wal_path = directory.path();
        const pid_t child = fork();
        ASSERT_GE(child, 0);
        if (child == 0) {
            execl("/proc/self/exe", "participant-wal-test",
                  "--participant-wal-worker", wal_path.c_str(),
                  test.second ? "1" : "0", static_cast<char*>(nullptr));
            _exit(127);
        }
        int status = 0;
        pid_t finished;
        do {
            finished = waitpid(child, &status, 0);
        } while (finished < 0 && errno == EINTR);
        ASSERT_EQ(finished, child);
        ASSERT_TRUE(WIFEXITED(status));
        EXPECT_EQ(WEXITSTATUS(status), 0);
    }
}
#endif

} // namespace

int main(int argc, char** argv) {
    g_executable_path = std::filesystem::absolute(argv[0]).string();
#if defined(_WIN32)
    if (argc == 4 &&
        std::string(argv[1]) == "--shared-wal-process-writer") {
        try {
            return runWindowsSharedWalWriter(
                argv[2], parseWindowsHandle(argv[3]));
        } catch (const std::exception& error) {
            std::cerr << "shared WAL process writer: "
                      << error.what() << '\n';
            return 14;
        }
    }
    if (argc == 4 &&
        std::string(argv[1]) == "--shared-coordinator-process-writer") {
        try {
            return runWindowsSharedCoordinatorWriter(
                argv[2], parseWindowsHandle(argv[3]));
        } catch (const std::exception& error) {
            std::cerr << "shared coordinator process writer: "
                      << error.what() << '\n';
            return 23;
        }
    }
#endif
#if defined(__linux__)
    if (argc == 3 &&
        std::string(argv[1]) == "--participant-shared-manifest-worker") {
        return runSharedManifestWorker(argv[2]);
    }
    if (argc == 4 && std::string(argv[1]) == "--participant-wal-worker") {
        return runFreshProcessWorker(argv[2], std::string(argv[3]) == "1");
    }
#endif
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
