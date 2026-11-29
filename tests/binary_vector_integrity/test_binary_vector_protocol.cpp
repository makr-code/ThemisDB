#include "index/property_graph.h"
#include "index/vector_index.h"
#include "server/buffer_binary_protocol.h"
#include "storage/base_entity.h"
#include "storage/key_schema.h"
#include "storage/rocksdb_wrapper.h"
#include "timeseries/tsstore.h"

#include <gtest/gtest.h>
#include <msgpack.hpp>

#include <filesystem>
#include <iomanip>
#include <limits>
#include <map>
#include <memory>
#include <random>
#include <sstream>
#include <stdexcept>
#include <system_error>

namespace {
using Handler = themisdb::server::BufferBinaryProtocolHandler;

class PrivateTempDirectory {
public:
    PrivateTempDirectory() {
        std::random_device random;
        const auto root = std::filesystem::temp_directory_path();
        for (int attempt = 0; attempt < 32; ++attempt) {
            std::ostringstream name;
            name << "themis_binary_vector_";
            for (int i = 0; i < 4; ++i) {
                name << std::hex << std::setw(8) << std::setfill('0') << random();
            }
            auto candidate = root / name.str();
            std::error_code ec;
            if (std::filesystem::create_directory(candidate, ec)) {
                path_ = std::move(candidate);
#ifndef _WIN32
                std::filesystem::permissions(path_, std::filesystem::perms::owner_all,
                                             std::filesystem::perm_options::replace, ec);
                if (ec) {
                    std::error_code ignored;
                    std::filesystem::remove_all(path_, ignored);
                    throw std::filesystem::filesystem_error("set private directory permissions", path_, ec);
                }
#endif
                return;
            }
            if (ec) {
                throw std::filesystem::filesystem_error("create temporary directory", candidate, ec);
            }
        }
        throw std::runtime_error("could not create a unique temporary directory");
    }

    ~PrivateTempDirectory() {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
        if (ec) {
            ADD_FAILURE() << "Could not remove private test directory " << path_ << ": " << ec.message();
        }
    }

    PrivateTempDirectory(const PrivateTempDirectory&) = delete;
    PrivateTempDirectory& operator=(const PrivateTempDirectory&) = delete;

    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
};

std::vector<uint8_t> vectorPayload(const char* pk) {
    msgpack::sbuffer buffer;
    msgpack::packer<msgpack::sbuffer> packer(buffer);
    packer.pack_map(2);
    packer.pack("pk"); packer.pack(pk);
    packer.pack("embedding"); packer.pack(std::vector<float>{1, 2, 3});
    return {buffer.data(), buffer.data() + buffer.size()};
}

std::vector<uint8_t> unverifiedModelPayload() {
    msgpack::sbuffer buffer;
    msgpack::packer<msgpack::sbuffer> packer(buffer);
    packer.pack_map(3);
    packer.pack("pk"); packer.pack("new");
    packer.pack("model_id"); packer.pack("unverified");
    packer.pack("embedding");
    packer.pack(std::vector<float>{1, 2, std::numeric_limits<float>::quiet_NaN()});
    return {buffer.data(), buffer.data() + buffer.size()};
}

TEST(BinaryVectorIntegrity, TemporaryDirectoriesAreIndependentAndRemoved) {
    PrivateTempDirectory sibling;
    std::filesystem::path removed;
    {
        PrivateTempDirectory temporary;
        removed = temporary.path();
        EXPECT_NE(removed, sibling.path());
        EXPECT_TRUE(std::filesystem::is_directory(removed));
    }
    EXPECT_FALSE(std::filesystem::exists(removed));
    EXPECT_TRUE(std::filesystem::is_directory(sibling.path()));
}

TEST(BinaryVectorIntegrity, RejectedWritesDoNotReachStorage) {
    PrivateTempDirectory temporary;
    themis::RocksDBWrapper::Config config;
    config.db_path = (temporary.path() / "rocksdb").string();
    config.enable_blobdb = false;
    auto db = std::make_shared<themis::RocksDBWrapper>(config);
    ASSERT_TRUE(db->open());
    auto index = std::make_shared<themis::VectorIndexManager>(*db);
    ASSERT_TRUE(index->init("docs", 3, themis::VectorIndexManager::Metric::L2).ok);
    themis::BaseEntity original;
    original.setPrimaryKey("doc");
    original.setField("embedding", std::vector<float>{4, 5, 6});
    ASSERT_TRUE(index->addBatch({original}).ok);
    const auto key = themis::KeySchema::makeVectorKey("docs", "doc");
    const auto stored = db->get(key);
    ASSERT_TRUE(stored);

    {
        auto ts = std::make_shared<themis::TSStore>(db->getRawDB());
        auto graph = std::make_shared<themis::PropertyGraphManager>(*db);
        Handler handler(ts, index, graph);
        handler.start();
        for (auto opcode : {Handler::VECTOR_ADD_BUFFERED, Handler::VECTOR_UPDATE_BUFFERED}) {
            for (const auto& input : {vectorPayload("doc"), vectorPayload("new"),
                                      unverifiedModelPayload(), std::vector<uint8_t>{}}) {
                const auto result = handler.handleMessage(opcode, input);
                ASSERT_GE(result.size(), 5u);
                EXPECT_EQ(result[0], Handler::STATUS_PROCESSING_ERROR);
            }
        }
        msgpack::sbuffer flush;
        msgpack::packer<msgpack::sbuffer> packer(flush);
        packer.pack_map(1);
        packer.pack("buffer"); packer.pack("vector");
        const auto response = handler.handleMessage(Handler::BUFFER_FLUSH,
            std::vector<uint8_t>(flush.data(), flush.data() + flush.size()));
        ASSERT_GE(response.size(), 5u);
        ASSERT_EQ(response[0], Handler::STATUS_SUCCESS);
        auto object = msgpack::unpack(reinterpret_cast<const char*>(response.data() + 5),
                                      response.size() - 5);
        const auto counts = object.get().as<std::map<std::string, size_t>>();
        EXPECT_EQ(counts.at("flushed_count"), 0u);
        EXPECT_EQ(index->getVectorByPk("doc"), (std::vector<float>{4, 5, 6}));
        EXPECT_EQ(db->get(key), stored);
        EXPECT_FALSE(index->getVectorByPk("new"));
        EXPECT_FALSE(db->get(themis::KeySchema::makeVectorKey("docs", "new")));
        const auto unknown = handler.handleMessage(0xff, {});
        ASSERT_GE(unknown.size(), 5u);
        EXPECT_EQ(unknown[0], Handler::STATUS_INVALID_OPCODE);

        auto lock = db->beginTransaction();
        ASSERT_TRUE(lock->isActive());
        ASSERT_TRUE(lock->getForUpdate(key));
        msgpack::sbuffer remove;
        msgpack::packer<msgpack::sbuffer> removePacker(remove);
        removePacker.pack_map(1);
        removePacker.pack("pk"); removePacker.pack("doc");
        const auto queued = handler.handleMessage(Handler::VECTOR_REMOVE_BUFFERED,
            std::vector<uint8_t>(remove.data(), remove.data() + remove.size()));
        ASSERT_EQ(queued[0], Handler::STATUS_SUCCESS);
        const auto failed = handler.handleMessage(Handler::BUFFER_FLUSH,
            std::vector<uint8_t>(flush.data(), flush.data() + flush.size()));
        ASSERT_GE(failed.size(), 5u);
        EXPECT_EQ(failed[0], Handler::STATUS_PROCESSING_ERROR);
        EXPECT_EQ(db->get(key), stored);
        lock->rollback();
        lock.reset();
        const auto retried = handler.handleMessage(Handler::BUFFER_FLUSH,
            std::vector<uint8_t>(flush.data(), flush.data() + flush.size()));
        ASSERT_GE(retried.size(), 5u);
        EXPECT_EQ(retried[0], Handler::STATUS_SUCCESS);
        EXPECT_FALSE(db->get(key));
        handler.stop();
    }
    index.reset();
    db->close();
}
} // namespace
