#pragma once

#include "tensor/tensor_index.h"

namespace themis::tensor::detail {

// Manager-only factory; the public two-argument factory remains unchanged.
[[nodiscard]] std::unique_ptr<ITensorIndex>
createFlatTensorIndexWithDimension(size_t max_rank, double epsilon, size_t dim);

} // namespace themis::tensor::detail
