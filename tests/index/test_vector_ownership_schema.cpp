#include "index/detail/vector_ownership_schema.h"

#include <gtest/gtest.h>

#include <string>

namespace {

using themis::index::detail::VectorOwnership;
using themis::index::detail::VectorOwnershipDecodeError;
using themis::index::detail::decodeVectorOwnership;
using themis::index::detail::encodeVectorOwnership;
using themis::index::detail::sameVectorNamespace;

TEST(VectorOwnershipSchema, SamePrimaryKeyInDifferentCollectionsIsDistinct) {
    const VectorOwnership first{1, "tenant-a", "documents-a", "same-pk"};
    const VectorOwnership second{1, "tenant-a", "documents-b", "same-pk"};

    ASSERT_TRUE(encodeVectorOwnership(first));
    ASSERT_TRUE(encodeVectorOwnership(second));
    EXPECT_FALSE(sameVectorNamespace(first, second));
    EXPECT_NE(first, second);
}

TEST(VectorOwnershipSchema, ExactTenantAndCollectionDefineNamespace) {
    const VectorOwnership authorized{1, "tenant-a", "documents", "pk-1"};
    const VectorOwnership same_namespace_different_pk{
        1, "tenant-a", "documents", "pk-2"};
    const VectorOwnership other_tenant{1, "tenant-b", "documents", "pk-1"};
    const VectorOwnership other_collection{
        1, "tenant-a", "private-documents", "pk-1"};

    EXPECT_TRUE(sameVectorNamespace(authorized, same_namespace_different_pk));
    EXPECT_FALSE(sameVectorNamespace(authorized, other_tenant));
    EXPECT_FALSE(sameVectorNamespace(authorized, other_collection));
}

TEST(VectorOwnershipSchema, VersionedIdentityRoundTripsExactly) {
    const VectorOwnership original{1, "tenant-a", "documents", "logical:pk-17"};
    const auto persisted_value = encodeVectorOwnership(original);

    ASSERT_TRUE(persisted_value);
    // Simulate storage-value lifetime/reopen: decoding uses only the durable
    // bytes and does not consult manager state or key-name conventions.
    const std::string reopened_value(*persisted_value);
    const auto restored = decodeVectorOwnership(reopened_value);

    ASSERT_TRUE(restored);
    EXPECT_EQ(*restored.value, original);
}

TEST(VectorOwnershipSchema, RejectsLegacyUnownedAndUnknownVersionRecords) {
    EXPECT_EQ(decodeVectorOwnership("").error,
              VectorOwnershipDecodeError::Missing);
    EXPECT_EQ(decodeVectorOwnership("legacy vector entity").error,
              VectorOwnershipDecodeError::BadMagic);

    const auto encoded = encodeVectorOwnership(
        VectorOwnership{1, "tenant-a", "documents", "pk-1"});
    ASSERT_TRUE(encoded);
    std::string future_version = *encoded;
    future_version[5] = '\0';
    future_version[6] = '\2';
    EXPECT_EQ(decodeVectorOwnership(future_version).error,
              VectorOwnershipDecodeError::UnsupportedVersion);
}

TEST(VectorOwnershipSchema, RejectsMalformedAndTrailingMetadata) {
    const auto encoded = encodeVectorOwnership(
        VectorOwnership{1, "tenant-a", "documents", "pk-1"});
    ASSERT_TRUE(encoded);

    EXPECT_EQ(decodeVectorOwnership(std::string_view(*encoded).substr(0, 9)).error,
              VectorOwnershipDecodeError::Truncated);
    std::string trailing = *encoded;
    trailing.push_back('x');
    EXPECT_EQ(decodeVectorOwnership(trailing).error,
              VectorOwnershipDecodeError::TrailingData);
    EXPECT_FALSE(encodeVectorOwnership(VectorOwnership{1, "", "documents", "pk-1"}));
    EXPECT_FALSE(encodeVectorOwnership(VectorOwnership{2, "tenant-a", "documents", "pk-1"}));
}

} // namespace
