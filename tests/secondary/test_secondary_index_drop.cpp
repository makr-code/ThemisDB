#include <gtest/gtest.h>
#include <rocksdb/env.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <initializer_list>
#include <memory>
#include <string>
#include <vector>

#include "index/secondary_index.h"
#include "storage/base_entity.h"
#include "storage/rocksdb_wrapper.h"

namespace themis {
namespace {

namespace fs = std::filesystem;

class SecondaryIndexDropTest : public ::testing::Test {
protected:
    void SetUp() override {
        db_path_ = fs::temp_directory_path() /
                   ("themis_secondary_drop_" +
                    std::to_string(std::chrono::steady_clock::now()
                                       .time_since_epoch()
                                       .count()));
        open();
    }

    void TearDown() override {
        index_.reset();
        if (db_) {
            db_->close();
        }
        db_.reset();
        std::error_code error;
        fs::remove_all(db_path_, error);
    }

    void open() {
        RocksDBWrapper::Config config;
        config.db_path = db_path_.string();
        config.enable_blobdb = false;
        config.enable_statistics = false;
        db_ = std::make_unique<RocksDBWrapper>(config);
        ASSERT_TRUE(db_->open());
        index_ = std::make_unique<SecondaryIndexManager>(*db_);
    }

    void reopen() {
        index_.reset();
        ASSERT_TRUE(db_->close());
        db_.reset();
        open();
    }

    [[nodiscard]] size_t countPrefix(std::string_view prefix) const {
        size_t count = 0;
        const auto result =
            db_->scanPrefix(prefix,
                            [&count](std::string_view, std::string_view) {
                                ++count;
                                return true;
                            });
        EXPECT_TRUE(result) << result.error().message();
        return count;
    }

    void expectNoKeys(std::initializer_list<std::string_view> prefixes) {
        for (const auto prefix : prefixes) {
            SCOPED_TRACE(prefix);
            EXPECT_EQ(countPrefix(prefix), 0u);
        }
    }

    [[nodiscard]] bool hasKey(std::string_view key) const {
        const auto result = db_->get(key);
        EXPECT_TRUE(result) << result.error().message();
        return result && result.value().has_value();
    }

    static BaseEntity entity(std::string pk) {
        BaseEntity result(std::move(pk));
        result.setField("value", std::string("alpha"));
        result.setField("first", std::string("a"));
        result.setField("second", std::string("b"));
        result.setField("active", std::string("yes"));
        return result;
    }

    fs::path db_path_;
    std::unique_ptr<RocksDBWrapper> db_;
    std::unique_ptr<SecondaryIndexManager> index_;
};

TEST_F(SecondaryIndexDropTest,
       RegularDropRemovesEntriesMetadataAndStateAcrossReopen) {
    ASSERT_TRUE(index_->createIndex("regular", "value").ok);
    ASSERT_TRUE(index_->put("regular", entity("regular-one")).ok);
    auto [before, keys] = index_->scanKeysEqual(
        "regular", "value", "alpha");
    ASSERT_TRUE(before.ok) << before.message;
    EXPECT_EQ(keys, std::vector<std::string>({"regular-one"}));
    EXPECT_GT(countPrefix("idx:regular:value:"), 0u);
    ASSERT_TRUE(db_->put("__rb__:idx:regular:value:shadow:regular-one",
                         std::vector<uint8_t>{'s'}));

    const auto dropped = index_->dropIndex("regular", "value");
    ASSERT_TRUE(dropped.ok) << dropped.message;
    EXPECT_FALSE(index_->hasIndex("regular", "value"));
    expectNoKeys({"idx:regular:value:", "__rb__:idx:regular:value:",
                  "idxmeta:regular:value",
                  "idxstate:regular:regular:value"});
    EXPECT_FALSE(index_->scanKeysEqual("regular", "value", "alpha").first.ok);

    reopen();
    EXPECT_FALSE(index_->hasIndex("regular", "value"));
    EXPECT_FALSE(index_->scanKeysEqual("regular", "value", "alpha").first.ok);
    expectNoKeys({"idx:regular:value:", "__rb__:idx:regular:value:",
                  "idxmeta:regular:value",
                  "idxstate:regular:regular:value"});
}

TEST_F(SecondaryIndexDropTest,
       CompositeDropRemovesEntriesMetadataAndStateAcrossReopen) {
    const std::vector<std::string> columns{"first", "second"};
    ASSERT_TRUE(index_->createCompositeIndex("composite", columns).ok);
    ASSERT_TRUE(index_->put("composite", entity("composite-one")).ok);
    auto [before, keys] =
        index_->scanKeysEqualComposite("composite", columns, {"a", "b"});
    ASSERT_TRUE(before.ok) << before.message;
    EXPECT_EQ(keys, std::vector<std::string>({"composite-one"}));
    EXPECT_GT(countPrefix("idx:composite:first+second:"), 0u);
    ASSERT_TRUE(db_->put(
        "__rb__:idx:composite:first+second:shadow:composite-one",
        std::vector<uint8_t>{'s'}));

    const auto dropped = index_->dropCompositeIndex("composite", columns);
    ASSERT_TRUE(dropped.ok) << dropped.message;
    EXPECT_FALSE(index_->hasCompositeIndex("composite", columns));
    expectNoKeys({"idx:composite:first+second:",
                  "__rb__:idx:composite:first+second:",
                  "idxmeta:composite:first+second",
                  "idxstate:regular:composite:first+second"});
    EXPECT_FALSE(index_->scanKeysEqualComposite(
                            "composite", columns, {"a", "b"}).first.ok);

    reopen();
    EXPECT_FALSE(index_->hasCompositeIndex("composite", columns));
    EXPECT_FALSE(index_->scanKeysEqualComposite(
                            "composite", columns, {"a", "b"}).first.ok);
    expectNoKeys({"idx:composite:first+second:",
                  "__rb__:idx:composite:first+second:",
                  "idxmeta:composite:first+second",
                  "idxstate:regular:composite:first+second"});
}

TEST_F(SecondaryIndexDropTest,
       SparseDropRemovesEntriesMetadataAndStateAcrossReopen) {
    ASSERT_TRUE(index_->createSparseIndex("sparse", "value").ok);
    ASSERT_TRUE(index_->put("sparse", entity("sparse-one")).ok);
    auto [before, keys] =
        index_->scanKeysEqual("sparse", "value", "alpha");
    ASSERT_TRUE(before.ok) << before.message;
    EXPECT_EQ(keys, std::vector<std::string>({"sparse-one"}));
    EXPECT_GT(countPrefix("sidx:sparse:value:"), 0u);
    ASSERT_TRUE(db_->put("__rb__:sidx:sparse:value:shadow:sparse-one",
                         std::vector<uint8_t>{'s'}));

    const auto dropped = index_->dropSparseIndex("sparse", "value");
    ASSERT_TRUE(dropped.ok) << dropped.message;
    EXPECT_FALSE(index_->hasSparseIndex("sparse", "value"));
    expectNoKeys({"sidx:sparse:value:", "__rb__:sidx:sparse:value:",
                  "sidxmeta:sparse:value",
                  "idxstate:sparse:sparse:value"});
    EXPECT_FALSE(index_->scanKeysEqual("sparse", "value", "alpha").first.ok);

    reopen();
    EXPECT_FALSE(index_->hasSparseIndex("sparse", "value"));
    EXPECT_FALSE(index_->scanKeysEqual("sparse", "value", "alpha").first.ok);
    expectNoKeys({"sidx:sparse:value:", "__rb__:sidx:sparse:value:",
                  "sidxmeta:sparse:value",
                  "idxstate:sparse:sparse:value"});
}

TEST_F(SecondaryIndexDropTest,
       RangeDropRemovesLegacyAndV1EntriesMetadataAndStateAcrossReopen) {
    BaseEntity ranged("range-one");
    ranged.setField("value", std::string("10"));
    ASSERT_TRUE(index_->put("range", ranged).ok);
    ASSERT_TRUE(index_->createRangeIndex("range", "value").ok);
    ASSERT_TRUE(db_->put(
        "ridx:range:value:legacy:range-one",
        std::vector<uint8_t>{'r'}));
    auto [before, keys] =
        index_->scanKeysRange("range", "value", "0", "20", true, true);
    ASSERT_TRUE(before.ok) << before.message;
    EXPECT_EQ(keys, std::vector<std::string>({"range-one"}));
    EXPECT_GT(countPrefix("ridx:v1:range:value:"), 0u);
    EXPECT_GT(countPrefix("ridx:range:value:"), 0u);
    ASSERT_TRUE(db_->put("__rb__:ridx:v1:range:value:shadow:range-one",
                         std::vector<uint8_t>{'s'}));

    const auto dropped = index_->dropRangeIndex("range", "value");
    ASSERT_TRUE(dropped.ok) << dropped.message;
    EXPECT_FALSE(index_->hasRangeIndex("range", "value"));
    expectNoKeys({"ridx:range:value:", "ridx:v1:range:value:",
                  "__rb__:ridx:range:value:", "__rb__:ridx:v1:range:value:",
                  "ridxmeta:range:value", "ridxstate:range:value"});
    EXPECT_FALSE(index_->scanKeysRange(
                            "range", "value", "0", "20", true, true).first.ok);

    reopen();
    EXPECT_FALSE(index_->hasRangeIndex("range", "value"));
    EXPECT_FALSE(index_->scanKeysRange(
                            "range", "value", "0", "20", true, true).first.ok);
    expectNoKeys({"ridx:range:value:", "ridx:v1:range:value:",
                  "__rb__:ridx:range:value:", "__rb__:ridx:v1:range:value:",
                  "ridxmeta:range:value", "ridxstate:range:value"});
}

TEST_F(SecondaryIndexDropTest,
       PartialDropRemovesEntriesMetadataAndStateAcrossReopen) {
    ASSERT_TRUE(index_->createPartialIndex(
        "partial", "value", "active = 'yes'").ok);
    ASSERT_TRUE(index_->put("partial", entity("partial-one")).ok);
    auto [before, keys] =
        index_->scanKeysEqualPartial("partial", "value", "alpha");
    ASSERT_TRUE(before.ok) << before.message;
    EXPECT_EQ(keys, std::vector<std::string>({"partial-one"}));
    EXPECT_GT(countPrefix("pidx:partial:value:"), 0u);
    ASSERT_TRUE(db_->put("__rb__:pidx:partial:value:shadow:partial-one",
                         std::vector<uint8_t>{'s'}));

    const auto dropped = index_->dropPartialIndex("partial", "value");
    ASSERT_TRUE(dropped.ok) << dropped.message;
    EXPECT_FALSE(index_->hasPartialIndex("partial", "value"));
    expectNoKeys({"pidx:partial:value:", "__rb__:pidx:partial:value:",
                  "pidxmeta:partial:value",
                  "idxstate:partial:partial:value"});
    EXPECT_FALSE(index_->scanKeysEqualPartial(
                            "partial", "value", "alpha").first.ok);

    reopen();
    EXPECT_FALSE(index_->hasPartialIndex("partial", "value"));
    EXPECT_FALSE(index_->scanKeysEqualPartial(
                            "partial", "value", "alpha").first.ok);
    expectNoKeys({"pidx:partial:value:", "__rb__:pidx:partial:value:",
                  "pidxmeta:partial:value",
                  "idxstate:partial:partial:value"});
}

TEST_F(SecondaryIndexDropTest,
       FulltextDropRemovesPostingsScoringLengthsMetadataAndStateAcrossReopen) {
    ASSERT_TRUE(index_->createFulltextIndex("fulltext", "value").ok);
    BaseEntity document("fulltext-one");
    document.setField("value", std::string("alpha beta alpha"));
    ASSERT_TRUE(index_->put("fulltext", document).ok);
    auto [before, results] =
        index_->scanFulltextWithScores("fulltext", "value", "alpha");
    ASSERT_TRUE(before.ok) << before.message;
    ASSERT_EQ(results.size(), 1u);
    EXPECT_EQ(results.front().pk, "fulltext-one");
    EXPECT_GT(countPrefix("ftidx:fulltext:value:"), 0u);
    EXPECT_GT(countPrefix("fttf:fulltext:value:"), 0u);
    EXPECT_GT(countPrefix("ftdlen:fulltext:value:"), 0u);
    ASSERT_TRUE(db_->put("__rb__:ftidx:fulltext:value:shadow:fulltext-one",
                         std::vector<uint8_t>{'s'}));
    ASSERT_TRUE(db_->put("__rb__:fttf:fulltext:value:shadow:fulltext-one",
                         std::vector<uint8_t>{'s'}));
    ASSERT_TRUE(db_->put("__rb__:ftdlen:fulltext:value:fulltext-one",
                         std::vector<uint8_t>{'s'}));

    // The standalone InvertedIndex reverse-key family remains outside the
    // SecondaryIndexManager cleanup contract; do not expand the namespace
    // decision in this bounded drop slice.
    ASSERT_TRUE(db_->put("ftrev:fulltext:value:fulltext-one",
                         std::vector<uint8_t>{'r'}));

    const auto dropped = index_->dropFulltextIndex("fulltext", "value");
    ASSERT_TRUE(dropped.ok) << dropped.message;
    EXPECT_FALSE(index_->hasFulltextIndex("fulltext", "value"));
    expectNoKeys({"ftidx:fulltext:value:", "fttf:fulltext:value:",
                  "ftdlen:fulltext:value:", "__rb__:ftidx:fulltext:value:",
                  "__rb__:fttf:fulltext:value:",
                  "__rb__:ftdlen:fulltext:value:",
                  "ftidxmeta:fulltext:value",
                  "idxstate:fulltext:fulltext:value"});
    EXPECT_TRUE(hasKey("ftrev:fulltext:value:fulltext-one"));
    EXPECT_FALSE(index_->scanFulltextWithScores(
                            "fulltext", "value", "alpha").first.ok);

    reopen();
    EXPECT_FALSE(index_->hasFulltextIndex("fulltext", "value"));
    EXPECT_FALSE(index_->scanFulltextWithScores(
                            "fulltext", "value", "alpha").first.ok);
    expectNoKeys({"ftidx:fulltext:value:", "fttf:fulltext:value:",
                  "ftdlen:fulltext:value:", "__rb__:ftidx:fulltext:value:",
                  "__rb__:fttf:fulltext:value:",
                  "__rb__:ftdlen:fulltext:value:",
                  "ftidxmeta:fulltext:value",
                  "idxstate:fulltext:fulltext:value"});
    EXPECT_TRUE(hasKey("ftrev:fulltext:value:fulltext-one"));
}

class DropCommitFailure {
public:
    void arm() noexcept {
        triggered_.store(false, std::memory_order_relaxed);
        armed_.store(true, std::memory_order_release);
    }

    bool shouldFail() noexcept {
        bool expected = true;
        if (!armed_.compare_exchange_strong(
                expected, false, std::memory_order_acq_rel)) {
            return false;
        }
        triggered_.store(true, std::memory_order_release);
        return true;
    }

    [[nodiscard]] bool triggered() const noexcept {
        return triggered_.load(std::memory_order_acquire);
    }

private:
    std::atomic<bool> armed_{false};
    std::atomic<bool> triggered_{false};
};

class DropFaultWalFile final : public rocksdb::WritableFileWrapper {
public:
    DropFaultWalFile(std::unique_ptr<rocksdb::WritableFile> target,
                     DropCommitFailure& failure)
        : rocksdb::WritableFileWrapper(target.get()),
          target_(std::move(target)),
          failure_(failure) {}

    rocksdb::Status Append(const rocksdb::Slice& data) override {
        if (failure_.shouldFail()) {
            return rocksdb::Status::IOError(
                "injected secondary-index WAL append failure");
        }
        return rocksdb::WritableFileWrapper::Append(data);
    }

private:
    std::unique_ptr<rocksdb::WritableFile> target_;
    DropCommitFailure& failure_;
};

class DropFaultWalEnv final : public rocksdb::EnvWrapper {
public:
    explicit DropFaultWalEnv(DropCommitFailure& failure)
        : rocksdb::EnvWrapper(rocksdb::Env::Default()), failure_(failure) {}

    rocksdb::Status NewWritableFile(
        const std::string& filename,
        std::unique_ptr<rocksdb::WritableFile>* result,
        const rocksdb::EnvOptions& options) override {
        auto status =
            rocksdb::EnvWrapper::NewWritableFile(filename, result, options);
        constexpr std::string_view suffix = ".log";
        if (status.ok() && filename.size() >= suffix.size() &&
            filename.compare(filename.size() - suffix.size(),
                             suffix.size(), suffix) == 0) {
            *result =
                std::make_unique<DropFaultWalFile>(
                    std::move(*result), failure_);
        }
        return status;
    }

private:
    DropCommitFailure& failure_;
};

TEST(SecondaryIndexDropCommitFailureTest,
     FulltextCommitFailureDoesNotPublishPartialCleanup) {
    const auto path =
        fs::temp_directory_path() /
        ("themis_secondary_drop_commit_" +
         std::to_string(std::chrono::steady_clock::now()
                            .time_since_epoch()
                            .count()));
    DropCommitFailure failure;
    DropFaultWalEnv env(failure);
    RocksDBWrapper::Config config;
    config.db_path = path.string();
    config.env = &env;
    config.enable_wal = true;
    config.enable_blobdb = false;
    auto db = std::make_unique<RocksDBWrapper>(config);
    ASSERT_TRUE(db->open());
    auto index = std::make_unique<SecondaryIndexManager>(*db);

    ASSERT_TRUE(index->createFulltextIndex("fulltext", "value").ok);
    BaseEntity document("fulltext-one");
    document.setField("value", std::string("alpha beta alpha"));
    ASSERT_TRUE(index->put("fulltext", document).ok);

    failure.arm();
    const auto failed = index->dropFulltextIndex("fulltext", "value");
    EXPECT_FALSE(failed.ok);
    EXPECT_TRUE(failure.triggered());
    EXPECT_NE(failed.message.find("commit failed"), std::string::npos);
    EXPECT_TRUE(index->hasFulltextIndex("fulltext", "value"));
    auto [search, results] =
        index->scanFulltextWithScores("fulltext", "value", "alpha");
    ASSERT_TRUE(search.ok) << search.message;
    EXPECT_EQ(results.size(), 1u);

    index.reset();
    db->close();
    db.reset();

    RocksDBWrapper::Config recovery_config;
    recovery_config.db_path = path.string();
    recovery_config.enable_blobdb = false;
    db = std::make_unique<RocksDBWrapper>(recovery_config);
    ASSERT_TRUE(db->open());
    index = std::make_unique<SecondaryIndexManager>(*db);
    EXPECT_TRUE(index->hasFulltextIndex("fulltext", "value"));
    auto [recovered, recovered_results] =
        index->scanFulltextWithScores("fulltext", "value", "alpha");
    ASSERT_TRUE(recovered.ok) << recovered.message;
    EXPECT_EQ(recovered_results.size(), 1u);

    index.reset();
    db->close();
    db.reset();
    std::error_code error;
    fs::remove_all(path, error);
    EXPECT_FALSE(error) << error.message();
}

}  // namespace
}  // namespace themis
