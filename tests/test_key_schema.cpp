#include <gtest/gtest.h>

#include "storage/key_schema.h"

#include <set>
#include <stdexcept>
#include <string>
#include <string_view>

using namespace themis;

TEST(KeySchemaCanonicalTest, FormatsEverySupportedKeyKindExactly) {
    EXPECT_EQ(KeySchema::makeRelationalKey("users", "123"), "rel:users:123");
    EXPECT_EQ(KeySchema::makeDocumentKey("orders", "456"), "doc:orders:456");
    EXPECT_EQ(KeySchema::makeGraphNodeKey("node123"), "node:node123");
    EXPECT_EQ(KeySchema::makeGraphEdgeKey("edge456"), "edge:edge456");
    EXPECT_EQ(KeySchema::makeVectorKey("embeddings", "vec789"), "vec:embeddings:vec789");
    EXPECT_EQ(
        KeySchema::makeSecondaryIndexKey(
            "users", "email", "john@example.com", "123"),
        "idx:users:email:john@example.com:123");
    EXPECT_EQ(
        KeySchema::makeGraphOutdexKey("node1", "edge1"),
        "graph:out:node1:edge1");
    EXPECT_EQ(
        KeySchema::makeGraphIndexKey("node2", "edge2"),
        "graph:in:node2:edge2");
}

TEST(KeySchemaCanonicalTest, ParsesEverySupportedKeyKind) {
    const std::set<std::pair<std::string, KeySchema::KeyType>> cases = {
        {"rel:users:123", KeySchema::KeyType::RELATIONAL},
        {"doc:orders:456", KeySchema::KeyType::DOCUMENT},
        {"node:node123", KeySchema::KeyType::GRAPH_NODE},
        {"edge:edge456", KeySchema::KeyType::GRAPH_EDGE},
        {"vec:embeddings:vec789", KeySchema::KeyType::VECTOR},
        {"idx:users:email:john@example.com:123",
         KeySchema::KeyType::SECONDARY_INDEX},
        {"graph:out:node1:edge1", KeySchema::KeyType::GRAPH_OUTDEX},
        {"graph:in:node2:edge2", KeySchema::KeyType::GRAPH_INDEX},
    };

    for (const auto& [key, expected_type] : cases) {
        const auto parsed = KeySchema::parseKey(key);
        ASSERT_TRUE(parsed.has_value()) << key;
        EXPECT_EQ(parsed->type, expected_type);
        EXPECT_FALSE(parsed->primary_key.empty()) << key;
    }
}

TEST(KeySchemaCanonicalTest, RejectsUnknownIncompleteAndLegacyForms) {
    constexpr std::string_view invalid_keys[] = {
        "",
        "simplekey",
        "users:123",
        "unknown:value",
        "rel:",
        "rel:users",
        "rel::123",
        "rel:users:",
        "rel:users:123:extra",
        "doc:orders:456:extra",
        "node:",
        "node:user:extra",
        "edge:",
        "vec:objects",
        "vec::123",
        "idx:users:email:123",
        "idx:users:email:value:",
        "idx:users:email:value:pk:extra",
        "graph:out:start",
        "graph:out::edge",
        "graph:side:start:edge",
        "graph:in:target:",
        "graph:v2:\x01\x01\x00\x00\x00\x01a",
        "node:social:alice",
        "edge:social:link",
    };

    for (const auto key : invalid_keys) {
        EXPECT_FALSE(KeySchema::parseKey(key).has_value()) << key;
    }
}

TEST(KeySchemaCanonicalTest, RejectsReservedSeparatorInFormatterComponents) {
    EXPECT_THROW(KeySchema::makeRelationalKey("tenant:users", "1"),
                 std::invalid_argument);
    EXPECT_THROW(KeySchema::makeRelationalKey("users", "1:2"),
                 std::invalid_argument);
    EXPECT_THROW(KeySchema::makeDocumentKey("orders", "2024:01"),
                 std::invalid_argument);
    EXPECT_THROW(KeySchema::makeGraphNodeKey("users:1"),
                 std::invalid_argument);
    EXPECT_THROW(KeySchema::makeVectorKey("objects", "v:1"),
                 std::invalid_argument);
    EXPECT_THROW(KeySchema::makeSecondaryIndexKey("users", "name", "a:b", "1"),
                 std::invalid_argument);
    EXPECT_THROW(KeySchema::makeGraphOutdexKey("start:1", "edge"),
                 std::invalid_argument);
    EXPECT_THROW(KeySchema::makeGraphIndexKey("target", "edge:1"),
                 std::invalid_argument);
}

TEST(KeySchemaCanonicalTest, RejectsEmptyRequiredFormatterNamespaces) {
    EXPECT_THROW(KeySchema::makeRelationalKey("", "1"), std::invalid_argument);
    EXPECT_THROW(KeySchema::makeDocumentKey("", "1"), std::invalid_argument);
    EXPECT_THROW(KeySchema::makeVectorKey("", "1"), std::invalid_argument);
    EXPECT_THROW(KeySchema::makeSecondaryIndexKey("", "column", "value", "1"),
                 std::invalid_argument);
}

TEST(KeySchemaCanonicalTest, RoundTripsPrimaryKeysWithoutReservedSeparators) {
    const auto relational = KeySchema::makeRelationalKey("users", "user@example.com");
    const auto document = KeySchema::makeDocumentKey("orders", "order-456");
    const auto node = KeySchema::makeGraphNodeKey("node/123");
    const auto edge = KeySchema::makeGraphEdgeKey("edge_123");
    const auto vector = KeySchema::makeVectorKey("documents", "doc-789");
    const auto index =
        KeySchema::makeSecondaryIndexKey("users", "email", "u@example.com", "123");
    const auto outdex = KeySchema::makeGraphOutdexKey("node1", "edge1");
    const auto index_in = KeySchema::makeGraphIndexKey("node2", "edge2");

    EXPECT_EQ(KeySchema::parseKey(relational)->primary_key, "user@example.com");
    EXPECT_EQ(KeySchema::parseKey(document)->primary_key, "order-456");
    EXPECT_EQ(KeySchema::parseKey(node)->primary_key, "node/123");
    EXPECT_EQ(KeySchema::parseKey(edge)->primary_key, "edge_123");
    EXPECT_EQ(KeySchema::parseKey(vector)->primary_key, "doc-789");
    EXPECT_EQ(KeySchema::parseKey(index)->primary_key, "123");
    EXPECT_EQ(KeySchema::parseKey(outdex)->primary_key, "edge1");
    EXPECT_EQ(KeySchema::parseKey(index_in)->primary_key, "edge2");
}

TEST(KeySchemaCanonicalTest, PrefixFormattersAreNotCompleteKeys) {
    EXPECT_EQ(KeySchema::makeRelationalKey("users", ""), "rel:users:");
    EXPECT_EQ(KeySchema::makeVectorKey("documents", ""), "vec:documents:");
    EXPECT_EQ(
        KeySchema::makeSecondaryIndexKey("users", "email", "value", ""),
        "idx:users:email:value:");
    EXPECT_FALSE(KeySchema::parseKey("rel:users:").has_value());
    EXPECT_FALSE(KeySchema::parseKey("vec:documents:").has_value());
    EXPECT_FALSE(KeySchema::parseKey("idx:users:email:value:").has_value());
}
