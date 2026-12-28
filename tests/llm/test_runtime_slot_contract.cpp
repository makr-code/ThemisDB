#include "llm/runtime_slot.h"

#include <gtest/gtest.h>

#include <limits>
#include <string>
#include <vector>

namespace {

using namespace themis::llm;

const std::string kModelDigest =
    "1111111111111111111111111111111111111111111111111111111111111111";
const std::string kQuantizationDigest =
    "2222222222222222222222222222222222222222222222222222222222222222";
const std::string kPlacementDigest =
    "3333333333333333333333333333333333333333333333333333333333333333";
const std::string kAdapterDigest =
    "4444444444444444444444444444444444444444444444444444444444444444";

RuntimeSlotConfig config() {
    RuntimeSlotConfig result;
    result.runtime_backend = "cuda";
    result.identity.runtime_slot_id = "slot-a";
    result.identity.model_id = "model-a";
    result.identity.artifact_sha256 = kModelDigest;
    result.identity.quantization_digest = kQuantizationDigest;
    result.identity.placement_decision_digest = kPlacementDigest;

    result.placement.schema_version = 4;
    result.placement.runtime_slot_id = "slot-a";
    result.placement.model_id = "model-a";
    result.placement.artifact_sha256 = kModelDigest;
    result.placement.quantization = "q4";
    result.placement.quantization_digest = kQuantizationDigest;
    result.placement.effective_backend = "cuda";
    result.placement.host_inventory_generation = 7;
    result.placement.decision_digest = kPlacementDigest;
    result.placement.reason_code = ModelSelectionReasonCode::Selected;
    result.placement.device_reservations.push_back({
        "gpu:0", "cuda", 40, 1000, 200, 300, 0
    });
    result.placement.adapter_bytes = 0;
    result.runtime_slot_digest = runtimeSlotDigest(result);
    return result;
}

void reseal(RuntimeSlotConfig& value) {
    value.runtime_slot_digest = runtimeSlotDigest(value);
}

TEST(RuntimeSlotContract, AcceptsExactSlotIdentity) {
    EXPECT_TRUE(validateRuntimeSlot(config()).ok());
    const auto request = runtimeModelLeaseRequest(config());
    ASSERT_TRUE(request.ok());
    EXPECT_EQ(request.value->reservation_id, "runtime-slot:slot-a");
    EXPECT_EQ(request.value->vram_bytes.at("gpu:0"), 1500);
}

TEST(RuntimeSlotContract, DecodesCanonicalBootstrapConfig) {
    const auto expected = config();
    const auto decoded =
        runtimeSlotConfigFromJson(expected.toJson());
    EXPECT_EQ(decoded.toJson(), expected.toJson());
    EXPECT_TRUE(validateRuntimeSlot(decoded).ok());
}

TEST(RuntimeSlotContract, RejectsIncompleteHostInventory) {
    EXPECT_THROW(modelHostInventoryFromJson(nlohmann::json{
                     {"schema_version", 1},
                     {"generation", 0}}),
                 nlohmann::json::exception);
}

TEST(RuntimeSlotContract, RejectsDuplicateSlot) {
    const auto one = config();
    std::vector<RuntimeSlotConfig> values{one, one};
    EXPECT_EQ(validateRuntimeSlots(values).code,
              RuntimeSlotErrorCode::DuplicateSlot);
}

TEST(RuntimeSlotContract, RejectsDuplicateDevice) {
    auto value = config();
    value.placement.device_reservations.push_back(
        value.placement.device_reservations.front());
    reseal(value);
    EXPECT_EQ(validateRuntimeSlot(value).code,
              RuntimeSlotErrorCode::DuplicateDevice);
}

TEST(RuntimeSlotContract, RejectsReservationOverflow) {
    auto value = config();
    auto& reservation = value.placement.device_reservations.front();
    reservation.model_bytes = std::numeric_limits<std::uint64_t>::max();
    reseal(value);
    EXPECT_EQ(validateRuntimeSlot(value).code,
              RuntimeSlotErrorCode::ReservationOverflow);
}

TEST(RuntimeSlotContract, RejectsDigestAndSlotMismatch) {
    auto value = config();
    value.runtime_slot_digest.assign(64, '0');
    EXPECT_EQ(validateRuntimeSlot(value).code,
              RuntimeSlotErrorCode::DigestMismatch);

    value = config();
    value.placement.runtime_slot_id = "slot-b";
    reseal(value);
    EXPECT_EQ(validateRuntimeSlot(value).code,
              RuntimeSlotErrorCode::SlotMismatch);
}

TEST(RuntimeSlotContract, RejectsInvalidLoraBinding) {
    auto value = config();
    value.lora_bindings.push_back({
        "adapter-a", kAdapterDigest, "slot-other", "model-a",
        kModelDigest, 50
    });
    value.placement.device_reservations.front().adapter_bytes = 50;
    value.placement.adapter_bytes = 50;
    reseal(value);
    EXPECT_EQ(validateRuntimeSlot(value).code,
              RuntimeSlotErrorCode::InvalidLoraBinding);
}

TEST(RuntimeSlotContract, AcceptsExactLoraBinding) {
    auto value = config();
    value.placement.device_reservations.front().adapter_bytes = 50;
    value.placement.adapter_bytes = 50;
    value.lora_bindings.push_back({
        "adapter-a", kAdapterDigest, "slot-a", "model-a",
        kModelDigest, 50
    });
    reseal(value);
    EXPECT_TRUE(validateRuntimeSlot(value).ok());
    EXPECT_TRUE(runtimeModelLeaseRequest(value).ok());
}

TEST(RuntimeSlotContract, RejectsIncompatibleModelIdentity) {
    auto value = config();
    value.placement.model_id = "model-b";
    reseal(value);
    EXPECT_EQ(validateRuntimeSlot(value).code,
              RuntimeSlotErrorCode::IncompatibleModelIdentity);

    value = config();
    value.lora_bindings.push_back({
        "adapter-a", kAdapterDigest, "slot-a", "model-b",
        kModelDigest, 50
    });
    value.placement.device_reservations.front().adapter_bytes = 50;
    value.placement.adapter_bytes = 50;
    reseal(value);
    EXPECT_EQ(validateRuntimeSlot(value).code,
              RuntimeSlotErrorCode::IncompatibleModelIdentity);
}

} // namespace

