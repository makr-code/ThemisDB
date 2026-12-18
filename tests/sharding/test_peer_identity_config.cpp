/**
 * @file test_peer_identity_config.cpp
 * @brief Focused fail-closed tests for the Phase A/I1 ownership contract.
 */

#include "sharding/raft_shard_manager.h"
#include "sharding/raft_storage_ownership.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#else
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {

using namespace themis::sharding;
using themisdb::sharding::RaftShardManager;

std::string canonicalPath(std::filesystem::path path) {
    std::filesystem::create_directories(path);
    auto value = std::filesystem::canonical(path).generic_string();
#if defined(_WIN32)
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char byte) {
                       return static_cast<char>(std::tolower(byte));
                   });
#endif
    return value;
}

std::string ownershipRootForTest(
    const RaftStorageOwnershipRecord& record,
    RaftStorageRootRole role) {
    const auto root = std::find_if(
        record.roots.begin(), record.roots.end(),
        [role](const auto& candidate) {
            return candidate.role == role;
        });
    if (root == record.roots.end()) {
        throw std::runtime_error("test ownership root is missing");
    }
    return root->canonical_path;
}

class TemporaryOwnershipRoots {
public:
    TemporaryOwnershipRoots()
        : base_(std::filesystem::temp_directory_path() /
                ("themis-raft-fence-" + std::to_string(
                    std::chrono::steady_clock::now().time_since_epoch().count()))) {
        std::filesystem::create_directories(base_);
    }

    ~TemporaryOwnershipRoots() {
        std::error_code ignored;
        std::filesystem::remove_all(base_, ignored);
    }

    RaftStorageOwnershipRecord record() const {
        return {
            kRaftStorageOwnershipVersion,
            DataShardId{"placement-a"},
            RaftGroupId{"group-a"},
            RaftStorageNodeId{"node-a"},
            RaidGroupId{"raid-a"},
            DatabaseGeneration{"generation-a"},
            LocalStorageInstanceId{"storage-a"},
            {
                {RaftStorageRootRole::Database, canonicalPath(base_ / "db")},
                {RaftStorageRootRole::DatabaseWal,
                 canonicalPath(base_ / "wal")},
                {RaftStorageRootRole::SecondaryIndexes,
                 canonicalPath(base_ / "index")},
                {RaftStorageRootRole::RaftJournal,
                 canonicalPath(base_ / "raft")},
                {RaftStorageRootRole::RaftSnapshots,
                 canonicalPath(base_ / "snapshots")},
                {RaftStorageRootRole::RecoveryStaging,
                 canonicalPath(base_ / "recovery")},
            },
            {TrustPolicyIdentity{"trust-a"}, 1},
            AuthorizedRaftGenesis{
                OwnershipAuthorizationId{"genesis-a"}},
        };
    }

    [[nodiscard]] const std::filesystem::path& base() const noexcept {
        return base_;
    }

private:
    std::filesystem::path base_;
};

class TestOwnershipAuthority final
    : public IRaftStorageOwnershipAuthority {
public:
    enum class Result {
        Proof,
        Throw,
        Denied,
        ExpiredProof,
        ShortProof,
    };

    explicit TestOwnershipAuthority(Result result = Result::Proof)
        : result_(result) {}

    RaftStorageOwnershipFenceProof authorizeFence(
        const RaftStorageOwnershipRecord& record,
        const RaftStorageLocalFenceDescriptor& local_fence) override {
        ++calls;
        if (result_ == Result::Throw) {
            throw std::runtime_error("external authority unavailable");
        }
        if (result_ == Result::Denied) {
            return {};
        }
        const auto now = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count());
        RaftStorageOwnershipFenceProof proof{
            "test-authority",
            9,
            raftStorageOwnershipDigest(
                encodeCanonicalRaftStorageOwnership(record)),
            local_fence.local_fence_digest,
            now - 1,
            now + 60000,
        };
        if (result_ == Result::ExpiredProof) {
            proof.issued_at_unix_ms = now - 2;
            proof.expires_at_unix_ms = now - 1;
        } else if (result_ == Result::ShortProof) {
            proof.expires_at_unix_ms = now + 10000;
        }
        return proof;
    }

    int calls = 0;

private:
    Result result_;
};

RaftStorageOwnershipRecord validRecord() {
    return {
        kRaftStorageOwnershipVersion,
        DataShardId{"shared-text"},
        RaftGroupId{"shared-text"},
        RaftStorageNodeId{"shared-text"},
        RaidGroupId{"shared-text"},
        DatabaseGeneration{"generation-1"},
        LocalStorageInstanceId{"storage-1"},
        {
            {RaftStorageRootRole::Database, "/var/lib/themis/group/db"},
            {RaftStorageRootRole::DatabaseWal, "/var/lib/themis/group/wal"},
            {RaftStorageRootRole::SecondaryIndexes,
             "/var/lib/themis/group/index"},
            {RaftStorageRootRole::RaftJournal,
             "/var/lib/themis/group/raft-journal"},
            {RaftStorageRootRole::RaftSnapshots,
             "/var/lib/themis/group/raft-snapshots"},
            {RaftStorageRootRole::RecoveryStaging,
             "/var/lib/themis/group/recovery"},
        },
        {TrustPolicyIdentity{"trust-main"}, 7},
        AuthorizedRaftGenesis{OwnershipAuthorizationId{"genesis-1"}},
    };
}

std::string canonical(const RaftStorageOwnershipRecord& record) {
    return encodeCanonicalRaftStorageOwnership(record);
}

void expectInvalid(std::string_view encoded) {
    EXPECT_THROW(
        (void)decodeCanonicalRaftStorageOwnership(encoded),
        std::invalid_argument);
}

TEST(PeerIdentityConfigTests,
     DistinctTypedNamespacesMayContainEqualTextWithoutAliasInference) {
    const auto record = validRecord();
    EXPECT_NO_THROW(validateRaftStorageOwnershipRecord(record));
    EXPECT_EQ(record.data_shard_id.value(), record.raft_group_id.value());
    EXPECT_EQ(record.node_id.value(), record.raid_group_id.value());

    const auto encoded = canonical(record);
    const auto decoded = decodeCanonicalRaftStorageOwnership(encoded);
    EXPECT_EQ(decoded, record);
    EXPECT_EQ(canonical(decoded), encoded);
}

TEST(PeerIdentityConfigTests, CanonicalEncodingIsDeterministicAndVerifiable) {
    auto first = validRecord();
    auto second = validRecord();
    std::reverse(second.roots.begin(), second.roots.end());

    const auto encoded_first = canonical(first);
    const auto encoded_second = canonical(second);
    ASSERT_EQ(encoded_first, encoded_second);
    EXPECT_EQ(encoded_first.find('\n'), std::string::npos);
    EXPECT_EQ(raftStorageOwnershipDigest(encoded_first),
              raftStorageOwnershipDigest(encoded_second));
    EXPECT_EQ(raftStorageOwnershipDigest(encoded_first).size(), 64U);

    auto committed = validRecord();
    committed.authority = CommittedRaftConfigurationEpoch{
        OwnershipAuthorizationId{"config-change-8"}, 8};
    EXPECT_NO_THROW(
        (void)decodeCanonicalRaftStorageOwnership(canonical(committed)));
}

TEST(PeerIdentityConfigTests, RejectsMissingUnknownAndDuplicateJsonFields) {
    auto json = nlohmann::json::parse(canonical(validRecord()));
    json.erase("node_id");
    expectInvalid(json.dump());

    json = nlohmann::json::parse(canonical(validRecord()));
    json["unexpected"] = true;
    expectInvalid(json.dump());

    auto encoded = canonical(validRecord());
    const auto position =
        encoded.find(R"("node_id":"shared-text")");
    ASSERT_NE(position, std::string::npos);
    encoded.insert(position + std::string(R"("node_id":"shared-text")").size(),
                   R"(,"node_id":"shared-text")");
    expectInvalid(encoded);
}

TEST(PeerIdentityConfigTests, RejectsNoncanonicalAndUnsupportedEncodings) {
    const auto encoded = canonical(validRecord());
    expectInvalid(std::string(" ") + encoded);
    expectInvalid(nlohmann::json::parse(encoded).dump(2));

    auto reordered = nlohmann::ordered_json::parse(encoded);
    auto node_id = reordered["node_id"];
    reordered.erase("node_id");
    auto with_node_at_end = nlohmann::ordered_json::object();
    for (auto it = reordered.begin(); it != reordered.end(); ++it) {
        with_node_at_end[it.key()] = it.value();
    }
    with_node_at_end["node_id"] = node_id;
    expectInvalid(with_node_at_end.dump());

    auto unsupported = nlohmann::json::parse(encoded);
    unsupported["schema_version"] = 2;
    expectInvalid(unsupported.dump());

    auto escaped = encoded;
    const auto group_position = escaped.find("shared-text");
    ASSERT_NE(group_position, std::string::npos);
    escaped.replace(group_position, 1, "\\u0073");
    expectInvalid(escaped);
}

TEST(PeerIdentityConfigTests, RejectsMalformedTypedIdentityValues) {
    const auto baseline = validRecord();
    std::vector<RaftStorageOwnershipRecord> invalid;

    auto record = baseline;
    record.data_shard_id = DataShardId{""};
    invalid.push_back(std::move(record));

    record = baseline;
    record.raft_group_id = RaftGroupId{"bad group"};
    invalid.push_back(std::move(record));

    record = baseline;
    record.node_id = RaftStorageNodeId{std::string(129, 'n')};
    invalid.push_back(std::move(record));

    record = baseline;
    record.database_generation = DatabaseGeneration{"-leading-dash"};
    invalid.push_back(std::move(record));

    for (const auto& candidate : invalid) {
        EXPECT_THROW((void)canonical(candidate), std::invalid_argument);
    }
}

TEST(PeerIdentityConfigTests, RejectsIncompleteDuplicateAndAliasedRootSets) {
    auto record = validRecord();
    record.roots.pop_back();
    EXPECT_THROW((void)canonical(record), std::invalid_argument);

    record = validRecord();
    record.roots.back().role = record.roots.front().role;
    EXPECT_THROW((void)canonical(record), std::invalid_argument);

    record = validRecord();
    record.roots[1].canonical_path = record.roots[0].canonical_path;
    EXPECT_THROW((void)canonical(record), std::invalid_argument);

    record = validRecord();
    record.roots[1].canonical_path =
        record.roots[0].canonical_path + "/wal";
    EXPECT_THROW((void)canonical(record), std::invalid_argument);
}

TEST(PeerIdentityConfigTests, RejectsMalformedAndNoncanonicalRootPaths) {
    auto record = validRecord();
    record.roots[0].canonical_path = "relative/db";
    EXPECT_THROW((void)canonical(record), std::invalid_argument);

    record = validRecord();
    record.roots[0].canonical_path = "/var/lib/themis/group/../db";
    EXPECT_THROW((void)canonical(record), std::invalid_argument);

    record = validRecord();
    record.roots[0].canonical_path = "C:\\themis\\db";
    EXPECT_THROW((void)canonical(record), std::invalid_argument);

    record = validRecord();
    record.roots[0].canonical_path = "C:/Themis/db";
    EXPECT_THROW((void)canonical(record), std::invalid_argument);
}

TEST(PeerIdentityConfigTests, RejectsConflictingTrustAndAuthorityFields) {
    auto record = validRecord();
    record.trust_policy.version = 0;
    EXPECT_THROW((void)canonical(record), std::invalid_argument);

    record = validRecord();
    record.authority = CommittedRaftConfigurationEpoch{
        OwnershipAuthorizationId{"configuration-1"}, 0};
    EXPECT_THROW((void)canonical(record), std::invalid_argument);

    auto conflicting = nlohmann::json::parse(canonical(validRecord()));
    conflicting["authority"]["epoch"] = 1;
    expectInvalid(conflicting.dump());

    conflicting = nlohmann::json::parse(canonical(validRecord()));
    conflicting["authority"]["kind"] = "committed_configuration";
    expectInvalid(conflicting.dump());
}

TEST(PeerIdentityConfigTests, ExactExpectedBindingComparisonFailsClosed) {
    const auto expected = validRecord();
    auto candidate = decodeCanonicalRaftStorageOwnership(canonical(expected));
    EXPECT_NO_THROW(validateRaftStorageOwnershipRecord(candidate, expected));
    std::reverse(candidate.roots.begin(), candidate.roots.end());
    EXPECT_NO_THROW(validateRaftStorageOwnershipRecord(candidate, expected));
    candidate = expected;

    candidate.database_generation = DatabaseGeneration{"generation-2"};
    EXPECT_THROW(validateRaftStorageOwnershipRecord(candidate, expected),
                 std::invalid_argument);

    candidate = expected;
    candidate.raft_group_id = RaftGroupId{"other-group"};
    EXPECT_THROW(validateRaftStorageOwnershipRecord(candidate, expected),
                 std::invalid_argument);

    candidate = expected;
    candidate.trust_policy = {
        TrustPolicyIdentity{"trust-other"},
        expected.trust_policy.version,
    };
    EXPECT_THROW(validateRaftStorageOwnershipRecord(candidate, expected),
                 std::invalid_argument);

    candidate = expected;
    candidate.roots[0].canonical_path = "/mnt/other/db";
    EXPECT_THROW(validateRaftStorageOwnershipRecord(candidate, expected),
                 std::invalid_argument);
}

TEST(PeerIdentityConfigTests, LocalFenceBindsExactAuthorityProofAndRejectsStaleProof) {
    TemporaryOwnershipRoots roots;
    const auto record = roots.record();
    auto fence = RaftStorageLocalFence::acquire(record);
    ASSERT_NE(fence, nullptr);
    EXPECT_EQ(fence->descriptor().roots.size(), 6U);

    TestOwnershipAuthority authority;
    auto proof = authority.authorizeFence(record, fence->descriptor());
    EXPECT_NO_THROW(validateRaftStorageOwnershipFenceProof(*fence, proof));

    proof.local_fence_digest = "not-the-local-fence";
    EXPECT_THROW(validateRaftStorageOwnershipFenceProof(*fence, proof),
                 std::invalid_argument);
    proof = authority.authorizeFence(record, fence->descriptor());
    proof.expires_at_unix_ms = proof.issued_at_unix_ms;
    EXPECT_THROW(validateRaftStorageOwnershipFenceProof(*fence, proof),
                 std::invalid_argument);
}

TEST(PeerIdentityConfigTests, ProcessContentionChild) {
    const char* base = std::getenv("THEMIS_RAFT_OWNERSHIP_CHILD_BASE");
    if (!base) {
        GTEST_SKIP() << "helper test is launched by the parent contention case";
    }
    TemporaryOwnershipRoots impossible;
    const auto record_base = std::filesystem::path(base);
    auto record = impossible.record();
    for (auto& root : record.roots) {
        const auto role = root.canonical_path.substr(
            root.canonical_path.find_last_of('/') + 1);
        root.canonical_path = canonicalPath(record_base / role);
    }
    EXPECT_THROW((void)RaftStorageLocalFence::acquire(record),
                 std::runtime_error);
}

TEST(PeerIdentityConfigTests, LocalFenceRejectsContentionFromAnotherProcess) {
    TemporaryOwnershipRoots roots;
    const auto record = roots.record();
    auto fence = RaftStorageLocalFence::acquire(record);
    ASSERT_NE(fence, nullptr);

#if defined(_WIN32)
    std::array<wchar_t, 32768> executable{};
    ASSERT_NE(::GetModuleFileNameW(
                  nullptr, executable.data(),
                  static_cast<DWORD>(executable.size())), 0U);
    ::SetEnvironmentVariableA(
        "THEMIS_RAFT_OWNERSHIP_CHILD_BASE", roots.base().string().c_str());
    auto command =
        std::wstring(L"\"") + executable.data() +
        L"\" --gtest_filter=PeerIdentityConfigTests.ProcessContentionChild";
    std::vector<wchar_t> mutable_command(command.begin(), command.end());
    mutable_command.push_back(L'\0');
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    const BOOL created = ::CreateProcessW(
        nullptr, mutable_command.data(), nullptr, nullptr, FALSE, 0,
        nullptr, nullptr, &startup, &process);
    ::SetEnvironmentVariableA("THEMIS_RAFT_OWNERSHIP_CHILD_BASE", nullptr);
    ASSERT_NE(created, 0);
    ASSERT_EQ(::WaitForSingleObject(process.hProcess, 30000), WAIT_OBJECT_0);
    DWORD exit_code = 0;
    ASSERT_NE(::GetExitCodeProcess(process.hProcess, &exit_code), 0);
    ::CloseHandle(process.hThread);
    ::CloseHandle(process.hProcess);
    EXPECT_EQ(exit_code, 0U);
#else
    const auto child = ::fork();
    ASSERT_GE(child, 0);
    if (child == 0) {
        if (::setenv("THEMIS_RAFT_OWNERSHIP_CHILD_BASE",
                     roots.base().string().c_str(), 1) != 0) {
            std::_Exit(2);
        }
        ::execl("/proc/self/exe", "test_peer_identity_config",
                "--gtest_filter=PeerIdentityConfigTests.ProcessContentionChild",
                static_cast<char*>(nullptr));
        std::_Exit(2);
    }
    int status = 0;
    ASSERT_EQ(::waitpid(child, &status, 0), child);
    EXPECT_TRUE(WIFEXITED(status));
    EXPECT_EQ(WEXITSTATUS(status), 0);
#endif
}

TEST(PeerIdentityConfigTests,
     ManagerRejectsMissingInvalidAndExceptionalOwnershipBeforeConsumers) {
    int peer_resolver_calls = 0;
    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "shared-text";
    config.raft_config.raft_config.persistence_path =
        "/var/lib/themis/group/raft-journal";
    config.raft_peer_config_resolver =
        [&peer_resolver_calls](const std::string&) {
            ++peer_resolver_calls;
            return std::nullopt;
        };

    config.raft_storage_ownership_resolver =
        [](const std::string&) { return std::nullopt; };
    RaftShardManager missing(config);
    EXPECT_FALSE(missing.initializeShard("shared-text", {"shared-text"}));
    EXPECT_EQ(peer_resolver_calls, 0);

    config.raft_storage_ownership_resolver =
        [](const std::string&) -> std::optional<RaftStorageOwnershipRecord> {
            throw std::runtime_error("ownership authority unavailable");
        };
    RaftShardManager exceptional(config);
    EXPECT_FALSE(exceptional.initializeShard("shared-text", {"shared-text"}));
    EXPECT_EQ(peer_resolver_calls, 0);

    auto invalid = validRecord();
    invalid.roots.pop_back();
    config.raft_storage_ownership_resolver =
        [invalid](const std::string&) {
            return std::optional<RaftStorageOwnershipRecord>{invalid};
        };
    RaftShardManager malformed(config);
    EXPECT_FALSE(malformed.initializeShard("shared-text", {"shared-text"}));
    EXPECT_EQ(peer_resolver_calls, 0);
}

TEST(PeerIdentityConfigTests,
     ManagerRequiresAuthorityAndRejectsAuthorityFailureBeforeConsumers) {
    TemporaryOwnershipRoots roots;
    const auto record = roots.record();
    int db_resolver_calls = 0;
    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path =
        std::filesystem::path(
            ownershipRootForTest(record, RaftStorageRootRole::RaftJournal))
            .append("raft.log").string();
    config.raft_storage_ownership_resolver =
        [record](const std::string&) {
            return std::optional<RaftStorageOwnershipRecord>{record};
        };
    config.raft_db_state_machine_resolver =
        [&db_resolver_calls](const std::string&) {
            ++db_resolver_calls;
            return nullptr;
        };

    RaftShardManager missing(config);
    EXPECT_FALSE(missing.initializeShard("group-a", {"node-a"}));
    EXPECT_EQ(db_resolver_calls, 0);

    config.raft_storage_ownership_authority =
        std::make_shared<TestOwnershipAuthority>(
            TestOwnershipAuthority::Result::Throw);
    RaftShardManager exceptional(config);
    EXPECT_FALSE(exceptional.initializeShard("group-a", {"node-a"}));
    EXPECT_EQ(db_resolver_calls, 0);

    config.raft_storage_ownership_authority =
        std::make_shared<TestOwnershipAuthority>(
            TestOwnershipAuthority::Result::ExpiredProof);
    RaftShardManager stale(config);
    EXPECT_FALSE(stale.initializeShard("group-a", {"node-a"}));
    EXPECT_EQ(db_resolver_calls, 0);

    config.raft_storage_ownership_authority =
        std::make_shared<TestOwnershipAuthority>(
            TestOwnershipAuthority::Result::Denied);
    RaftShardManager denied(config);
    EXPECT_FALSE(denied.initializeShard("group-a", {"node-a"}));
    EXPECT_EQ(db_resolver_calls, 0);
}

TEST(PeerIdentityConfigTests,
     ManagerAcquiresLocalFenceAndRequiresExactExternalProofBeforeInitialization) {
    TemporaryOwnershipRoots roots;
    const auto record = roots.record();
    auto authority = std::make_shared<TestOwnershipAuthority>();
    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path =
        std::filesystem::path(
            ownershipRootForTest(record, RaftStorageRootRole::RaftJournal))
            .append("raft.log").string();
    config.raft_storage_ownership_resolver =
        [record](const std::string&) {
            return std::optional<RaftStorageOwnershipRecord>{record};
        };
    config.raft_storage_ownership_authority = authority;

    RaftShardManager manager(config);
    EXPECT_TRUE(manager.initializeShard("group-a", {"node-a"}));
    EXPECT_EQ(authority->calls, 1);
    EXPECT_THROW(
        (void)RaftStorageLocalFence::acquire(record),
        std::runtime_error);
}

void waitForShortOwnershipProofExpiry(
    const TestOwnershipAuthority& authority) {
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(11000);
    (void)authority;
    std::this_thread::sleep_for(std::chrono::milliseconds(10250));
    ASSERT_LT(std::chrono::steady_clock::now(), deadline);
}

TEST(PeerIdentityConfigTests,
     ExpiredOwnershipProofBlocksManagedLocalProposalWithoutMutation) {
    TemporaryOwnershipRoots roots;
    const auto record = roots.record();
    auto authority = std::make_shared<TestOwnershipAuthority>(
        TestOwnershipAuthority::Result::ShortProof);
    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path =
        std::filesystem::path(
            ownershipRootForTest(record, RaftStorageRootRole::RaftJournal))
            .append("proposal.log").string();
    config.raft_storage_ownership_resolver =
        [record](const std::string&) {
            return std::optional<RaftStorageOwnershipRecord>{record};
        };
    config.raft_storage_ownership_authority = authority;

    RaftShardManager manager(config);
    ASSERT_TRUE(manager.initializeShard("group-a", {"node-a"}));
    auto raft = manager.getRaftInstance("group-a");
    ASSERT_NE(raft, nullptr);
    EXPECT_NO_THROW(raft->getRaftState().startElection());
    ASSERT_TRUE(raft->isLeader());

    waitForShortOwnershipProofExpiry(*authority);
    EXPECT_FALSE(raft->proposeWithIndex("expired-proof-proposal").has_value());
    EXPECT_EQ(raft->getRaftState().getLog().getLastLogIndex(), 0U);
    EXPECT_EQ(raft->getRaftState().getLog().getCommitIndex(), 0U);
}

TEST(PeerIdentityConfigTests,
     ExpiredOwnershipProofBlocksFollowerAppendAndCommittedApplication) {
    TemporaryOwnershipRoots roots;
    const auto record = roots.record();
    auto authority = std::make_shared<TestOwnershipAuthority>(
        TestOwnershipAuthority::Result::ShortProof);
    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path =
        std::filesystem::path(
            ownershipRootForTest(record, RaftStorageRootRole::RaftJournal))
            .append("follower.log").string();
    config.raft_storage_ownership_resolver =
        [record](const std::string&) {
            return std::optional<RaftStorageOwnershipRecord>{record};
        };
    config.raft_storage_ownership_authority = authority;

    RaftShardManager manager(config);
    ASSERT_TRUE(manager.initializeShard(
        "group-a", {"node-a", "node-b"}));
    auto raft = manager.getRaftInstance("group-a");
    ASSERT_NE(raft, nullptr);
    int apply_calls = 0;
    raft->setCommittedEntriesCallback(
        [&apply_calls](
            const themisdb::sharding::RaftLog&, std::string&) {
            ++apply_calls;
            return true;
        });

    waitForShortOwnershipProofExpiry(*authority);
    themisdb::sharding::AppendEntriesRequest request;
    request.term = 1;
    request.leader_id = "node-b";
    request.leader_commit = 1;
    request.entries.emplace_back(1, 1, "must-not-apply");
    const auto response =
        raft->getRaftState().handleAppendEntries(request);
    EXPECT_FALSE(response.success);
    EXPECT_EQ(raft->getCurrentTerm(), 0U);
    EXPECT_EQ(raft->getRaftState().getLog().getLastLogIndex(), 0U);
    EXPECT_EQ(raft->getRaftState().getLog().getCommitIndex(), 0U);
    EXPECT_EQ(apply_calls, 0);
}

TEST(PeerIdentityConfigTests,
     ManagerRequiresExactGroupLocalNodeAndJournalBindings) {
    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "shared-text";
    config.raft_config.raft_config.persistence_path =
        "/var/lib/themis/group/raft-journal";

    auto wrong_group = validRecord();
    wrong_group.raft_group_id = RaftGroupId{"other-group"};
    config.raft_storage_ownership_resolver =
        [wrong_group](const std::string&) {
            return std::optional<RaftStorageOwnershipRecord>{wrong_group};
        };
    RaftShardManager group_mismatch(config);
    EXPECT_FALSE(
        group_mismatch.initializeShard("shared-text", {"shared-text"}));

    auto wrong_node = validRecord();
    wrong_node.node_id = RaftStorageNodeId{"other-node"};
    config.raft_storage_ownership_resolver =
        [wrong_node](const std::string&) {
            return std::optional<RaftStorageOwnershipRecord>{wrong_node};
        };
    RaftShardManager node_mismatch(config);
    EXPECT_FALSE(
        node_mismatch.initializeShard("shared-text", {"shared-text"}));

    auto wrong_journal = validRecord();
    wrong_journal.roots[3].canonical_path =
        "/var/lib/themis/group/other-journal";
    config.raft_storage_ownership_resolver =
        [wrong_journal](const std::string&) {
            return std::optional<RaftStorageOwnershipRecord>{wrong_journal};
        };
    RaftShardManager journal_mismatch(config);
    EXPECT_FALSE(
        journal_mismatch.initializeShard("shared-text", {"shared-text"}));
}

}  // namespace
