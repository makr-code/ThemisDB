#include <gtest/gtest.h>

#include "llm/lora_framework/lora_layers.h"
#include "llm/lora_framework/detail/batched_mt19937.h"
#include <random>

using namespace themis::llm::lora;

TEST(LoRAGradientLifecycle, MatmulMatchesOrderedScalarAcrossBlocksAndEmptyDimensions) {
    std::mt19937 engine(54321u);
    std::uniform_real_distribution<float> distribution(-0.5f, 0.5f);
    for (const size_t rows : {0u, 1u, 3u}) {
        for (const size_t inner : {0u, 1u, 8u, 31u, 4096u}) {
            for (const size_t columns : {0u, 1u, 7u, 8u, 9u, 17u}) {
                SCOPED_TRACE(::testing::Message() << rows << "x" << inner << "x" << columns);
                Tensor lhs({rows, inner});
                Tensor rhs({inner, columns});
                for (auto& value : lhs.data()) {
                    value = distribution(engine);
                }
                for (auto& value : rhs.data()) {
                    value = distribution(engine);
                }
                const auto actual = lhs.matmul(rhs);
                ASSERT_EQ(actual.shape(), (std::vector<size_t>{rows, columns}));
                for (size_t i = 0; i < rows; ++i) {
                    for (size_t j = 0; j < columns; ++j) {
                        float expected = 0.0f;
                        for (size_t k = 0; k < inner; ++k) {
                            expected += lhs.data()[i * inner + k] * rhs.data()[k * columns + j];
                        }
                        ASSERT_EQ(actual.data()[i * columns + j], expected);
                    }
                }
            }
        }
    }
}

TEST(LoRAGradientLifecycle, BatchedInitializationPreservesStandardRandomStream) {
    for (const auto seed : {0u, 1u, 12345u, UINT32_MAX}) {
        SCOPED_TRACE(seed);
        std::mt19937 reference(seed);
        detail::BatchedMt19937 actual(seed);
        for (std::size_t i = 0; i < 100000; ++i) {
            ASSERT_EQ(actual(), reference()) << "sample " << i;
        }
    }
}

TEST(LoRAGradientLifecycle, BatchedUniformMatchesStandardDistributionAcrossPartialBlocks) {
    for (const auto seed : {0u, 12345u, UINT32_MAX}) {
        SCOPED_TRACE(seed);
        std::mt19937 reference(seed);
        detail::BatchedMt19937 actual(seed);
        for (const float bound : {0.0f, 0.08838835f, 1.0f}) {
            std::uniform_real_distribution<float> distribution(-bound, bound);
            for (const std::size_t size : {0u, 1u, 7u, 8u, 9u, 623u, 624u, 631u, 24576u}) {
                SCOPED_TRACE(::testing::Message() << "bound=" << bound << ", size=" << size);
                std::vector<float> values(size);
                actual.fill_uniform(values, -bound, bound);
                for (float value : values) {
                    ASSERT_EQ(value, distribution(reference));
                }
                ASSERT_EQ(actual(), reference());
            }
        }
    }
}

TEST(LoRAGradientLifecycle, AllocatesGradientsOnFirstBackward) {
    LoRALayer layer(4, 4, 2);
    auto params = layer.parameters();
    ASSERT_EQ(params.size(), 2u);
    ASSERT_NE(params[0], nullptr);
    ASSERT_NE(params[1], nullptr);
    EXPECT_FALSE(params[0]->grad);
    EXPECT_FALSE(params[1]->grad);

    Tensor input({1, 4}, 0.5f);
    Tensor grad_output({1, 4}, 1.0f);
    const Tensor output = layer.forward(input);
    const Tensor grad_input = layer.backward(grad_output);

    EXPECT_EQ(output.shape(), (std::vector<size_t>{1, 4}));
    EXPECT_EQ(grad_input.shape(), (std::vector<size_t>{1, 4}));
    EXPECT_TRUE(params[0]->grad);
    EXPECT_TRUE(params[1]->grad);
}

TEST(LoRAGradientLifecycle, BackwardMatchesOrderedScalarReference) {
    // Cover rank blocks, SIMD blocks, scalar tails, and the gated dimensions
    // with nonzero weights/inputs/gradients (including cancellation).
    std::mt19937 engine(12345u);
    std::uniform_real_distribution<float> distribution(-0.5f, 0.5f);
    for (const size_t rank : {1u, 2u, 3u, 4u, 5u, 7u, 8u, 9u, 12u}) {
        for (const size_t dim : {1u, 7u, 8u, 9u, 17u, 4096u}) {
            SCOPED_TRACE(::testing::Message() << "rank=" << rank << ", dim=" << dim);
            const size_t in_dim = dim == 4096 ? dim : 5;
            constexpr float scaling = -0.375f;
            LoRALayer layer(in_dim, dim, rank, scaling);
            Tensor B({in_dim, rank});
            Tensor A({rank, dim});
            Tensor input({1, in_dim});
            Tensor gradient({1, dim});
            for (Tensor* tensor : {&B, &A, &input, &gradient}) {
                for (auto& value : tensor->data()) {
                    value = distribution(engine);
                }
            }
            layer.set_weights(B, A);
            const Tensor output = layer.forward(input);
            ASSERT_EQ(output.shape(), gradient.shape());
            const auto parameters = layer.parameters();
            Tensor* previous_grad_B = nullptr;
            Tensor* previous_grad_A = nullptr;
            for (int pass = 0; pass < 2; ++pass) {
                SCOPED_TRACE(pass);
                Tensor projection({1, rank});
                Tensor projected_gradient({1, rank});
                Tensor expected_A({rank, dim});
                Tensor expected_B({in_dim, rank});
                Tensor expected_input({1, in_dim});
                for (size_t r = 0; r < rank; ++r) {
                    float sum = 0.0f;
                    for (size_t d = 0; d < in_dim; ++d) {
                        sum += input[d] * B[d * rank + r];
                    }
                    projection[r] = sum;
                    sum = 0.0f;
                    for (size_t o = 0; o < dim; ++o) {
                        sum += gradient[o] * A[r * dim + o];
                    }
                    projected_gradient[r] = sum * scaling;
                    const float scaled_projection = projection[r] * scaling;
                    for (size_t o = 0; o < dim; ++o) {
                        expected_A[r * dim + o] = scaled_projection * gradient[o];
                    }
                }
                for (size_t d = 0; d < in_dim; ++d) {
                    float sum = 0.0f;
                    for (size_t r = 0; r < rank; ++r) {
                        expected_B[d * rank + r] = input[d] * projected_gradient[r];
                        sum += projected_gradient[r] * B[d * rank + r];
                    }
                    expected_input[d] = sum;
                }
                const Tensor actual_input = layer.backward(gradient);
                // Exact equality, not a relaxed error tolerance.
                EXPECT_EQ(actual_input.data(), expected_input.data());
                ASSERT_TRUE(parameters[0]->grad);
                ASSERT_TRUE(parameters[1]->grad);
                EXPECT_EQ(parameters[0]->grad->data(), expected_B.data());
                EXPECT_EQ(parameters[1]->grad->data(), expected_A.data());
                if (pass != 0) {
                    EXPECT_EQ(parameters[0]->grad.get(), previous_grad_B);
                    EXPECT_EQ(parameters[1]->grad.get(), previous_grad_A);
                }
                previous_grad_B = parameters[0]->grad.get();
                previous_grad_A = parameters[1]->grad.get();
                for (auto& value : gradient.data()) {
                    value = distribution(engine);
                }
            }
        }
    }
}

TEST(LoRAGradientLifecycle, RankOneBackwardAcceptsExistingGradientAsOutputGradient) {
    // grad_A has the same shape as grad_output at rank one. SIMD must not
    // assume that these two tensors never alias.
    LoRALayer layer(5, 17, 1, 0.75f);
    auto weights = layer.get_weights();
    weights.first.fill(0.25f);
    weights.second.fill(-0.5f);
    layer.set_weights(weights.first, weights.second);
    const Tensor output = layer.forward(Tensor({1, 5}, 0.125f));
    ASSERT_EQ(output.shape(), (std::vector<size_t>{1, 17}));
    const Tensor warmup = layer.backward(Tensor({1, 17}, 0.375f));
    ASSERT_EQ(warmup.shape(), (std::vector<size_t>{1, 5}));
    const auto parameters = layer.parameters();
    const Tensor gradient = parameters[1]->grad->clone();
    const Tensor expected = layer.backward(gradient);
    const Tensor expected_A = parameters[1]->grad->clone();
    const Tensor expected_B = parameters[0]->grad->clone();
    parameters[1]->grad->data() = gradient.data();
    const Tensor actual = layer.backward(*parameters[1]->grad);
    EXPECT_EQ(actual.data(), expected.data());
    EXPECT_EQ(parameters[1]->grad->data(), expected_A.data());
    EXPECT_EQ(parameters[0]->grad->data(), expected_B.data());
}
