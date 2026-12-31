#include <gtest/gtest.h>

#include "storage/key_schema.h"

#include <stdexcept>

using namespace themis;

TEST(KeySchemaLegacyDirectoryTest, CanonicalParserRejectsUnprefixedAndMalformedKeys) {
    EXPECT_TRUE(KeySchema::parseKey("rel:users:123").has_value());
    EXPECT_TRUE(KeySchema::parseKey("vec:documents:doc1").has_value());
    EXPECT_FALSE(KeySchema::parseKey("users:123").has_value());
    EXPECT_FALSE(KeySchema::parseKey("simplekey").has_value());
    EXPECT_FALSE(KeySchema::parseKey("rel:users").has_value());
    EXPECT_FALSE(KeySchema::parseKey("rel:users:").has_value());
}

TEST(KeySchemaLegacyDirectoryTest, CanonicalFormattersRejectReservedSeparators) {
    EXPECT_THROW(KeySchema::makeRelationalKey("users", "1:2"),
                 std::invalid_argument);
    EXPECT_THROW(KeySchema::makeSecondaryIndexKey("users", "email", "a:b", "1"),
                 std::invalid_argument);
}
