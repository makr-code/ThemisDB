// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

/**
 * @file tesseract_ocr_plugin.cpp
 * @brief Tesseract OCR plugin – Tesseract C API backend.
 *
 * Two compilation paths:
 *
 *  1. **With Tesseract** (`HAVE_TESSERACT` defined): a real `TessBaseAPI`
 *     instance is created and OCR is performed per call.  Word-level
 *     bounding boxes and confidence scores are extracted and normalised.
 *
 *  2. **Without Tesseract** (default): every `detectObjects()` call returns
 *     a well-formed `DetectionResult` with `success = false` and an
 *     explanatory error message, and `getLastOcrResult()` returns a matching
 *     `OcrResult`.  This path is used in unit-test builds and environments
 *     where Tesseract is not installed.
 *
 * ## Input image decoding
 * Tesseract requires raw pixel data.  When OpenCV is available the image bytes
 * are decoded with `cv::imdecode`.  Without OpenCV the image bytes are passed
 * directly to `SetImage` as a raw byte buffer — useful only when the caller
 * already provides unpacked pixel data (grayscale or RGB).
 *
 * ## OCR → DetectionResult mapping
 * Each recognised word is returned as a @ref DetectionResult::BoundingBox:
 * - `label`      = word text (UTF-8)
 * - `confidence` = Tesseract word confidence / 100  (normalised to 0–1)
 * - `x`, `y`, `width`, `height` = normalised to [0, 1] in image coordinates
 */

#include "plugins/tesseract_ocr_plugin.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#ifdef HAVE_TESSERACT
#include <tesseract/baseapi.h>
#include <leptonica/allheaders.h>
#endif

#ifdef HAVE_OPENCV
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>
#endif

namespace themis {
namespace plugins {
namespace image {

namespace {

constexpr std::size_t kDefaultMaxImageBytes = 64U * 1024U * 1024U;
constexpr std::size_t kMaxSupportedImageBytes = 256U * 1024U * 1024U;

bool isValidConfidence(float value) {
    return std::isfinite(value) && value >= 0.0f && value <= 1.0f;
}

} // namespace

// ---------------------------------------------------------------------------
// Implementation struct
// ---------------------------------------------------------------------------

struct TesseractOCRPlugin::Impl {
    // Configuration
    std::string tessdata_path;
    std::string language     = "eng";
    int  page_seg_mode       = 3; // PSM_AUTO
    int  dpi                 = 70;
    std::string whitelist;
    float min_confidence_cfg = 0.0f;
    std::size_t max_image_bytes = kDefaultMaxImageBytes;

    BackendType backend = BackendType::CPU;
    std::atomic<bool> ready{false};
    std::string initialization_error;

    // Metrics
    std::atomic<int64_t> inference_total{0};
    std::atomic<int64_t> inference_errors{0};
    std::atomic<int64_t> latency_ms_sum{0};
    std::atomic<int64_t> latency_ms_count{0};
    std::atomic<int64_t> words_total{0};

#ifdef HAVE_TESSERACT
    std::unique_ptr<tesseract::TessBaseAPI> api;
    std::mutex tess_mtx; // Tesseract API is not thread-safe per instance
#endif

    // -----------------------------------------------------------------------
    // Initialise Tesseract
    // -----------------------------------------------------------------------
    /**
     * @brief Init.
     * @param[in] config Input parameter.
     * @param[in] BackendType Input parameter.
     * @return True when the operation succeeds.
     * @details Calls: empty(), c_str(), Init(), reset(), SetPageSegMode(), SetVariable(), store().
     */
    bool init(const PluginConfig& config, BackendType /*requested*/) {
        bool config_valid = true;
        tessdata_path =
            config.getValidated<std::string>("tessdata_path", "", config_valid);
        language =
            config.getValidated<std::string>("language", "eng", config_valid);
        page_seg_mode =
            config.getValidated<int>("page_seg_mode", 3, config_valid);
        dpi = config.getValidated<int>("dpi", 70, config_valid);
        whitelist =
            config.getValidated<std::string>("whitelist_chars", "", config_valid);
        min_confidence_cfg =
            config.getValidated<float>("min_confidence", 0.0f, config_valid);
        max_image_bytes = config.getValidated<std::size_t>(
            "max_image_bytes", kDefaultMaxImageBytes, config_valid);
        backend = BackendType::CPU; // OCR is always CPU
        ready.store(false);
        initialization_error.clear();

        if (!config_valid ||
            page_seg_mode < 0 || page_seg_mode > 13 || dpi <= 0 ||
            !isValidConfidence(min_confidence_cfg) ||
            max_image_bytes == 0 ||
            max_image_bytes > kMaxSupportedImageBytes) {
            initialization_error =
                "Invalid Tesseract OCR configuration: page_seg_mode, dpi, "
                "min_confidence, or max_image_bytes is out of range";
            return false;
        }

#ifdef HAVE_TESSERACT
#ifndef HAVE_OPENCV
        initialization_error =
            "TesseractOCRPlugin requires OpenCV support to decode image input";
        return false;
#endif
        api = std::make_unique<tesseract::TessBaseAPI>();
        const char* data_dir =
            tessdata_path.empty() ? nullptr : tessdata_path.c_str();
        if (api->Init(data_dir, language.c_str()) != 0) {
            api.reset();
            initialization_error =
                "Tesseract OCR initialization failed; verify tessdata_path and language";
            return false;
        }
        api->SetPageSegMode(
            static_cast<tesseract::PageSegMode>(page_seg_mode));
        if (!whitelist.empty()) {
            api->SetVariable("tessedit_char_whitelist", whitelist.c_str());
        }
        ready.store(true);
        return true;
#else
        initialization_error =
            "TesseractOCRPlugin: built without Tesseract support";
        return false;
#endif
    }

    /**
     * @brief ----------------------------------------------------------------------- Perform OCR on raw image bytes -----------------------------------------------------------------------
     * @param[in] image_data Input parameter.
     * @param[in] effective_conf_01 Input parameter.
     * @return Return value.
     * @details Calls: lk(), encoded(), size(), data(), cv::imdecode(), empty(), SetImage(), SetSourceResolution().
     */
    OcrResult runOcr(const std::vector<uint8_t>& image_data,
                     float effective_conf_01) {
        OcrResult ocr;

#ifdef HAVE_TESSERACT
        if (!api) {
            ocr.success       = false;
            ocr.error_message = "Tesseract API not initialised";
            return ocr;
        }

        std::lock_guard<std::mutex> lk(tess_mtx);

#ifdef HAVE_OPENCV
        cv::Mat encoded(1, image_data.size(), CV_8UC1,
                        const_cast<uint8_t*>(image_data.data()));
        cv::Mat img = cv::imdecode(encoded, cv::IMREAD_GRAYSCALE);
        if (img.empty()) {
            ocr.success       = false;
            ocr.error_message = "Image decoding failed";
            return ocr;
        }
        api->SetImage(img.data, img.cols, img.rows, 1, img.step);
        api->SetSourceResolution(dpi);
        const int img_w = img.cols;
        const int img_h = img.rows;
#else
        (void)effective_conf_01;
        ocr.success = false;
        ocr.error_message =
            "TesseractOCRPlugin requires OpenCV support to decode image input";
        return ocr;
#endif

        // Extract full text
        std::unique_ptr<char[]> text_ptr(api->GetUTF8Text());
        ocr.full_text = text_ptr ? std::string(text_ptr.get()) : std::string{};

        // Extract per-word detail
        tesseract::ResultIterator* ri = api->GetIterator();
        tesseract::PageIteratorLevel level = tesseract::RIL_WORD;
        if (ri != nullptr) {
            do {
                const float word_conf = ri->Confidence(level);
                if (!std::isfinite(word_conf)) {
                    delete ri;
                    api->Clear();
                    ocr.success = false;
                    ocr.error_message =
                        "Tesseract returned a non-finite word confidence";
                    return ocr;
                }
                if ((word_conf / 100.0f) < effective_conf_01) {
                    continue;
                }
                std::unique_ptr<char[]> word_ptr(ri->GetUTF8Text(level));
                if (!word_ptr) {
                  continue;
                }

                int x1 = 0, y1 = 0, x2 = 0, y2 = 0;
                if (!ri->BoundingBox(level, &x1, &y1, &x2, &y2) ||
                    x2 <= x1 || y2 <= y1 || x1 < 0 || y1 < 0 ||
                    x2 > img_w || y2 > img_h) {
                    delete ri;
                    api->Clear();
                    ocr.success = false;
                    ocr.error_message =
                        "Tesseract returned invalid word bounding-box geometry";
                    return ocr;
                }

                OcrWord w;
                w.text       = std::string(word_ptr.get());
                w.confidence = word_conf;
                w.x          = static_cast<float>(x1) / img_w;
                w.y          = static_cast<float>(y1) / img_h;
                w.width      = static_cast<float>(x2 - x1) / img_w;
                w.height     = static_cast<float>(y2 - y1) / img_h;
                ocr.words.push_back(std::move(w));
            } while (ri->Next(level));
            delete ri;
        }

        api->Clear();
        ocr.success = true;
        return ocr;
#else
        (void)image_data;
        (void)effective_conf_01;
        ocr.success       = false;
        ocr.error_message =
            "TesseractOCRPlugin: built without Tesseract support "
            "(recompile with HAVE_TESSERACT)";
        return ocr;
#endif
    }
};

// ---------------------------------------------------------------------------
// TesseractOCRPlugin public implementation
// ---------------------------------------------------------------------------

TesseractOCRPlugin::TesseractOCRPlugin()
    : impl_(std::make_unique<Impl>()) {}

TesseractOCRPlugin::~TesseractOCRPlugin() {
    if (impl_ && impl_->ready.load()) {
        shutdown();
    }
}

PluginInfo TesseractOCRPlugin::getInfo() const {
    PluginInfo info;
    info.name        = "TesseractOCRPlugin";
    info.version     = "1.0.0";
    info.description = "OCR via Tesseract C API – extracts text and layout regions";
    info.author      = "ThemisDB Contributors";
    info.license     = "Apache-2.0";
    info.model_name  = "tesseract";
    info.model_version = "4.x / 5.x";
    info.supported_formats = {"jpeg", "png", "bmp", "tiff", "webp"};
    info.capabilities.supports_detection        = true;  // OCR regions as boxes
    info.capabilities.supports_batch_processing = false;
    info.capabilities.thread_safe               = false; // one TessBaseAPI per instance
    info.capabilities.supported_backends        = {BackendType::CPU};
    info.capabilities.min_memory_mb             = 128;
    info.capabilities.recommended_memory_mb     = 512;
    return info;
}

/**
 * @brief Initialize.
 * @param[in] config Input parameter.
 * @param[in] backend Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: init().
 */
bool TesseractOCRPlugin::initialize(const PluginConfig& config,
                                     BackendType backend) {
    return impl_->init(config, backend);
}

/**
 * @brief Shutdown.
 * @details Calls: store(), lk(), End(), reset().
 */
void TesseractOCRPlugin::shutdown() {
    impl_->ready.store(false);
#ifdef HAVE_TESSERACT
    if (impl_->api) {
        std::lock_guard<std::mutex> lk(impl_->tess_mtx);
        impl_->api->End();
        impl_->api.reset();
    }
#endif
}

bool TesseractOCRPlugin::isReady() const {
    return impl_->ready.load();
}

BackendType TesseractOCRPlugin::getBackend() const {
    return BackendType::CPU;
}

/**
 * @brief Detect Objects.
 * @param[in] image_data Input parameter.
 * @param[in] param Input parameter.
 * @param[in] confidence_threshold Input parameter.
 * @return Return value.
 * @details Calls: load(), std::chrono::steady_clock::now(), runOcr(), count(), fetch_add(), size(), lk(), push_back().
 */
DetectionResult TesseractOCRPlugin::detectObjects(
    const std::vector<uint8_t>& image_data,
    const ImageMetadata* /*metadata*/,
    float confidence_threshold) {
    auto failure = [this](const std::string& message) {
        OcrResult ocr;
        ocr.error_message = message;
        {
            std::lock_guard<std::mutex> lk(last_result_mtx_);
            last_ocr_result_ = ocr;
        }
        DetectionResult result;
        result.error_message = message;
        return result;
    };

    if (!impl_->ready.load()) {
        return failure(impl_->initialization_error.empty()
            ? "TesseractOCRPlugin not initialised"
            : impl_->initialization_error);
    }

    if (image_data.empty()) {
        return failure("Image data is empty");
    }
    if (image_data.size() > impl_->max_image_bytes) {
        return failure("Image data exceeds configured max_image_bytes");
    }
    if (!std::isfinite(confidence_threshold) ||
        confidence_threshold < 0.0f || confidence_threshold > 1.0f) {
        return failure(
            "confidence_threshold must be finite and within [0, 1]");
    }

    const float eff_conf = (confidence_threshold > 0.0f)
                               ? confidence_threshold
                               : impl_->min_confidence_cfg;

    const auto t0 = std::chrono::steady_clock::now();
    OcrResult ocr = impl_->runOcr(image_data, eff_conf);
    const auto t1 = std::chrono::steady_clock::now();
    ocr.inference_time_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count();

    // Update metrics
    impl_->inference_total.fetch_add(1, std::memory_order_relaxed);
    if (!ocr.success) {
        impl_->inference_errors.fetch_add(1, std::memory_order_relaxed);
    } else {
        impl_->words_total.fetch_add(
            static_cast<int64_t>(ocr.words.size()),
            std::memory_order_relaxed);
    }
    impl_->latency_ms_sum.fetch_add(ocr.inference_time_ms,
                                    std::memory_order_relaxed);
    impl_->latency_ms_count.fetch_add(1, std::memory_order_relaxed);

    // Store last OCR result for getLastOcrResult()
    {
        std::lock_guard<std::mutex> lk(last_result_mtx_);
        last_ocr_result_ = ocr;
    }

    // Map OcrResult → DetectionResult (word boxes)
    DetectionResult det;
    det.success    = ocr.success;
    det.error_message = ocr.error_message;
    det.model_name = "tesseract";
    det.inference_time_ms = ocr.inference_time_ms;

    if (ocr.success) {
        for (const auto& w : ocr.words) {
            DetectionResult::BoundingBox box;
            box.x          = w.x;
            box.y          = w.y;
            box.width      = w.width;
            box.height     = w.height;
            box.label      = w.text;
            box.confidence = w.confidence / 100.0f; // normalise to [0,1]
            det.detections.push_back(box);
        }
    }

    return det;
}

/**
 * @brief Generate Embedding.
 * @param[in] param Input parameter.
 * @param[in] param Input parameter.
 * @return Return value.
 * @details Implements generateEmbedding without additional internal calls.
 */
EmbeddingResult TesseractOCRPlugin::generateEmbedding(
    const std::vector<uint8_t>& /*image_data*/,
    const ImageMetadata* /*metadata*/) {
    EmbeddingResult r;
    r.success = false;
    r.error_message = "TesseractOCRPlugin does not support embedding generation";
    return r;
}

bool TesseractOCRPlugin::healthCheck() const {
#ifdef HAVE_TESSERACT
    return impl_->ready.load() && impl_->api != nullptr;
#else
    return false;
#endif
}

nlohmann::json TesseractOCRPlugin::getStatistics() const {
    const int64_t count =
        impl_->latency_ms_count.load(std::memory_order_relaxed);
    const double avg_ms = (count > 0)
        ? static_cast<double>(impl_->latency_ms_sum.load()) / count
        : 0.0;

    return {
        {"inference_total",  impl_->inference_total.load()},
        {"inference_errors", impl_->inference_errors.load()},
        {"latency_ms_avg",   avg_ms},
        {"words_total",      impl_->words_total.load()},
        {"language",         impl_->language},
        {"tessdata_path",    impl_->tessdata_path}
    };
}

/**
 * @brief Guard access to the cached OCR result while reading the mutex-protected state.
 * @param[in] last_result_mtx_ Protects the last OCR result cache against concurrent writes.
 * @return The last completed OCR result snapshot.
 */
OcrResult TesseractOCRPlugin::getLastOcrResult() const {
    std::lock_guard<std::mutex> result_guard(last_result_mtx_);
    return last_ocr_result_;
}

} // namespace image
} // namespace plugins
} // namespace themis
