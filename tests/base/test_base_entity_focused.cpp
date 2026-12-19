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

TEST(BaseEntityDecodeTest, ParseStatusPreservesFailureAndResetsWithBlob) {
    auto entity = BaseEntity::fromJson("malformed", R"({"score":)");
    EXPECT_FALSE(entity.isParseSuccessful());
    EXPECT_FALSE(entity.isParseSuccessful());
    EXPECT_THROW(entity.getAllFields(), std::runtime_error);

    entity.setBlob({}, BaseEntity::Format::JSON);
    EXPECT_TRUE(entity.isParseSuccessful());
    EXPECT_TRUE(entity.getAllFields().empty());

    entity.setBlob({0xFF}, BaseEntity::Format::BINARY);
    EXPECT_FALSE(entity.isParseSuccessful());
    EXPECT_THROW(entity.getAllFields(), std::runtime_error);
}

TEST(BaseEntityDecodeTest, ParseStatusAcceptsValidJson) {
    auto entity = BaseEntity::fromJson("valid", R"({"name":"ThemisDB"})");
    EXPECT_TRUE(entity.isParseSuccessful());
    EXPECT_EQ(entity.getFieldAsString("name"), "ThemisDB");
}

TEST(BaseEntityDecodeTest, ScalarIndexEncodingCoversJsonScalarTypes) {
    const Value string_value{std::string("ThemisDB")};
    const Value integer_value{int64_t{42}};
    const Value double_value{1.25};
    const Value boolean_value{true};

    EXPECT_EQ(BaseEntity::encodeScalarIndexValue(string_value), "s:ThemisDB");
    EXPECT_EQ(BaseEntity::encodeScalarIndexValue(integer_value), "i:42");
    EXPECT_EQ(BaseEntity::encodeScalarIndexValue(double_value), "d:1.25");
    EXPECT_EQ(BaseEntity::encodeScalarIndexValue(boolean_value), "b:true");
    EXPECT_FALSE(BaseEntity::encodeScalarIndexValue(
        std::numeric_limits<double>::infinity()));
    EXPECT_FALSE(BaseEntity::encodeScalarIndexValue(
        std::vector<float>{1.0f}));

    BaseEntity entity("scalars");
    entity.setField("string", string_value);
    entity.setField("integer", integer_value);
    entity.setField("double", double_value);
    entity.setField("boolean", boolean_value);
    EXPECT_EQ(entity.getFieldAsString("string"), "ThemisDB");
    EXPECT_EQ(entity.getFieldAsString("integer"), "42");
    EXPECT_EQ(entity.getFieldAsString("double"), "1.25");
    EXPECT_EQ(entity.getFieldAsString("boolean"), "true");
    EXPECT_EQ(entity.extractField("string"), "s:ThemisDB");
    EXPECT_EQ(entity.extractField("integer"), "i:42");
    EXPECT_EQ(entity.extractField("double"), "d:1.25");
    EXPECT_EQ(entity.extractField("boolean"), "b:true");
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

TEST(BaseEntityDecodeTest, DeserializeMovedBlobRetainsJsonAndBinaryFormats) {
    BaseEntity::Blob json_blob = {'{', '"', 'n', '"', ':', '1', '}'};
    auto json_entity = BaseEntity::deserialize("moved-json", std::move(json_blob));
    EXPECT_EQ(nlohmann::json::parse(json_entity.toJson())["n"], 1);

    BaseEntity binary_source("moved-binary");
    binary_source.setField("name", std::string("ThemisDB"));
    auto binary_blob = binary_source.serialize();
    auto binary_entity =
        BaseEntity::deserialize("moved-binary", std::move(binary_blob));
    EXPECT_EQ(binary_entity.getFieldAsString("name"), "ThemisDB");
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

TEST(BaseEntityDecodeTest, JsonMutationPreservesStructuredFloatArrays) {
    const std::string input =
        R"({"embedding":[0.123456789,-2.5,3.4028234e38],"nested":{"weights":[1.25,2.5]}})";
    auto entity = BaseEntity::fromJson("vectors", input);

    entity.setField("revision", int64_t{2});

    const auto document = nlohmann::json::parse(entity.toJson());
    EXPECT_DOUBLE_EQ(document["embedding"][0], 0.123456789);
    EXPECT_DOUBLE_EQ(document["embedding"][1], -2.5);
    EXPECT_DOUBLE_EQ(document["embedding"][2], 3.4028234e38);
    EXPECT_EQ(document["nested"]["weights"], nlohmann::json::array({1.25, 2.5}));
    EXPECT_EQ(document["revision"], 2);
}

TEST(BaseEntityDecodeTest, JsonArrayOutsideFloatRangeIsNotMaterialized) {
    auto entity = BaseEntity::fromJson(
        "vectors", R"({"embedding":[1e39],"negative":[-1e39],"status":"stable"})");

    EXPECT_FALSE(entity.getFieldAsVector("embedding"));
    EXPECT_FALSE(entity.getFieldAsVector("negative"));
    ASSERT_EQ(entity.getFieldAsString("status"), "stable");
    entity.setField("revision", int64_t{2});
    EXPECT_EQ(nlohmann::json::parse(entity.toJson())["embedding"],
              nlohmann::json::array({1e39}));
}

TEST(BaseEntityDecodeTest, RejectsUnrepresentableJsonMutationWithoutDataLoss) {
    auto entity = BaseEntity::fromJson("pump", R"({"location":{"type":"Point"}})");
    const auto before = entity.serialize();
    EXPECT_THROW(entity.setField("payload", std::vector<uint8_t>{1, 2}), std::invalid_argument);
    EXPECT_THROW(entity.setField("value", std::numeric_limits<double>::infinity()), std::invalid_argument);
    EXPECT_THROW(
        entity.setField("vector",
                        std::vector<float>{std::numeric_limits<float>::infinity()}),
        std::invalid_argument);
    EXPECT_EQ(entity.serialize(), before);
    EXPECT_EQ(nlohmann::json::parse(entity.toJson())["location"]["type"], "Point");
}

TEST(BaseEntityDecodeTest, RejectsBinaryFieldNextToStructuredFloatArrayWithoutDataLoss) {
    auto entity = BaseEntity::fromJson("vectors", R"({"embedding":[1.0,2.0]})");
    const auto before = entity.serialize();

    EXPECT_THROW(entity.setField("payload", std::vector<uint8_t>{0, 1, 255}),
                 std::invalid_argument);
    EXPECT_EQ(entity.serialize(), before);
    EXPECT_EQ(nlohmann::json::parse(entity.toJson())["embedding"],
              nlohmann::json::array({1.0, 2.0}));
}

TEST(BaseEntityDecodeTest, BinaryFieldOnFlatJsonRemainsReadable) {
    auto entity = BaseEntity::fromJson("pump", R"({"id":"pump"})");
    const std::vector<uint8_t> bytes{1, 2, 255};
    entity.setField("payload", bytes);
    const auto restored = BaseEntity::deserialize("pump", entity.serialize());
    const auto payload = restored.getField("payload");
    ASSERT_TRUE(payload);
    EXPECT_EQ(std::get<std::vector<uint8_t>>(*payload), bytes);
    EXPECT_EQ(nlohmann::json::parse(restored.toJson())["payload"],
              nlohmann::json::array({1, 2, 255}));
}

TEST(BaseEntityDecodeTest, BinaryToJsonEscapesNamesAndPreservesFloatValues) {
    const std::string unusual_name = "field\"with\\controls\n";
    BaseEntity entity(
        "binary-json",
        BaseEntity::FieldMap{
            {unusual_name, std::string("value")},
            {"vector", std::vector<float>{0.123456789F, -2.5F}}});

    const auto document = nlohmann::json::parse(entity.toJson());
    EXPECT_EQ(document.at(unusual_name), "value");
    EXPECT_FLOAT_EQ(document["vector"][0].get<float>(), 0.123456789F);
    EXPECT_EQ(document["vector"][1], -2.5);
}

TEST(BaseEntityDecodeTest, MalformedJsonMutationIsAtomic) {
    auto entity = BaseEntity::fromJson("malformed", R"({"valid":1,"broken":[})");
    const auto before = entity.serialize();

    EXPECT_THROW(entity.setField("valid", int64_t{2}), std::runtime_error);
    EXPECT_EQ(entity.serialize(), before);
    EXPECT_THROW(entity.toJson(), std::runtime_error);
}

TEST(BaseEntityDecodeTest, BinaryNonFiniteNumbersCannotProduceInvalidJson) {
    BaseEntity scalar(
        "non-finite",
        BaseEntity::FieldMap{{"value", std::numeric_limits<double>::quiet_NaN()}});
    BaseEntity vector(
        "non-finite",
        BaseEntity::FieldMap{
            {"value", std::vector<float>{std::numeric_limits<float>::infinity()}}});

    EXPECT_THROW(scalar.toJson(), std::invalid_argument);
    EXPECT_THROW(vector.toJson(), std::invalid_argument);
}
} } // namespace themis::storage
