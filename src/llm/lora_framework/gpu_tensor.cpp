/**
 * @file gpu_tensor.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 84/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "llm/lora_framework/gpu_tensor.h"
#include "llm/lora_framework/lora_layers.h"
#include "llm/lora_framework/cuda_kernels.h"
#include "llm/lora_framework/hip_kernels.h"
#ifdef THEMIS_ENABLE_CUDA
#include "llm/lora_framework/cuda_fp16_kernels.h"
#include "llm/lora_framework/cuda_bf16_kernels.h"
#endif
#include <cstring>
#include <cmath>
#include <algorithm>
#include <random>
#include <stdexcept>
#include <numeric>
#include <limits>

namespace themis {
namespace llm {
namespace lora {

namespace {

void validate_dtype(DType dtype) {
    switch (dtype) {
        case DType::FLOAT32:
        case DType::FLOAT16:
        case DType::BFLOAT16:
            return;
    }
    throw std::invalid_argument("Unsupported tensor dtype");
}

size_t checked_storage_bytes(size_t count, DType dtype) {
    validate_dtype(dtype);
    const size_t element_bytes = dtype_size(dtype);
    if (count > std::numeric_limits<size_t>::max() / element_bytes) {
        throw std::overflow_error("Tensor storage size overflow");
    }
    return count * element_bytes;
}

float quantize_float(float value, DType dtype) {
    validate_dtype(dtype);
    switch (dtype) {
        case DType::FLOAT32:
            return value;
        case DType::FLOAT16:
            return fp16_bits_to_fp32(fp32_to_fp16_bits(value));
        case DType::BFLOAT16:
            return bf16_bits_to_fp32(fp32_to_bf16_bits(value));
    }
    throw std::invalid_argument("Unsupported tensor dtype");
}

void require_matching_dtype(const GPUTensor& lhs, const GPUTensor& rhs,
                            const char* operation) {
    if (lhs.dtype() != rhs.dtype()) {
        throw std::invalid_argument(
            std::string(operation) + " requires matching tensor dtypes");
    }
}

#ifdef THEMIS_ENABLE_CUDA
void check_cuda(cudaError_t status, const char* operation) {
    if (status != cudaSuccess) {
        throw std::runtime_error(
            std::string(operation) + " failed: " + cudaGetErrorString(status));
    }
}
#endif

#ifdef THEMIS_ENABLE_HIP
void check_hip(hipError_t status, const char* operation) {
    if (status != hipSuccess) {
        throw std::runtime_error(
            std::string(operation) + " failed: " + hipGetErrorString(status));
    }
}
#endif

} // namespace

/**
 * @brief Static memory manager instance
 * @return Return value.
 * @details Implements get_memory_manager without additional internal calls.
 */
GPUMemoryManager& GPUTensor::get_memory_manager() {
    static GPUMemoryManager manager;
    return manager;
}

// ============================================================================
// Constructors and Destructor
// ============================================================================

GPUTensor::GPUTensor(const std::vector<size_t>& shape, const Device& device, DType dtype)
    : shape_(shape), device_(device), dtype_(dtype) {
    validate_dtype(dtype_);

    if (is_cpu()) {
        // CPU storage is float-backed, but every value is kept quantized to the
        // declared dtype at the public transfer and arithmetic boundaries.
        cpu_data_.resize(size(), 0.0f);
    } else {
        // Allocate GPU memory with appropriate dtype
        allocate_gpu_memory();
    }
}

GPUTensor::GPUTensor(const std::vector<size_t>& shape, float value, const Device& device, DType dtype)
    : GPUTensor(shape, device, dtype) {
    fill(value);
}

GPUTensor::~GPUTensor() {
    if (is_gpu()) {
        free_gpu_memory();
    }
}

GPUTensor::GPUTensor(GPUTensor&& other) noexcept
    : shape_(std::move(other.shape_))
    , device_(other.device_)
    , dtype_(other.dtype_)
    , cpu_data_(std::move(other.cpu_data_))
    , gpu_data_(other.gpu_data_)
    , allocator_(other.allocator_)
    , grad(std::move(other.grad))
    , requires_grad(other.requires_grad) {
    
    other.gpu_data_ = nullptr;
    other.allocator_ = nullptr;
}

GPUTensor& GPUTensor::operator=(GPUTensor&& other) noexcept {
    if (this != &other) {
        if (is_gpu()) {
            free_gpu_memory();
        }
        
        shape_ = std::move(other.shape_);
        device_ = other.device_;
        dtype_ = other.dtype_;
        cpu_data_ = std::move(other.cpu_data_);
        gpu_data_ = other.gpu_data_;
        allocator_ = other.allocator_;
        grad = std::move(other.grad);
        requires_grad = other.requires_grad;
        
        other.gpu_data_ = nullptr;
        other.allocator_ = nullptr;
    }
    return *this;
}

// ============================================================================
// Device Management
// ============================================================================

GPUTensor GPUTensor::to(const Device& target_device) const {
    if (device_ == target_device) {
        return clone();
    }
    
    /**
     * @brief Create new tensor on target device
     * @param[in] shape_ Input parameter.
     * @param[in] target_device Input parameter.
     * @return Return value.
     */
    GPUTensor result(shape_, target_device, dtype_);
    
    // Transfer data
    if (is_cpu() && !result.is_cpu()) {
        // CPU → GPU
        result.upload(cpu_data_);
    } else if (!is_cpu() && result.is_cpu()) {
        // GPU → CPU
        result.cpu_data_ = download();
    } else if (!is_cpu() && !result.is_cpu()) {
        // GPU → GPU (via CPU staging)
        auto temp_data = download();
        result.upload(temp_data);
    }
    
    return result;
}

/**
 * @brief To inplace.
 * @param[in] target_device Input parameter.
 * @details Calls: to(), std::move().
 */
void GPUTensor::to_inplace(const Device& target_device) {
    if (device_ == target_device) {
        return;
    }
    
    // Transfer data and change device
    auto temp = to(target_device);
    *this = std::move(temp);
}

// ============================================================================
// Data Access
// ============================================================================

size_t GPUTensor::size() const {
    size_t result = 1;
    for (const size_t dimension : shape_) {
        if (dimension != 0 &&
            result > std::numeric_limits<size_t>::max() / dimension) {
            throw std::overflow_error("Tensor element count overflow");
        }
        result *= dimension;
    }
    return result;
}

std::vector<float> GPUTensor::cpu_data() const {
    if (is_cpu()) {
        return cpu_data_;
    } else {
        return download();
    }
}

/**
 * @brief Upload.
 * @param[in] data Input parameter.
 * @param[in] count Input parameter.
 * @throws std::invalid_argument if an error occurs.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: size(), is_cpu(), std::memcpy(), data().
 */
void GPUTensor::upload(const float* data, size_t count) {
    if (count != size()) {
        throw std::invalid_argument("Upload size mismatch");
    }
    if (count != 0 && data == nullptr) {
        throw std::invalid_argument("Upload data pointer is null");
    }

    const size_t storage_bytes = checked_storage_bytes(count, dtype_);
    if (is_cpu()) {
        for (size_t i = 0; i < count; ++i) {
            cpu_data_[i] = quantize_float(data[i], dtype_);
        }
    } else {
        if (dtype_ == DType::FLOAT32) {
            if (!allocator_->upload(gpu_data_, data, storage_bytes)) {
                throw std::runtime_error("Failed to upload data to GPU");
            }
            return;
        }

        std::vector<uint16_t> native_data(count);
        for (size_t i = 0; i < count; ++i) {
            native_data[i] = dtype_ == DType::FLOAT16
                ? fp32_to_fp16_bits(data[i])
                : fp32_to_bf16_bits(data[i]);
        }
        if (!allocator_->upload(gpu_data_, native_data.data(), storage_bytes)) {
            throw std::runtime_error("Failed to upload data to GPU");
        }
    }
}

/**
 * @brief Upload.
 * @param[in] data Input parameter.
 * @details Calls: data(), size().
 */
void GPUTensor::upload(const std::vector<float>& data) {
    upload(data.data(),data.size());
}

void GPUTensor::download(float* data, size_t count) const {
    if (count != size()) {
        throw std::invalid_argument("Download size mismatch");
    }
    if (count != 0 && data == nullptr) {
        throw std::invalid_argument("Download data pointer is null");
    }
    if (count == 0) {
        return;
    }

    const size_t storage_bytes = checked_storage_bytes(count, dtype_);
    if (is_cpu()) {
        std::memcpy(data, cpu_data_.data(), count * sizeof(float));
    } else {
        if (dtype_ == DType::FLOAT32) {
            if (!allocator_->download(data, gpu_data_, storage_bytes)) {
                throw std::runtime_error("Failed to download data from GPU");
            }
            return;
        }

        std::vector<uint16_t> native_data(count);
        if (!allocator_->download(native_data.data(), gpu_data_, storage_bytes)) {
            throw std::runtime_error("Failed to download data from GPU");
        }
        for (size_t i = 0; i < count; ++i) {
            data[i] = dtype_ == DType::FLOAT16
                ? fp16_bits_to_fp32(native_data[i])
                : bf16_bits_to_fp32(native_data[i]);
        }
    }
}

std::vector<float> GPUTensor::download() const {
    std::vector<float> result(size());
    download(result.data(),result.size());
    return result;
}

// ============================================================================
// Operations (CPU fallback implementations)
// ============================================================================

GPUTensor GPUTensor::operator+(const GPUTensor& other) const {
    if (shape_ != other.shape_) {
        throw std::invalid_argument("Shape mismatch in addition");
    }
    
    if (device_ != other.device_) {
        throw std::invalid_argument("Device mismatch in addition");
    }
    require_matching_dtype(*this, other, "addition");

    return dispatch_add(other);
}

GPUTensor GPUTensor::operator-(const GPUTensor& other) const {
    if (shape_ != other.shape_) {
        throw std::invalid_argument("Shape mismatch in subtraction");
    }
    
    if (device_ != other.device_) {
        throw std::invalid_argument("Device mismatch in subtraction");
    }
    require_matching_dtype(*this, other, "subtraction");

    return dispatch_sub(other);
}

GPUTensor GPUTensor::operator*(float scalar) const {
    return dispatch_mul_scalar(scalar);
}

GPUTensor GPUTensor::mul(const GPUTensor& other) const {
    if (shape_ != other.shape_) {
        throw std::invalid_argument("Shape mismatch in multiplication");
    }
    
    if (device_ != other.device_) {
        throw std::invalid_argument("Device mismatch in multiplication");
    }
    require_matching_dtype(*this, other, "element-wise multiplication");

    return dispatch_mul_elementwise(other);
}

GPUTensor GPUTensor::matmul(const GPUTensor& other) const {
    if (shape_.size() != 2 || other.shape_.size() != 2) {
        throw std::invalid_argument("matmul requires 2D tensors");
    }
    
    if (shape_[1] != other.shape_[0]) {
        throw std::invalid_argument("Incompatible shapes for matmul");
    }
    
    if (device_ != other.device_) {
        throw std::invalid_argument("Device mismatch in matmul");
    }
    require_matching_dtype(*this, other, "matmul");

    return dispatch_matmul(other);
}

GPUTensor GPUTensor::transpose() const {
    if (shape_.size() != 2) {
        throw std::invalid_argument("transpose requires 2D tensor");
    }
    
    return dispatch_transpose();
}

/**
 * @brief Fill.
 * @param[in] value Input parameter.
 * @details Calls: is_cpu(), begin(), end(), temp(), size(), upload().
 */
void GPUTensor::fill(float value) {
    value = quantize_float(value, dtype_);
    if (is_cpu()) {
        std::fill(cpu_data_.begin(), cpu_data_.end(), value);
    } else {
        // For GPU, create temp CPU buffer, fill, and upload
        std::vector<float> temp(size(), value);
        upload(temp);
    }
}

/**
 * @brief Zero.
 * @details Calls: fill().
 */
void GPUTensor::zero() {
    fill(0.0f);
}

GPUTensor GPUTensor::clone() const {
    /**
     * @brief Result.
     * @param[in] shape_ Input parameter.
     * @param[in] device_ Input parameter.
     * @param[in] dtype_ Input parameter.
     * @return Return value.
     */
    GPUTensor result(shape_, device_, dtype_);
    
    if (is_cpu()) {
        result.cpu_data_ = cpu_data_;
    } else {
        auto temp_data = download();
        result.upload(temp_data);
    }
    
    return result;
}

// ============================================================================
// Data Type Conversion
// ============================================================================

GPUTensor GPUTensor::to_fp32() const {
    return to_dtype(DType::FLOAT32);
}

GPUTensor GPUTensor::to_fp16() const {
    return to_dtype(DType::FLOAT16);
}

GPUTensor GPUTensor::to_bf16() const {
    return to_dtype(DType::BFLOAT16);
}

GPUTensor GPUTensor::to_dtype(DType target_dtype) const {
    if (dtype_ == target_dtype) {
        return clone();
    }
    
    // For CPU tensors, perform conversion on CPU
    if (is_cpu()) {
        /**
         * @brief Result.
         * @param[in] shape_ Input parameter.
         * @param[in] device_ Input parameter.
         * @param[in] target_dtype Input parameter.
         * @return Return value.
         */
        GPUTensor result(shape_, device_, target_dtype);
        
        // Convert FP32 data to target dtype
        if (target_dtype == DType::FLOAT32) {
            // Source is FP16 or BF16, convert to FP32
            result.cpu_data_ = cpu_data_;  // Already stored as FP32
        } else if (target_dtype == DType::FLOAT16) {
            // Convert to FP16 (simulate precision loss)
            result.cpu_data_.resize(cpu_data_.size());
            for (size_t i = 0; i < cpu_data_.size(); ++i) {
                uint16_t fp16_bits = fp32_to_fp16_bits(cpu_data_[i]);
                result.cpu_data_[i] = fp16_bits_to_fp32(fp16_bits);
            }
        } else if (target_dtype == DType::BFLOAT16) {
            // Convert to BF16 (simulate precision loss)
            result.cpu_data_.resize(cpu_data_.size());
            for (size_t i = 0; i < cpu_data_.size(); ++i) {
                uint16_t bf16_bits = fp32_to_bf16_bits(cpu_data_[i]);
                result.cpu_data_[i] = bf16_bits_to_fp32(bf16_bits);
            }
        }
        
        return result;
    }
    
    /**
     * @brief For GPU tensors, use GPU conversion kernels
     * @param[in] shape_ Input parameter.
     * @param[in] device_ Input parameter.
     * @param[in] target_dtype Input parameter.
     * @return Return value.
     */
    GPUTensor result(shape_, device_, target_dtype);

#ifdef THEMIS_ENABLE_CUDA
    if (device_.type == DeviceType::CUDA) {
        const auto check_cuda = [](cudaError_t status) {
            if (status != cudaSuccess) {
                throw std::runtime_error(
                    std::string("CUDA dtype conversion failed: ") +
                    cudaGetErrorString(status));
            }
        };

        if (target_dtype == DType::FLOAT32) {
            if (dtype_ == DType::FLOAT16) {
                check_cuda(cuda::launch_fp16_to_fp32_kernel(
                    static_cast<const __half*>(gpu_data_),
                    static_cast<float*>(result.gpu_data_), size()));
            } else {
                check_cuda(cuda::launch_bf16_to_fp32_kernel(
                    static_cast<const __nv_bfloat16*>(gpu_data_),
                    static_cast<float*>(result.gpu_data_), size()));
            }
            return result;
        }

        const void* source_fp32_or_native = gpu_data_;
        std::unique_ptr<GPUTensor> fp32_temp;
        if (dtype_ != DType::FLOAT32) {
            fp32_temp = std::make_unique<GPUTensor>(shape_, device_, DType::FLOAT32);
            if (dtype_ == DType::FLOAT16) {
                check_cuda(cuda::launch_fp16_to_fp32_kernel(
                    static_cast<const __half*>(gpu_data_),
                    static_cast<float*>(fp32_temp->gpu_data_), size()));
            } else {
                check_cuda(cuda::launch_bf16_to_fp32_kernel(
                    static_cast<const __nv_bfloat16*>(gpu_data_),
                    static_cast<float*>(fp32_temp->gpu_data_), size()));
            }
            source_fp32_or_native = fp32_temp->gpu_data_;
        }

        if (target_dtype == DType::FLOAT16) {
            check_cuda(cuda::launch_fp32_to_fp16_kernel(
                static_cast<const float*>(source_fp32_or_native),
                static_cast<__half*>(result.gpu_data_), size()));
        } else {
            check_cuda(cuda::launch_fp32_to_bf16_kernel(
                static_cast<const float*>(source_fp32_or_native),
                static_cast<__nv_bfloat16*>(result.gpu_data_), size()));
        }
        return result;
    }
#endif

    // Native conversion is required for enabled GPU backends.  Do not silently
    // copy through host memory: besides the PCIe cost, that path cannot preserve
    // the dtype of the device allocation.
    throw std::runtime_error(
        "Dtype conversion is unsupported for the selected GPU backend");
}

// ============================================================================
// Gradient Support
// ============================================================================

/**
 * @brief Zero grad.
 * @details Calls: zero().
 */
void GPUTensor::zero_grad() {
    if (grad) {
        grad->zero();
    }
}

/**
 * @brief Ensure grad.
 * @details Calls: zero().
 */
void GPUTensor::ensure_grad() {
    if (!grad) {
        // Gradients are always computed in FP32 for numerical stability
        grad = std::make_unique<GPUTensor>(shape_, device_, DType::FLOAT32);
        grad->zero();
    }
}

// ============================================================================
// Memory Management Helpers
// ============================================================================

/**
 * @brief Allocate gpu memory.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: get_memory_manager(), get_allocator(), size(), dtype_size(), allocate().
 */
void GPUTensor::allocate_gpu_memory() {
    allocator_ = get_memory_manager().get_allocator(device_);
    if (!allocator_) {
        throw std::runtime_error("Failed to get allocator for device");
    }
    
    const size_t bytes = checked_storage_bytes(size(), dtype_);
    gpu_data_ = allocator_->allocate(bytes);
    
    if (!gpu_data_) {
        throw std::runtime_error("Failed to allocate GPU memory");
    }
}

/**
 * @brief Free gpu memory.
 * @details Calls: deallocate().
 */
void GPUTensor::free_gpu_memory() {
    if (allocator_ && gpu_data_) {
        allocator_->deallocate(gpu_data_);
        gpu_data_ = nullptr;
    }
}

// ============================================================================
// Backend Dispatchers (CPU fallback for now)
// ============================================================================

GPUTensor GPUTensor::dispatch_add(const GPUTensor& other) const {
    /**
     * @brief Result.
     * @param[in] shape_ Input parameter.
     * @param[in] device_ Input parameter.
     * @param[in] dtype_ Input parameter.
     * @return Return value.
     */
    GPUTensor result(shape_, device_, dtype_);
    
    if (is_cpu()) {
        // CPU path
        for (size_t i = 0; i < size(); i++) {
            result.cpu_data_[i] =
                quantize_float(cpu_data_[i] + other.cpu_data_[i], dtype_);
        }
    } else {
        // GPU path: dispatch to appropriate backend
#ifdef THEMIS_ENABLE_CUDA
        if (device_.type == DeviceType::CUDA) {
            if (dtype_ == DType::FLOAT32) {
                check_cuda(cuda::launch_add_kernel(
                    static_cast<const float*>(gpu_data_),
                    static_cast<const float*>(other.gpu_data_),
                    static_cast<float*>(result.gpu_data_), size()), "CUDA add");
            } else if (dtype_ == DType::FLOAT16) {
                check_cuda(cuda::launch_fp16_add_kernel(
                    static_cast<const __half*>(gpu_data_),
                    static_cast<const __half*>(other.gpu_data_),
                    static_cast<__half*>(result.gpu_data_), size()),
                    "CUDA FP16 add");
            } else {
                check_cuda(cuda::launch_bf16_add_kernel(
                    static_cast<const __nv_bfloat16*>(gpu_data_),
                    static_cast<const __nv_bfloat16*>(other.gpu_data_),
                    static_cast<__nv_bfloat16*>(result.gpu_data_), size()),
                    "CUDA BF16 add");
            }
            return result;
        }
#endif

#ifdef THEMIS_ENABLE_HIP
        if (device_.type == DeviceType::HIP) {
            if (dtype_ != DType::FLOAT32) {
                throw std::runtime_error(
                    "HIP add does not support reduced-precision tensors");
            }
            check_hip(hip::launch_add_kernel(
                static_cast<const float*>(gpu_data_),
                static_cast<const float*>(other.gpu_data_),
                static_cast<float*>(result.gpu_data_),
                size()), "HIP add");
            return result;
        }
#endif
        
        // Fallback for Vulkan/DirectX (not yet implemented)
        auto a_data = download();
        auto b_data = other.download();
        std::vector<float> c_data(size());
        
        for (size_t i = 0; i < size(); i++) {
            c_data[i] = a_data[i] + b_data[i];
        }
        
        result.upload(c_data);
    }
    
    return result;
}

GPUTensor GPUTensor::dispatch_sub(const GPUTensor& other) const {
    /**
     * @brief Result.
     * @param[in] shape_ Input parameter.
     * @param[in] device_ Input parameter.
     * @param[in] dtype_ Input parameter.
     * @return Return value.
     */
    GPUTensor result(shape_, device_, dtype_);
    
    if (is_cpu()) {
        // CPU path
        for (size_t i = 0; i < size(); i++) {
            result.cpu_data_[i] =
                quantize_float(cpu_data_[i] - other.cpu_data_[i], dtype_);
        }
    } else {
        // GPU path: For CUDA/HIP, use element-wise operations
        // Subtract: a - b = a + (-1 * b)
#ifdef THEMIS_ENABLE_CUDA
        if (device_.type == DeviceType::CUDA) {
            // Use multiply by -1, then add
            auto neg_b = other * (-1.0f);
            return *this + neg_b;
        }
#endif

#ifdef THEMIS_ENABLE_HIP
        if (device_.type == DeviceType::HIP) {
            auto neg_b = other * (-1.0f);
            return *this + neg_b;
        }
#endif
        
        // Fallback for other backends
        auto a_data = download();
        auto b_data = other.download();
        std::vector<float> c_data(size());
        
        for (size_t i = 0; i < size(); i++) {
            c_data[i] = a_data[i] - b_data[i];
        }
        
        result.upload(c_data);
    }
    
    return result;
}

GPUTensor GPUTensor::dispatch_mul_scalar(float scalar) const {
    /**
     * @brief Result.
     * @param[in] shape_ Input parameter.
     * @param[in] device_ Input parameter.
     * @param[in] dtype_ Input parameter.
     * @return Return value.
     */
    GPUTensor result(shape_, device_, dtype_);
    
    if (is_cpu()) {
        // CPU path
        for (size_t i = 0; i < size(); i++) {
            result.cpu_data_[i] =
                quantize_float(cpu_data_[i] * scalar, dtype_);
        }
    } else {
        // GPU path: dispatch to appropriate backend
#ifdef THEMIS_ENABLE_CUDA
        if (device_.type == DeviceType::CUDA) {
            if (dtype_ == DType::FLOAT32) {
                check_cuda(cuda::launch_scalar_multiply_kernel(
                    static_cast<const float*>(gpu_data_),
                    static_cast<float*>(result.gpu_data_), scalar, size()),
                    "CUDA scalar multiply");
            } else if (dtype_ == DType::FLOAT16) {
                check_cuda(cuda::launch_fp16_scalar_multiply_kernel(
                    static_cast<const __half*>(gpu_data_),
                    static_cast<__half*>(result.gpu_data_), scalar, size()),
                    "CUDA FP16 scalar multiply");
            } else {
                check_cuda(cuda::launch_bf16_scalar_multiply_kernel(
                    static_cast<const __nv_bfloat16*>(gpu_data_),
                    static_cast<__nv_bfloat16*>(result.gpu_data_),
                    scalar, size()), "CUDA BF16 scalar multiply");
            }
            return result;
        }
#endif

#ifdef THEMIS_ENABLE_HIP
        if (device_.type == DeviceType::HIP) {
            if (dtype_ != DType::FLOAT32) {
                throw std::runtime_error(
                    "HIP scalar multiply does not support reduced-precision tensors");
            }
            check_hip(hip::launch_scalar_multiply_kernel(
                static_cast<const float*>(gpu_data_),
                static_cast<float*>(result.gpu_data_),
                scalar,
                size()), "HIP scalar multiply");
            return result;
        }
#endif
        
        // Fallback for Vulkan/DirectX
        auto a_data = download();
        std::vector<float> c_data(size());
        
        for (size_t i = 0; i < size(); i++) {
            c_data[i] = a_data[i] * scalar;
        }
        
        result.upload(c_data);
    }
    
    return result;
}

GPUTensor GPUTensor::dispatch_mul_elementwise(const GPUTensor& other) const {
    /**
     * @brief Result.
     * @param[in] shape_ Input parameter.
     * @param[in] device_ Input parameter.
     * @param[in] dtype_ Input parameter.
     * @return Return value.
     */
    GPUTensor result(shape_, device_, dtype_);
    
    if (is_cpu()) {
        // CPU path
        for (size_t i = 0; i < size(); i++) {
            result.cpu_data_[i] =
                quantize_float(cpu_data_[i] * other.cpu_data_[i], dtype_);
        }
    } else {
        // GPU path: dispatch to appropriate backend
#ifdef THEMIS_ENABLE_CUDA
        if (device_.type == DeviceType::CUDA) {
            if (dtype_ == DType::FLOAT32) {
                check_cuda(cuda::launch_multiply_kernel(
                    static_cast<const float*>(gpu_data_),
                    static_cast<const float*>(other.gpu_data_),
                    static_cast<float*>(result.gpu_data_), size()),
                    "CUDA element-wise multiply");
            } else if (dtype_ == DType::FLOAT16) {
                check_cuda(cuda::launch_fp16_multiply_kernel(
                    static_cast<const __half*>(gpu_data_),
                    static_cast<const __half*>(other.gpu_data_),
                    static_cast<__half*>(result.gpu_data_), size()),
                    "CUDA FP16 element-wise multiply");
            } else {
                check_cuda(cuda::launch_bf16_multiply_kernel(
                    static_cast<const __nv_bfloat16*>(gpu_data_),
                    static_cast<const __nv_bfloat16*>(other.gpu_data_),
                    static_cast<__nv_bfloat16*>(result.gpu_data_), size()),
                    "CUDA BF16 element-wise multiply");
            }
            return result;
        }
#endif

#ifdef THEMIS_ENABLE_HIP
        if (device_.type == DeviceType::HIP) {
            if (dtype_ != DType::FLOAT32) {
                throw std::runtime_error(
                    "HIP element-wise multiply does not support reduced-precision tensors");
            }
            check_hip(hip::launch_multiply_kernel(
                static_cast<const float*>(gpu_data_),
                static_cast<const float*>(other.gpu_data_),
                static_cast<float*>(result.gpu_data_),
                size()), "HIP element-wise multiply");
            return result;
        }
#endif
        
        // Fallback for Vulkan/DirectX
        auto a_data = download();
        auto b_data = other.download();
        std::vector<float> c_data(size());
        
        for (size_t i = 0; i < size(); i++) {
            c_data[i] = a_data[i] * b_data[i];
        }
        
        result.upload(c_data);
    }
    
    return result;
}

GPUTensor GPUTensor::dispatch_matmul(const GPUTensor& other) const {
    size_t M = shape_[0];
    size_t K = shape_[1];
    size_t N = other.shape_[1];
    
    GPUTensor result({M, N}, device_, dtype_);
    
    if (is_cpu()) {
        // CPU matrix multiplication
        auto a_data = cpu_data_.data();
        auto b_data = other.cpu_data_.data();
        auto c_data = result.cpu_data_.data();
        
        for (size_t i = 0; i < M; i++) {
            for (size_t j = 0; j < N; j++) {
                float sum = 0.0f;
                for (size_t k = 0; k < K; k++) {
                    sum += a_data[i * K + k] * b_data[k * N + j];
                }
                c_data[i * N + j] = quantize_float(sum, dtype_);
            }
        }
    } else {
        // GPU path: dispatch to appropriate backend
#ifdef THEMIS_ENABLE_CUDA
        if (device_.type == DeviceType::CUDA) {
            if (dtype_ == DType::FLOAT16) {
                check_cuda(cuda::launch_fp16_matmul_kernel(
                    static_cast<const __half*>(gpu_data_),
                    static_cast<const __half*>(other.gpu_data_),
                    static_cast<__half*>(result.gpu_data_),
                    M, K, N, 1.0f), "CUDA FP16 matmul");
                return result;
            }
            if (dtype_ == DType::BFLOAT16) {
                check_cuda(cuda::launch_bf16_matmul_kernel(
                    static_cast<const __nv_bfloat16*>(gpu_data_),
                    static_cast<const __nv_bfloat16*>(other.gpu_data_),
                    static_cast<__nv_bfloat16*>(result.gpu_data_),
                    M, K, N, 1.0f), "CUDA BF16 matmul");
                return result;
            }

            // Use cuBLAS for optimal performance
            static cuda::CublasHandle cublas_handle;
            
            if (cublas_handle.is_valid()) {
                check_cuda(cuda::cublas_matmul(
                    cublas_handle.get(),
                    static_cast<const float*>(gpu_data_),
                    static_cast<const float*>(other.gpu_data_),
                    static_cast<float*>(result.gpu_data_),
                    M, K, N,
                    1.0f,  // alpha
                    0.0f   // beta
                ), "CUDA cuBLAS matmul");
            } else {
                // Fallback to custom kernel if cuBLAS not available
                check_cuda(cuda::launch_matmul_kernel(
                    static_cast<const float*>(gpu_data_),
                    static_cast<const float*>(other.gpu_data_),
                    static_cast<float*>(result.gpu_data_),
                    M, K, N,
                    1.0f
                ), "CUDA matmul");
            }
            return result;
        }
#endif

#ifdef THEMIS_ENABLE_HIP
        if (device_.type == DeviceType::HIP) {
            if (dtype_ != DType::FLOAT32) {
                throw std::runtime_error(
                    "HIP matmul does not support reduced-precision tensors");
            }
            // Use rocBLAS for optimal performance
            static hip::RocblasHandle rocblas_handle;
            
            if (rocblas_handle.is_valid()) {
                check_hip(hip::rocblas_matmul(
                    rocblas_handle.get(),
                    static_cast<const float*>(gpu_data_),
                    static_cast<const float*>(other.gpu_data_),
                    static_cast<float*>(result.gpu_data_),
                    M, K, N,
                    1.0f,
                    0.0f
                ), "HIP rocBLAS matmul");
            } else {
                // Fallback to custom kernel
                check_hip(hip::launch_matmul_kernel(
                    static_cast<const float*>(gpu_data_),
                    static_cast<const float*>(other.gpu_data_),
                    static_cast<float*>(result.gpu_data_),
                    M, K, N,
                    1.0f
                ), "HIP matmul");
            }
            return result;
        }
#endif
        
        // Fallback for Vulkan/DirectX
        auto a_data = download();
        auto b_data = other.download();
        std::vector<float> c_data(M * N, 0.0f);
        
        for (size_t i = 0; i < M; i++) {
            for (size_t j = 0; j < N; j++) {
                float sum = 0.0f;
                for (size_t k = 0; k < K; k++) {
                    sum += a_data[i * K + k] * b_data[k * N + j];
                }
                c_data[i * N + j] = sum;
            }
        }
        
        result.upload(c_data);
    }
    
    return result;
}

GPUTensor GPUTensor::dispatch_transpose() const {
    size_t rows = shape_[0];
    size_t cols = shape_[1];
    
    GPUTensor result({cols, rows}, device_, dtype_);
    
    if (is_cpu()) {
        // CPU transpose
        for (size_t i = 0; i < rows; i++) {
            for (size_t j = 0; j < cols; j++) {
                result.cpu_data_[j * rows + i] = cpu_data_[i * cols + j];
            }
        }
    } else {
        // GPU path: dispatch to appropriate backend
#ifdef THEMIS_ENABLE_CUDA
        if (device_.type == DeviceType::CUDA) {
            if (dtype_ == DType::FLOAT32) {
                check_cuda(cuda::launch_transpose_kernel(
                    static_cast<const float*>(gpu_data_),
                    static_cast<float*>(result.gpu_data_), rows, cols),
                    "CUDA transpose");
            } else if (dtype_ == DType::FLOAT16) {
                check_cuda(cuda::launch_fp16_transpose_kernel(
                    static_cast<const __half*>(gpu_data_),
                    static_cast<__half*>(result.gpu_data_), rows, cols),
                    "CUDA FP16 transpose");
            } else {
                check_cuda(cuda::launch_bf16_transpose_kernel(
                    static_cast<const __nv_bfloat16*>(gpu_data_),
                    static_cast<__nv_bfloat16*>(result.gpu_data_), rows, cols),
                    "CUDA BF16 transpose");
            }
            return result;
        }
#endif

#ifdef THEMIS_ENABLE_HIP
        if (device_.type == DeviceType::HIP) {
            if (dtype_ != DType::FLOAT32) {
                throw std::runtime_error(
                    "HIP transpose does not support reduced-precision tensors");
            }
            check_hip(hip::launch_transpose_kernel(
                static_cast<const float*>(gpu_data_),
                static_cast<float*>(result.gpu_data_),
                rows,
                cols
            ), "HIP transpose");
            return result;
        }
#endif
        
        // Fallback for Vulkan/DirectX
        auto a_data = download();
        /**
         * @brief C data.
         * @param[in,out] cols Input/output parameter.
         * @return Return value.
         */
        std::vector<float> c_data(rows * cols);
        
        for (size_t i = 0; i < rows; i++) {
            for (size_t j = 0; j < cols; j++) {
                c_data[j * rows + i] = a_data[i * cols + j];
            }
        }
        
        result.upload(c_data);
    }
    
    return result;
}

// ============================================================================
// Mixed Precision Support
// ============================================================================

/**
 * @brief Multiply inplace.
 * @param[in] scalar Input parameter.
 * @details Calls: is_cpu(), size(), cuda::launch_scalar_multiply_inplace_kernel(), hip::launch_scalar_multiply_inplace_kernel(), download(), upload().
 */
void GPUTensor::multiply_inplace(float scalar) {
    if (is_cpu()) {
        // CPU implementation
        for (size_t i = 0; i < cpu_data_.size(); ++i) {
            cpu_data_[i] = quantize_float(cpu_data_[i] * scalar, dtype_);
        }
    } else {
        if (dtype_ != DType::FLOAT32) {
            *this = dispatch_mul_scalar(scalar);
            return;
        }

        // GPU path: dispatch to appropriate backend
#ifdef THEMIS_ENABLE_CUDA
        if (device_.type == DeviceType::CUDA) {
            check_cuda(cuda::launch_scalar_multiply_inplace_kernel(
                static_cast<float*>(gpu_data_),
                scalar,
                size()
            ), "CUDA in-place scalar multiply");
            return;
        }
#endif

#ifdef THEMIS_ENABLE_HIP
        if (device_.type == DeviceType::HIP) {
            check_hip(hip::launch_scalar_multiply_inplace_kernel(
                static_cast<float*>(gpu_data_),
                scalar,
                size()
            ), "HIP in-place scalar multiply");
            return;
        }
#endif
        
        // Fallback for Vulkan/DirectX: download, multiply, upload
        auto data = download();
        for (size_t i = 0; i < data.size(); ++i) {
            data[i] *= scalar;
        }
        upload(data);
    }
}

bool GPUTensor::has_inf_or_nan() const {
    if (is_cpu()) {
        // CPU implementation
        for (float val : cpu_data_) {
            if (std::isnan(val) || std::isinf(val)) {
                return true;
            }
        }
        return false;
    } else {
        // GPU path: dispatch to appropriate backend
#ifdef THEMIS_ENABLE_CUDA
        if (device_.type == DeviceType::CUDA) {
            if (dtype_ != DType::FLOAT32) {
                const auto data = download();
                return std::any_of(
                    data.begin(), data.end(),
                    [](float value) {
                        return std::isnan(value) || std::isinf(value);
                    });
            }
            bool has_overflow = false;
            check_cuda(cuda::launch_check_inf_nan_kernel(
                static_cast<const float*>(gpu_data_),
                size(),
                &has_overflow
            ), "CUDA inf/NaN check");
            return has_overflow;
        }
#endif

#ifdef THEMIS_ENABLE_HIP
        if (device_.type == DeviceType::HIP) {
            if (dtype_ != DType::FLOAT32) {
                const auto data = download();
                return std::any_of(
                    data.begin(), data.end(),
                    [](float value) {
                        return std::isnan(value) || std::isinf(value);
                    });
            }
            bool has_overflow = false;
            check_hip(hip::launch_check_inf_nan_kernel(
                static_cast<const float*>(gpu_data_),
                size(),
                &has_overflow
            ), "HIP inf/NaN check");
            return has_overflow;
        }
#endif
        
        // Fallback for Vulkan/DirectX: download and check
        auto data = download();
        for (float val : data) {
            if (std::isnan(val) || std::isinf(val)) {
                return true;
            }
        }
        return false;
    }
}

// ============================================================================
// Utility Functions
// ============================================================================

namespace gpu_tensor_utils {

/**
 * @brief Randn.
 * @param[in] shape Input parameter.
 * @param[in] mean Input parameter.
 * @param[in] std Input parameter.
 * @param[in] device Input parameter.
 * @param[in] dtype Input parameter.
 * @return Return value.
 * @details Calls: std::accumulate(), begin(), end(), size_t(), gen(), rd(), dist(), data().
 */
GPUTensor randn(const std::vector<size_t>& shape, float mean, float std, const Device& device, DType dtype) {
    size_t total_size = std::accumulate(shape.begin(), shape.end(), 
                                       size_t(1), std::multiplies<size_t>());
    
    std::random_device rd = {};
    std::mt19937 gen(rd());
    std::normal_distribution<float> dist(mean, std);
    
    std::vector<float> data(total_size);
    for (auto& val : data) {
        val = dist(gen);
    }
    
    GPUTensor result(shape, device, dtype);
    result.upload(data);
    return result;
}

/**
 * @brief Xavier uniform.
 * @param[in] shape Input parameter.
 * @param[in] device Input parameter.
 * @param[in] dtype Input parameter.
 * @return Return value.
 * @throws std::invalid_argument if an error occurs.
 * @details Calls: size(), std::sqrt(), gen(), rd(), dist(), data(), result(), upload().
 */
GPUTensor xavier_uniform(const std::vector<size_t>& shape, const Device& device, DType dtype) {
    if (shape.size() != 2) {
        throw std::invalid_argument("Xavier init requires 2D tensor");
    }
    
    float fan_in = static_cast<float>(shape[0]);
    float fan_out = static_cast<float>(shape[1]);
    float limit = std::sqrt(6.0f / (fan_in + fan_out));
    
    size_t total_size = shape[0] * shape[1];
    
    std::random_device rd = {};
    std::mt19937 gen(rd());
    std::uniform_real_distribution<float> dist(-limit, limit);
    
    std::vector<float> data(total_size);
    for (auto& val : data) {
        val = dist(gen);
    }
    
    GPUTensor result(shape, device, dtype);
    result.upload(data);
    return result;
}

/**
 * @brief Kaiming uniform.
 * @param[in] shape Input parameter.
 * @param[in] a Input parameter.
 * @param[in] device Input parameter.
 * @param[in] dtype Input parameter.
 * @return Return value.
 * @throws std::invalid_argument if an error occurs.
 * @details Calls: size(), std::sqrt(), gen(), rd(), dist(), data(), result(), upload().
 */
GPUTensor kaiming_uniform(const std::vector<size_t>& shape, float a, const Device& device, DType dtype) {
    if (shape.size() != 2) {
        throw std::invalid_argument("Kaiming init requires 2D tensor");
    }
    
    float fan_in = static_cast<float>(shape[0]);
    float gain = std::sqrt(2.0f / (1.0f + a * a));
    float std = gain / std::sqrt(fan_in);
    float limit = std::sqrt(3.0f) * std;
    
    size_t total_size = shape[0] * shape[1];
    
    std::random_device rd = {};
    std::mt19937 gen(rd());
    std::uniform_real_distribution<float> dist(-limit, limit);
    
    std::vector<float> data(total_size);
    for (auto& val : data) {
        val = dist(gen);
    }
    
    GPUTensor result(shape, device, dtype);
    result.upload(data);
    return result;
}

/**
 * @brief Zeros.
 * @param[in] shape Input parameter.
 * @param[in] device Input parameter.
 * @param[in] dtype Input parameter.
 * @return Return value.
 * @details Calls: GPUTensor().
 */
GPUTensor zeros(const std::vector<size_t>& shape, const Device& device, DType dtype) {
    return GPUTensor(shape, 0.0f, device, dtype);
}

/**
 * @brief Ones.
 * @param[in] shape Input parameter.
 * @param[in] device Input parameter.
 * @param[in] dtype Input parameter.
 * @return Return value.
 * @details Calls: GPUTensor().
 */
GPUTensor ones(const std::vector<size_t>& shape, const Device& device, DType dtype) {
    return GPUTensor(shape, 1.0f, device, dtype);
}

/**
 * @brief From legacy tensor.
 * @param[in] tensor Input parameter.
 * @param[in] device Input parameter.
 * @param[in] dtype Input parameter.
 * @return Return value.
 * @details Calls: result(), shape(), upload(), data().
 */
GPUTensor from_legacy_tensor(const Tensor& tensor, const Device& device, DType dtype) {
    GPUTensor result(tensor.shape(), device, dtype);
    result.upload(tensor.data());
    return result;
}

/**
 * @brief To legacy tensor.
 * @param[in] gpu_tensor Input parameter.
 * @return Return value.
 * @details Calls: result(), shape(), cpu_data(), size(), std::copy(), begin(), end(), data().
 */
Tensor to_legacy_tensor(const GPUTensor& gpu_tensor) {
    Tensor result(gpu_tensor.shape());
    auto data = gpu_tensor.cpu_data();
    if (data.size() == result.size()) {
        std::copy(data.begin(), data.end(), result.data().begin());
    }
    return result;
}

} // namespace gpu_tensor_utils

} // namespace lora
} // namespace llm
} // namespace themis

