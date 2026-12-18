/*
 * Focused tests for GPUTensor dtype conversion.
 *
 * GPU conversion is dispatched to native backend kernels in gpu_tensor.cpp;
 * this suite covers the real CPU conversion path available without accelerator
 * hardware and guards against reintroducing a host-side callback seam.
 */

#include <gtest/gtest.h>
#include "llm/lora_framework/gpu_tensor.h"

#include <cmath>
#include <vector>

using namespace themis::llm::lora;

namespace {

float quantize(float value, DType dtype) {
    if (dtype == DType::FLOAT16) {
        return fp16_bits_to_fp32(fp32_to_fp16_bits(value));
    }
    if (dtype == DType::BFLOAT16) {
        return bf16_bits_to_fp32(fp32_to_bf16_bits(value));
    }
    return value;
}

void expect_reduced_precision_transfer_and_arithmetic(DType dtype) {
    GPUTensor lhs({2}, Device::cpu(), dtype);
    GPUTensor rhs({2}, Device::cpu(), dtype);
    lhs.upload({1.0001f, 3.1415927f});
    rhs.upload({2.0002f, 0.5001f});

    const auto lhs_data = lhs.download();
    const auto rhs_data = rhs.download();
    EXPECT_FLOAT_EQ(lhs_data[0], quantize(1.0001f, dtype));
    EXPECT_FLOAT_EQ(rhs_data[1], quantize(0.5001f, dtype));

    auto sum = lhs + rhs;
    auto difference = lhs - rhs;
    auto product = lhs.mul(rhs);
    auto scaled = lhs * 1.7f;
    auto cloned = lhs.clone();

    EXPECT_EQ(sum.dtype(), dtype);
    EXPECT_EQ(difference.dtype(), dtype);
    EXPECT_EQ(product.dtype(), dtype);
    EXPECT_EQ(scaled.dtype(), dtype);
    EXPECT_FLOAT_EQ(
        sum.download()[0],
        quantize(quantize(1.0001f, dtype) + quantize(2.0002f, dtype), dtype));
    EXPECT_FLOAT_EQ(
        product.download()[1],
        quantize(quantize(3.1415927f, dtype) * quantize(0.5001f, dtype), dtype));
    EXPECT_FLOAT_EQ(
        scaled.download()[0],
        quantize(quantize(1.0001f, dtype) * 1.7f, dtype));
    EXPECT_EQ(cloned.dtype(), dtype);
    EXPECT_EQ(cloned.download(), lhs_data);
    cloned.fill(9.0f);
    EXPECT_EQ(lhs.download(), lhs_data);

    lhs.multiply_inplace(2.25f);
    EXPECT_FLOAT_EQ(
        lhs.download()[1],
        quantize(quantize(3.1415927f, dtype) * 2.25f, dtype));
}

} // namespace

TEST(GPUTensorDtypeConversionTest, CpuFp16ConversionPreservesQuantizedValue) {
    GPUTensor tensor({1}, Device::cpu(), DType::FLOAT32);
    tensor.upload({1.0001f});

    const auto converted = tensor.to_fp16();

    EXPECT_EQ(converted.dtype(), DType::FLOAT16);
    ASSERT_EQ(converted.download().size(), 1u);
    EXPECT_FLOAT_EQ(converted.download().front(), 1.0f);
}

TEST(GPUTensorDtypeConversionTest, CpuBf16ConversionPreservesQuantizedValue) {
    GPUTensor tensor({1}, Device::cpu(), DType::FLOAT32);
    tensor.upload({3.1415927f});

    const auto converted = tensor.to_bf16();
    const auto data = converted.download();

    EXPECT_EQ(converted.dtype(), DType::BFLOAT16);
    ASSERT_EQ(data.size(), 1u);
    EXPECT_LT(std::abs(data.front() - 3.140625f), 0.01f);
}

TEST(GPUTensorDtypeConversionTest, SameDtypeConversionReturnsIndependentTensor) {
    GPUTensor tensor({2}, Device::cpu(), DType::FLOAT32);
    tensor.upload({4.0f, 5.0f});

    auto clone = tensor.to_fp32();
    clone.upload({7.0f, 8.0f});

    EXPECT_EQ(tensor.download(), (std::vector<float>{4.0f, 5.0f}));
    EXPECT_EQ(clone.download(), (std::vector<float>{7.0f, 8.0f}));
}

TEST(GPUTensorDtypeSafetyTest, Float16UploadDownloadFillAndArithmeticUseFloat16) {
    expect_reduced_precision_transfer_and_arithmetic(DType::FLOAT16);

    GPUTensor tensor({2}, Device::cpu(), DType::FLOAT16);
    tensor.fill(1.0009f);
    EXPECT_EQ(tensor.download(),
              (std::vector<float>{quantize(1.0009f, DType::FLOAT16),
                                  quantize(1.0009f, DType::FLOAT16)}));
}

TEST(GPUTensorDtypeSafetyTest, Bfloat16UploadDownloadFillAndArithmeticUseBfloat16) {
    expect_reduced_precision_transfer_and_arithmetic(DType::BFLOAT16);

    GPUTensor tensor({2}, Device::cpu(), DType::BFLOAT16);
    tensor.fill(1.1f);
    EXPECT_EQ(tensor.download(),
              (std::vector<float>{quantize(1.1f, DType::BFLOAT16),
                                  quantize(1.1f, DType::BFLOAT16)}));
}

TEST(GPUTensorDtypeSafetyTest, MatmulAndTransposePreserveReducedDtype) {
    for (const DType dtype : {DType::FLOAT16, DType::BFLOAT16}) {
        GPUTensor lhs({2, 2}, Device::cpu(), dtype);
        GPUTensor rhs({2, 2}, Device::cpu(), dtype);
        lhs.upload({1.0f, 2.0f, 3.0f, 4.0f});
        rhs.upload({5.0f, 6.0f, 7.0f, 8.0f});

        auto product = lhs.matmul(rhs);
        auto transposed = lhs.transpose();

        EXPECT_EQ(product.dtype(), dtype);
        EXPECT_EQ(product.shape(), (std::vector<size_t>{2, 2}));
        EXPECT_EQ(product.download(),
                  (std::vector<float>{19.0f, 22.0f, 43.0f, 50.0f}));
        EXPECT_EQ(transposed.dtype(), dtype);
        EXPECT_EQ(transposed.download(),
                  (std::vector<float>{1.0f, 3.0f, 2.0f, 4.0f}));
    }
}

TEST(GPUTensorDtypeSafetyTest, BinaryOperationsRejectDtypeMismatch) {
    GPUTensor fp32({2, 2}, Device::cpu(), DType::FLOAT32);
    GPUTensor fp16({2, 2}, Device::cpu(), DType::FLOAT16);
    GPUTensor transpose_operand({2}, Device::cpu(), DType::BFLOAT16);

    EXPECT_THROW(fp32 + fp16, std::invalid_argument);
    EXPECT_THROW(fp32 - fp16, std::invalid_argument);
    EXPECT_THROW(fp32.mul(fp16), std::invalid_argument);
    EXPECT_THROW(fp32.matmul(fp16), std::invalid_argument);
    EXPECT_NO_THROW(transpose_operand.clone());
}

TEST(GPUTensorDtypeSafetyTest, TransferRejectsCountMismatchAndNullPointers) {
    GPUTensor tensor({2}, Device::cpu(), DType::FLOAT16);

    EXPECT_THROW(tensor.upload(std::vector<float>{1.0f}), std::invalid_argument);
    EXPECT_THROW(tensor.upload(nullptr, 2), std::invalid_argument);
    EXPECT_THROW(tensor.download(nullptr, 2), std::invalid_argument);
    EXPECT_THROW(tensor.download(nullptr, 1), std::invalid_argument);
}

TEST(GPUTensorDtypeSafetyTest, ZeroLengthCpuTransfersAcceptNullPointers) {
    GPUTensor tensor({0}, Device::cpu(), DType::FLOAT16);

    EXPECT_NO_THROW(tensor.upload(static_cast<const float*>(nullptr), 0));
    EXPECT_NO_THROW(tensor.download(static_cast<float*>(nullptr), 0));
    EXPECT_NO_THROW({
        const auto data = tensor.download();
        EXPECT_TRUE(data.empty());
    });
}
