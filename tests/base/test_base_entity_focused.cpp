#include <gtest/gtest.h>
#include "storage/base_entity.h"
#include "utils/serialization.h"
#include <nlohmann/json.hpp>
#include <limits>
#include <memory>
#include <stdexcept>

namespace themis { namespace storage { 

// Test 1: Guard rejects empty field_name
TEST(BaseEntitySetFieldTest, SetFieldFailsClosedForEmptyFieldName) {
    BaseEntity entity("test_pk_001");
    Value test_value = std::string("test_value");
    
    // Before: field_cache_ should be empty
    auto fields_before = entity.getAllFields();
    EXPECT_EQ(fields_before.size(), 0);
    
    // Call with empty field_name (should be silently rejected)
    entity.setField("", test_value);
    
    // After: field_cache_ should still be empty (no corruption)
    auto fields_after = entity.getAllFields();
    EXPECT_EQ(fields_after.size(), 0);
}

// Test 2: Guard accepts valid field_name
TEST(BaseEntitySetFieldTest, SetFieldAcceptsValidFieldName) {
    BaseEntity entity("test_pk_002");
    Value test_value = std::string("test_data");
    
    entity.setField("field_001", test_value);
    
    // Verify field was added
    auto fields = entity.getAllFields();
    EXPECT_EQ(fields.size(), 1);
    EXPECT_TRUE(fields.contains("field_001"));
}

// Test 3: Multiple fields can be set correctly
TEST(BaseEntitySetFieldTest, MultipleFieldsCanBeSetCorrectly) {
    BaseEntity entity("test_pk_003");
    Value val1 = std::string("data1");
    Value val2 = int64_t(42);
    Value val3 = double(3.14);
    
    entity.setField("field_a", val1);
    entity.setField("field_b", val2);
    entity.setField("field_c", val3);
    
    // Verify all fields were added
    auto fields = entity.getAllFields();
    EXPECT_EQ(fields.size(), 3);
    EXPECT_TRUE(fields.contains("field_a"));
    EXPECT_TRUE(fields.contains("field_b"));
    EXPECT_TRUE(fields.contains("field_c"));
}

// Test 4: Guard independence (empty/valid/empty/valid cycles work correctly)
TEST(BaseEntitySetFieldTest, FailClosedGuardsAreIndependent) {
    BaseEntity entity("test_pk_004");
    Value val_valid = std::string("valid_data");
    
    // Cycle: empty -> valid -> empty -> valid
    entity.setField("", val_valid);           // Empty: rejected
    EXPECT_EQ(entity.getAllFields().size(), 0);
    
    entity.setField("field_1", val_valid);    // Valid: accepted
    EXPECT_EQ(entity.getAllFields().size(), 1);
    
    entity.setField("", val_valid);           // Empty: rejected
    EXPECT_EQ(entity.getAllFields().size(), 1);
    
    entity.setField("field_2", val_valid);    // Valid: accepted
    EXPECT_EQ(entity.getAllFields().size(), 2);
    
    // Verify both valid fields are present
    auto fields = entity.getAllFields();
    EXPECT_TRUE(fields.contains("field_1"));
    EXPECT_TRUE(fields.contains("field_2"));
}

// Test 5: Field map corruption is prevented (no empty-key entries)
TEST(BaseEntitySetFieldTest, FieldMapCorruptionPrevented) {
    BaseEntity entity("test_pk_005");
    Value test_value = std::string("corruption_test");
    
    // Attempt to pollute field cache with empty field_name
    entity.setField("", test_value);
    entity.setField("", test_value);
    entity.setField("", test_value);
    
    // Verify no empty-key entries were created
    auto fields = entity.getAllFields();
    for (const auto& [key, val] : fields) {
        EXPECT_FALSE(key.empty()) << "Found empty-key entry in field map (data corruption)";
    }
    
    // Verify field cache remains empty
    EXPECT_EQ(fields.size(), 0);
    
    // Set one valid field
    entity.setField("valid_field", test_value);
    fields = entity.getAllFields();
    
    // Verify only the valid field exists, no corruption
    EXPECT_EQ(fields.size(), 1);
    EXPECT_TRUE(fields.contains("valid_field"));
    EXPECT_FALSE(fields.contains(""));
}

TEST(BaseEntityDecodeTest, MalformedBinaryIsNotCachedAsAnEmptyEntity) {
    utils::Serialization::Encoder encoder;
    encoder.beginObject(1);
    encoder.encodeString("field");
    encoder.encodeString("value");
    encoder.endObject();
    auto truncated_blob = encoder.finish();
    ASSERT_FALSE(truncated_blob.empty());
    truncated_blob.pop_back();

    BaseEntity entity("malformed-binary");
    entity.setBlob(std::move(truncated_blob));
    EXPECT_THROW(entity.getAllFields(), std::runtime_error);
    EXPECT_THROW(entity.getField("field"), std::runtime_error);
}

TEST(BaseEntityDecodeTest, RejectsTrailingBinaryData) {
    utils::Serialization::Encoder encoder;
    encoder.beginObject(0);
    encoder.endObject();
    auto blob_with_trailing_data = encoder.finish();
    blob_with_trailing_data.push_back(0xFF);

    BaseEntity entity("trailing-binary");
    entity.setBlob(std::move(blob_with_trailing_data));
    EXPECT_THROW(entity.getAllFields(), std::runtime_error);
}

TEST(BaseEntityDecodeTest, ValidEmptyBlobJsonAndBinaryRemainEmpty) {
    BaseEntity empty_blob("empty-blob");
    EXPECT_TRUE(empty_blob.getAllFields().empty());
    EXPECT_FALSE(empty_blob.hasField("missing"));

    auto empty_json = BaseEntity::fromJson("empty-json", "{}");
    EXPECT_TRUE(empty_json.getAllFields().empty());
    EXPECT_FALSE(empty_json.hasField("missing"));

    utils::Serialization::Encoder encoder;
    encoder.beginObject(0);
    encoder.endObject();
    auto empty_binary = BaseEntity::deserialize("empty-binary", encoder.finish());
    EXPECT_TRUE(empty_binary.getAllFields().empty());
    EXPECT_FALSE(empty_binary.hasField("missing"));
}

TEST(BaseEntityDecodeTest, JsonReadAndMutationPreserveStructuredFields) {
    const std::string input =
        " \n" R"({"id":"pump","location":{"type":"Point","coordinates":[10.001,50]},"_labels":["Pump","Critical"],"details":{"limits":[1,2]}})";
    auto entity = BaseEntity::fromJson("pump", input);
    ASSERT_EQ(entity.getFieldAsString("id"), "pump");
    const auto labels = entity.getFieldAsStringArray("_labels");
    ASSERT_TRUE(labels);
    EXPECT_EQ(*labels, (std::vector<std::string>{"Pump", "Critical"}));
    auto copy = entity;
    const auto original = entity.serialize();
    EXPECT_EQ(std::string(original.begin(), original.end()), input);
    const auto originalRestored = BaseEntity::deserialize("pump", original);
    EXPECT_EQ(nlohmann::json::parse(originalRestored.toJson())["location"]["type"], "Point");

    entity.setField("status", std::string("active"));
    entity.setField("empty_vector", std::vector<float>{});
    const auto empty_vector = entity.getFieldAsVector("empty_vector");
    ASSERT_TRUE(empty_vector);
    EXPECT_TRUE(empty_vector->empty());
    const auto document = nlohmann::json::parse(entity.toJson());
    EXPECT_EQ(document["location"]["coordinates"][0], 10.001);
    EXPECT_EQ(document["details"]["limits"], nlohmann::json::array({1, 2}));
    EXPECT_EQ(document["_labels"], nlohmann::json::array({"Pump", "Critical"}));
    EXPECT_EQ(document["status"], "active");
    EXPECT_FALSE(nlohmann::json::parse(copy.toJson()).contains("status"));
    const auto restored = BaseEntity::deserialize("pump", entity.serialize());
    EXPECT_EQ(nlohmann::json::parse(restored.toJson()), document);
}

TEST(BaseEntityDecodeTest, RejectsUnrepresentableJsonMutationWithoutDataLoss) {
    auto entity = BaseEntity::fromJson("pump", R"({"location":{"type":"Point"}})");
    const auto before = entity.serialize();
    EXPECT_THROW(entity.setField("payload", std::vector<uint8_t>{1, 2}), std::invalid_argument);
    EXPECT_THROW(entity.setField("value", std::numeric_limits<double>::infinity()), std::invalid_argument);
    EXPECT_EQ(entity.serialize(), before);
    EXPECT_EQ(nlohmann::json::parse(entity.toJson())["location"]["type"], "Point");
}

TEST(BaseEntityDecodeTest, BinaryFieldOnFlatJsonRemainsReadable) {
    auto entity = BaseEntity::fromJson("pump", R"({"id":"pump"})");
    const std::vector<uint8_t> bytes{1, 2, 255};
    entity.setField("payload", bytes);
    const auto restored = BaseEntity::deserialize("pump", entity.serialize());
    const auto payload = restored.getField("payload");
    ASSERT_TRUE(payload);
    EXPECT_EQ(std::get<std::vector<uint8_t>>(*payload), bytes);
}
} } // namespace themis::storage
