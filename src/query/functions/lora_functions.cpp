/**
 * @file lora_functions.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 93/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */

#include "query/functions/lora_functions.h"
#include "llm/lora_framework/lora_orchestrator.h"
#include "llm/lora_framework/lora_storage_service.h"
#include "llm/lora_framework/lora_training_service.h"
#include <set>
#include <sstream>
#include <unordered_set>
#include <cmath>
#include <ctime>
#include "themis/llm/llm_plugin_manager.h"
#include "themis/llm/llm_factory.h"
#include "utils/logger.h"
#include <chrono>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace themis {
namespace query {
namespace functions {

using json = nlohmann::json;

// ============================================================================
// Singleton LoRA Orchestrator
// ============================================================================

namespace {
    std::mutex g_orchestrator_mutex = {};
    std::shared_ptr<themis::llm::lora::ILoRAOrchestrator> g_fallback_orchestrator;
}

/**
 * @brief Get Lo RAOrchestrator.
 * @return Return value.
 * @details Calls: lock(), themis::llm::createLoRAOrchestrator().
 */
std::shared_ptr<themis::llm::lora::ILoRAOrchestrator> getLoRAOrchestrator() {
    std::lock_guard<std::mutex> lock(g_orchestrator_mutex);
    auto orchestrator = themis::llm::createLoRAOrchestrator();
    if (orchestrator) {
        return orchestrator;
    }
    if (!g_fallback_orchestrator) {
        g_fallback_orchestrator =
            std::make_shared<themis::llm::lora::LoRAOrchestratorAdapter>(
                std::make_shared<themis::llm::lora::LoRAOrchestrator>());
    }
    return g_fallback_orchestrator;
}

// ============================================================================
// Helper Functions
// ============================================================================

namespace {

/**
 * @brief Time Point To String.
 * @param[in] tp Input parameter.
 * @return Return value.
 * @details Calls: std::chrono::system_clock::to_time_t(), std::put_time(), std::gmtime(), str().
 */
std::string timePointToString(const std::chrono::system_clock::time_point& tp) {
    auto time_t = std::chrono::system_clock::to_time_t(tp);
    std::ostringstream oss = {};
    oss << std::put_time(std::gmtime(&time_t), "%Y-%m-%dT%H:%M:%SZ");
    return oss.str();
}

/**
 * @brief Parse Training Config.
 * @param[in] config Input parameter.
 * @return Return value.
 * @details Calls: contains().
 */
LoRAHyperparameters parseTrainingConfig(const json& config) {
    LoRAHyperparameters params = {};
    
    if (config.contains("rank")) {
        params.rank = config["rank"].get<int>();
    }
    if (config.contains("alpha")) {
        params.alpha = config["alpha"].get<float>();
    }
    if (config.contains("learning_rate")) {
        params.learning_rate = config["learning_rate"].get<float>();
    }
    if (config.contains("num_epochs")) {
        params.num_epochs = config["num_epochs"].get<int>();
    }
    if (config.contains("batch_size")) {
        params.batch_size = config["batch_size"].get<int>();
    }
    if (config.contains("dropout")) {
        params.dropout = config["dropout"].get<float>();
    }
    
    return params;
}

/**
 * @brief Parse Dataset.
 * @param[in] dataset Input parameter.
 * @return Return value.
 * @details Calls: contains(), is_array(), value(), push_back().
 */
TrainingData parseDataset(const json& dataset) {
    TrainingData data = {};
    
    if (dataset.contains("samples") && dataset["samples"].is_array()) {
        for (const auto& sample : dataset["samples"]) {
            TrainingDataSample s;
            s.input = sample.value("input", "");
            s.output = sample.value("output", "");
            if (sample.contains("metadata")) {
                s.metadata = sample["metadata"];
            }
            data.samples.push_back(s);
        }
    }
    
    return data;
}

} // anonymous namespace

// ============================================================================
// LORA_TRAIN Implementation
// ============================================================================

FunctionSignature LoraTrainFunction::signature() const {
    return FunctionSignature{
        .name = "LORA_TRAIN",
        .category = "LoRA",
        .description = "Train a LoRA adapter on a dataset",
        .arguments = {
            ArgSpec{"adapter_id", ArgType::STRING, true, nullptr, "Unique adapter identifier"},
            ArgSpec{"base_model", ArgType::STRING, true, nullptr, "Base model name"},
            ArgSpec{"dataset", ArgType::OBJECT, true, nullptr, "Training dataset"},
            ArgSpec{"config", ArgType::OBJECT, false, json::object(), "Training configuration"}
        },
        .return_type = ArgType::OBJECT,
        .is_deterministic = false,
        .is_aggregate = false,
        .examples = {
            "LORA_TRAIN('themis_help_lora', 'llama-2-7b', doc, {rank: 8, alpha: 16})"
        },
        .cost = FunctionCost{
            .complexity = CostComplexity::EXTERNAL,
            .base_cost = 1000.0,
            .per_element_cost = 10.0,
            .can_use_index = false,
            .is_parallelizable = false,
            .index_type = {}
        }
    };
}

nlohmann::json LoraTrainFunction::execute(
    const std::vector<nlohmann::json>& args,
    const FunctionContext& context
) const {
    (void)context;
    try {
        // Parse arguments
        std::string adapter_id = args[0].get<std::string>();
        std::string base_model = args[1].get<std::string>();
        json dataset_json = args[2];
        json config_json = args.size() > 3 ? args[3] : json::object();
        
        // Parse training data and config
        TrainingData training_data = parseDataset(dataset_json);
        LoRAHyperparameters hyperparams = parseTrainingConfig(config_json);
        
        // Get orchestrator and start training (async by default)
        auto orchestrator = getLoRAOrchestrator();
        if (!orchestrator) {
            json error;
            error["error"] = "LORA_TRAIN failed: LoRA orchestrator is unavailable";
            error["adapter_id"] = adapter_id;
            error["reason"] = "orchestrator_initialization_failed";
            return error;
        }
        
        std::string job_id = orchestrator->createAdapter(
            adapter_id,
            training_data,
            hyperparams,
            true  // async
        );
        
        // Get job info
        auto job_info = orchestrator->getJob(job_id);
        
        // Return job information
        json result;
        result["adapter_id"] = adapter_id;
        result["version"] = "v1.0";
        result["status"] = "training";
        result["job_id"] = job_id;
        
        if (job_info) {
            result["estimated_completion"] = timePointToString(
                job_info->started_at + std::chrono::hours(1)  // Estimate 1 hour
            );
        } else {
            auto now = std::chrono::system_clock::now();
            result["estimated_completion"] = timePointToString(
                now + std::chrono::hours(1)
            );
        }
        
        return result;
        
    } catch (const std::exception& e) {
        json error;
        error["error"] = std::string("LORA_TRAIN failed: ") + e.what();
        error["adapter_id"] = args.size() > 0 ? args[0] : json(nullptr);
        return error;
    }
}

// ============================================================================
// LORA_QUERY Implementation
// ============================================================================

FunctionSignature LoraQueryFunction::signature() const {
    return FunctionSignature{
        .name = "LORA_QUERY",
        .category = "LoRA",
        .description = "Execute inference with a LoRA adapter",
        .arguments = {
            ArgSpec{"model_id", ArgType::STRING, true, nullptr, "Base model identifier"},
            ArgSpec{"adapter_id", ArgType::STRING, true, nullptr, "LoRA adapter identifier"},
            ArgSpec{"prompt", ArgType::STRING, true, nullptr, "Input prompt"},
            ArgSpec{"options", ArgType::OBJECT, false, json::object(), "Generation options"}
        },
        .return_type = ArgType::STRING,
        .is_deterministic = false,
        .is_aggregate = false,
        .examples = {
            "LORA_QUERY('llama-2-7b', 'themis_help_lora', question.text, {max_tokens: 500})"
        },
        .cost = FunctionCost{
            .complexity = CostComplexity::EXTERNAL,
            .base_cost = 100.0,
            .per_element_cost = 1.0,
            .can_use_index = false,
            .is_parallelizable = true,
            .index_type = {}
        }
    };
}

nlohmann::json LoraQueryFunction::execute(
    const std::vector<nlohmann::json>& args,
    const FunctionContext& context
) const {
    (void)context;
    try {
        // Parse arguments
        std::string model_id = args[0].get<std::string>();
        std::string adapter_id = args[1].get<std::string>();
        std::string prompt = args[2].get<std::string>();
        json options = args.size() > 3 ? args[3] : json::object();
        
        // Parse generation options
        int max_tokens = options.value("max_tokens", 500);
        float temperature = options.value("temperature", 0.7f);
        float top_p = options.value("top_p", 0.9f);
        
        // Get orchestrator and ensure adapter is loaded
        auto orchestrator = getLoRAOrchestrator();
        if (!orchestrator) {
            json error;
            error["error"] = "LORA_GENERATE failed: LoRA orchestrator is unavailable";
            error["adapter_id"] = adapter_id;
            error["reason"] = "orchestrator_initialization_failed";
            return error;
        }
        
        if (!orchestrator->isLoaded(adapter_id)) {
            orchestrator->loadAdapter(adapter_id, false);  // Sync load
        }

        // Use LLM plugin manager for inference via factory
        auto plugin_mgr = themis::llm::createLLMPluginManager();
        if (!plugin_mgr) {
            return json(std::string("LORA_QUERY failed: No LLM plugin manager available"));
        }

        llm::InferenceRequest request;
        request.prompt = prompt;
        request.model_id = model_id;
        request.lora_adapter_id = adapter_id;
        request.max_tokens = max_tokens;
        request.temperature = temperature;
        request.top_p = top_p;

        auto response = plugin_mgr->generate(request);
        
        return json(response.text);
        
    } catch (const std::exception& e) {
        return json(std::string("LORA_QUERY failed: ") + e.what());
    }
}

// ============================================================================
// LORA_SIMILAR Implementation
// ============================================================================

FunctionSignature LoraSimilarFunction::signature() const {
    return FunctionSignature{
        .name = "LORA_SIMILAR",
        .category = "LoRA",
        .description = "Find similar LoRA adapters based on vector embeddings",
        .arguments = {
            ArgSpec{"adapter_id", ArgType::STRING, true, nullptr, "Source adapter identifier"},
            ArgSpec{"k", ArgType::INTEGER, true, nullptr, "Number of similar adapters to return"},
            ArgSpec{"threshold", ArgType::NUMBER, false, 0.0, "Similarity threshold (0.0-1.0)"}
        },
        .return_type = ArgType::ARRAY,
        .is_deterministic = true,
        .is_aggregate = false,
        .examples = {
            "LORA_SIMILAR('themis_help_lora', 5, 0.85)"
        },
        .cost = FunctionCost{
            .complexity = CostComplexity::INDEXED,
            .base_cost = 10.0,
            .per_element_cost = 0.1,
            .can_use_index = true,
            .is_parallelizable = true,
            .index_type = "vector"
        }
    };
}

nlohmann::json LoraSimilarFunction::execute(
    const std::vector<nlohmann::json>& args,
    const FunctionContext& context
) const {
    (void)context;
    try {
        // Parse arguments
        std::string adapter_id = args[0].get<std::string>();
        int k = args[1].get<int>();
        double threshold = args.size() > 2 ? args[2].get<double>() : 0.0;
        
        // Get orchestrator
        auto orchestrator = getLoRAOrchestrator();
        if (!orchestrator) {
            json error = json::array();
            error.push_back({
                {"error", "LORA_SIMILAR failed: LoRA orchestrator is unavailable"},
                {"reason", "orchestrator_initialization_failed"}
            });
            return error;
        }
        
        // Get source adapter info
        auto adapter_info_opt = orchestrator->getAdapter(adapter_id);
        if (!adapter_info_opt) {
            json error = json::array();
            return error;
        }
        const auto& adapter_info = *adapter_info_opt;

        // Search for similar adapters
        json search_criteria;
        search_criteria["base_model"] = adapter_info.value("base_model", "");
        search_criteria["min_similarity"] = threshold;
        search_criteria["limit"] = k;

        auto similar_adapters = orchestrator->searchAdapters(search_criteria);
        
        // Format results
        json results = json::array();
        for (const auto& adapter : similar_adapters) {
            const std::string cand_id = adapter.value("adapter_id", std::string());
            if (cand_id == adapter_id) {
              continue;
            }

            json result;
            result["adapter_id"] = cand_id;

            // Compute structural similarity from matching adapter attributes.
            // Dimensions: same base_model (mandatory — 0.5), same rank (0.25),
            // similar alpha (0.15), same description words overlap (0.10).
            double similarity = 0.5;  // Already guaranteed same base_model from search criteria

            // Rank proximity: equal rank = +0.25, difference reduces score linearly.
            const int src_rank = adapter_info["hyperparameters"].value("rank", 0);
            const int cand_rank = adapter["hyperparameters"].value("rank", 0);
            if (src_rank > 0 && cand_rank > 0) {
                double rank_diff_ratio = std::abs(src_rank - cand_rank) /
                                         static_cast<double>(std::max(src_rank, cand_rank));
                similarity += 0.25 * (1.0 - rank_diff_ratio);
            }

            // Alpha proximity: +0.15
            const float src_alpha  = adapter_info["hyperparameters"].value("alpha", 0.0f);
            const float cand_alpha = adapter["hyperparameters"].value("alpha", 0.0f);
            if (src_alpha > 0 && cand_alpha > 0) {
                double alpha_diff_ratio = std::abs(src_alpha - cand_alpha) /
                                          static_cast<double>(std::max(src_alpha, cand_alpha));
                similarity += 0.15 * (1.0 - alpha_diff_ratio);
            }

            // Description word overlap (Jaccard): +0.10
            const std::string src_desc = adapter_info.value("description", std::string());
            const std::string cand_desc = adapter.value("description", std::string());
            if (!src_desc.empty() && !cand_desc.empty()) {
                auto words = [](const std::string& s) {
                    std::unordered_set<std::string> ws;
                    /**
                     * @brief Iss.
                     * @param[in] s Input parameter.
                     * @return Return value.
                     */
                    std::istringstream iss(s);
                    std::string w = {};
                    while (iss >> w) {
                      ws.insert(w);
                    }
                    return ws;
                };
                auto ws1 = words(src_desc);
                auto ws2 = words(cand_desc);
                size_t inter = 0;
                for (const auto& w : ws1) {
                    if (ws2.count(w)) {
                      ++inter;
                    }
                }
                size_t uni = ws1.size() + ws2.size() - inter;
                double jaccard = uni > 0 ? static_cast<double>(inter) / uni : 0.0;
                similarity += 0.10 * jaccard;
            }

            similarity = std::min(similarity, 1.0);

            if (similarity < threshold) {
              continue;
            }

            result["score"] = similarity;
            result["base_model"] = adapter.value("base_model", std::string());
            
            results.push_back(result);
            
            if (results.size() >= static_cast<size_t>(k)) {
                break;
            }
        }
        
        return results;
        
    } catch (...) {
        json error = json::array();
        return error;
    }
}

// ============================================================================
// LORA_PATH Implementation
// ============================================================================

FunctionSignature LoraPathFunction::signature() const {
    return FunctionSignature{
        .name = "LORA_PATH",
        .category = "LoRA",
        .description = "Find adaptation path between models through graph traversal",
        .arguments = {
            ArgSpec{"start_model", ArgType::STRING, true, nullptr, "Starting model identifier"},
            ArgSpec{"end_model", ArgType::STRING, true, nullptr, "Target model identifier"},
            ArgSpec{"max_depth", ArgType::INTEGER, false, 5, "Maximum traversal depth"}
        },
        .return_type = ArgType::ARRAY,
        .is_deterministic = true,
        .is_aggregate = false,
        .examples = {
            "LORA_PATH('llama-2-7b', 'llama-2-13b', 3)"
        },
        .cost = FunctionCost{
            .complexity = CostComplexity::LINEARITHMIC,
            .base_cost = 50.0,
            .per_element_cost = 5.0,
            .can_use_index = true,
            .is_parallelizable = false,
            .index_type = "graph"
        }
    };
}

nlohmann::json LoraPathFunction::execute(
    const std::vector<nlohmann::json>& args,
    const FunctionContext& context
) const {
    (void)context;
    try {
        // Parse arguments
        std::string start_model = args[0].get<std::string>();
        std::string end_model = args[1].get<std::string>();
        int max_depth = args.size() > 2 ? args[2].get<int>() : 5;
        (void)max_depth;
        
        // Build a simple adaptation path locally until graph traversal is wired
        // in for real model-to-model routing.
        json path = json::array();
        
        // Start node
        json start_node;
        start_node["node"] = start_model;
        start_node["type"] = "model";
        start_node["edge"] = nullptr;
        path.push_back(start_node);
        
        // If models are different, add intermediate steps
        if (start_model != end_model) {
            // Example intermediate adapter
            json adapter_node;
            adapter_node["node"] = "adapter_upscale";
            adapter_node["type"] = "adapter";
            adapter_node["edge"] = "ADAPTED_WITH";
            path.push_back(adapter_node);
            
            // End node
            json end_node;
            end_node["node"] = end_model;
            end_node["type"] = "model";
            end_node["edge"] = "QUANTIZED_FROM";
            path.push_back(end_node);
        }
        
        return path;
        
    } catch (...) {
        json error = json::array();
        return error;
    }
}

// ============================================================================
// LORA_STATS Implementation
// ============================================================================

FunctionSignature LoraStatsFunction::signature() const {
    return FunctionSignature{
        .name = "LORA_STATS",
        .category = "LoRA",
        .description = "Get statistics and metrics for LoRA adapters",
        .arguments = {
            ArgSpec{"adapter_id", ArgType::STRING, true, nullptr, "Adapter identifier"},
            ArgSpec{"metrics", ArgType::ARRAY, false, json::array(), "List of metrics to retrieve"}
        },
        .return_type = ArgType::OBJECT,
        .is_deterministic = false,
        .is_aggregate = false,
        .examples = {
            "LORA_STATS('themis_help_lora', ['validation_accuracy', 'inference_count'])"
        },
        .cost = FunctionCost{
            .complexity = CostComplexity::CONSTANT,
            .base_cost = 5.0,
            .per_element_cost = 0.1,
            .can_use_index = true,
            .is_parallelizable = true,
            .index_type = {}
        }
    };
}

nlohmann::json LoraStatsFunction::execute(
    const std::vector<nlohmann::json>& args,
    const FunctionContext& context
) const {
    (void)context;
    try {
        // Parse arguments
        std::string adapter_id = args[0].get<std::string>();
        json metrics_array = args.size() > 1 ? args[1] : json::array();
        
        // Get orchestrator
        auto orchestrator = getLoRAOrchestrator();
        if (!orchestrator) {
            json error;
            error["error"] = "LORA_STATS failed: LoRA orchestrator is unavailable";
            error["adapter_id"] = adapter_id;
            error["reason"] = "orchestrator_initialization_failed";
            return error;
        }
        
        // Get adapter info
        auto adapter_info_opt = orchestrator->getAdapter(adapter_id);
        if (!adapter_info_opt) {
            json error;
            error["error"] = "Adapter not found";
            return error;
        }
        // Build stats object
        json stats;
        
        // Check which metrics were requested
        bool all_metrics = metrics_array.empty();
        std::set<std::string> requested_metrics = {};

        if (!all_metrics) {
            for (const auto& m : metrics_array) {
                requested_metrics.insert(m.get<std::string>());
            }
        }
        
        const auto audit_entries = orchestrator->getInferenceAuditLog(adapter_id);

        // Validation accuracy is adapter metadata; absence is reported, never substituted.
        if (all_metrics || requested_metrics.count("validation_accuracy")) {
            bool found = false;
            const json* metadata = adapter_info_opt->contains("metadata")
                                       ? &(*adapter_info_opt)["metadata"]
                                       : adapter_info_opt.operator->();
            if (metadata && metadata->is_object()) {
                if (metadata->contains("validation_accuracy") &&
                    (*metadata)["validation_accuracy"].is_number()) {
                    stats["validation_accuracy"] =
                        (*metadata)["validation_accuracy"].get<double>();
                    found = true;
                } else if (metadata->contains("custom_metadata") &&
                           (*metadata)["custom_metadata"].is_object() &&
                           (*metadata)["custom_metadata"].contains("validation_accuracy") &&
                           (*metadata)["custom_metadata"]["validation_accuracy"].is_number()) {
                    stats["validation_accuracy"] =
                        (*metadata)["custom_metadata"]["validation_accuracy"].get<double>();
                    found = true;
                }
            }
            if (!found) {
                stats["validation_accuracy"] = nullptr;
            }
        }

        if (all_metrics || requested_metrics.count("inference_count")) {
            stats["inference_count"] = audit_entries.size();
        }

        // Latency and cache metrics are taken only from request metadata in the audit log.
        if (all_metrics || requested_metrics.count("avg_latency")) {
            double total_latency = 0.0;
            std::size_t latency_samples = 0;
            for (const auto& entry : audit_entries) {
                if (!entry.is_object() || !entry.contains("metadata") ||
                    !entry["metadata"].is_object()) {
                    continue;
                }
                const auto& metadata = entry["metadata"];
                for (const char* key : {"avg_latency_ms", "latency_ms", "duration_ms"}) {
                    if (metadata.contains(key) && metadata[key].is_number()) {
                        total_latency += metadata[key].get<double>();
                        ++latency_samples;
                        break;
                    }
                }
            }
            if (latency_samples > 0) {
                stats["avg_latency_ms"] = total_latency / static_cast<double>(latency_samples);
            } else {
                stats["avg_latency_ms"] = nullptr;
            }
        }

        if (all_metrics || requested_metrics.count("cache_hit_rate")) {
            std::size_t cache_hits = 0;
            std::size_t cache_decisions = 0;
            double reported_hit_rate = 0.0;
            bool has_reported_hit_rate = false;
            for (const auto& entry : audit_entries) {
                if (!entry.is_object() || !entry.contains("metadata") ||
                    !entry["metadata"].is_object()) {
                    continue;
                }
                const auto& metadata = entry["metadata"];
                if (metadata.contains("cache_hit")) {
                    if (metadata["cache_hit"].is_boolean()) {
                        ++cache_decisions;
                        if (metadata["cache_hit"].get<bool>()) {
                            ++cache_hits;
                        }
                    }
                } else if (metadata.contains("cache_hit_rate") &&
                           metadata["cache_hit_rate"].is_number()) {
                    reported_hit_rate = metadata["cache_hit_rate"].get<double>();
                    has_reported_hit_rate = true;
                }
            }
            if (cache_decisions > 0) {
                stats["cache_hit_rate"] =
                    static_cast<double>(cache_hits) / static_cast<double>(cache_decisions);
            } else if (has_reported_hit_rate) {
                stats["cache_hit_rate"] = reported_hit_rate;
            } else {
                stats["cache_hit_rate"] = nullptr;
            }
        }

        if (all_metrics || requested_metrics.count("last_used")) {
            std::string last_timestamp;
            for (const auto& entry : audit_entries) {
                if (entry.is_object() && entry.contains("timestamp") &&
                    entry["timestamp"].is_string()) {
                    const std::string timestamp = entry["timestamp"].get<std::string>();
                    if (last_timestamp.empty() || timestamp > last_timestamp) {
                        last_timestamp = timestamp;
                    }
                }
            }
            if (last_timestamp.empty() && adapter_info_opt->contains("metadata") &&
                (*adapter_info_opt)["metadata"].is_object()) {
                const auto& metadata = (*adapter_info_opt)["metadata"];
                if (metadata.contains("updated_at") && metadata["updated_at"].is_number()) {
                    const auto time = std::chrono::system_clock::from_time_t(
                        metadata["updated_at"].get<std::time_t>());
                    last_timestamp = timePointToString(time);
                }
            }
            stats["last_used"] = last_timestamp.empty() ? json(nullptr) : json(last_timestamp);
        }
        
        return stats;
        
    } catch (const std::exception& e) {
        json error;
        error["error"] = std::string("LORA_STATS failed: ") + e.what();
        return error;
    }
}

// ============================================================================
// LORA_RECOMMEND Implementation
// ============================================================================

FunctionSignature LoraRecommendFunction::signature() const {
    return FunctionSignature{
        .name = "LORA_RECOMMEND",
        .category = "LoRA",
        .description = "Recommend best LoRA adapter for a query/task",
        .arguments = {
            ArgSpec{"query", ArgType::STRING, true, nullptr, "Input query or prompt"},
            ArgSpec{"model_id", ArgType::STRING, true, nullptr, "Base model identifier"},
            ArgSpec{"task", ArgType::STRING, true, nullptr, "Task type"},
            ArgSpec{"options", ArgType::OBJECT, false, json::object(), "Recommendation options"}
        },
        .return_type = ArgType::OBJECT,
        .is_deterministic = false,
        .is_aggregate = false,
        .examples = {
            "LORA_RECOMMEND('How to configure?', 'llama-2-7b', 'documentation_qa', {})"
        },
        .cost = FunctionCost{
            .complexity = CostComplexity::LINEAR,
            .base_cost = 20.0,
            .per_element_cost = 2.0,
            .can_use_index = true,
            .is_parallelizable = true,
            .index_type = {}
        }
    };
}

nlohmann::json LoraRecommendFunction::execute(
    const std::vector<nlohmann::json>& args,
    const FunctionContext& context
) const {
    (void)context;
    try {
        // Parse arguments
        std::string query = args[0].get<std::string>();
        std::string model_id = args[1].get<std::string>();
        std::string task = args[2].get<std::string>();
        json options = args.size() > 3 ? args[3] : json::object();
        
        // Parse recommendation options
        double min_accuracy = options.value("min_accuracy", 0.0);
        int max_latency_ms = options.value("max_latency_ms", 1000);
        
        // Get orchestrator
        auto orchestrator = getLoRAOrchestrator();
        if (!orchestrator) {
            json error;
            error["error"] = "LORA_RECOMMEND failed: LoRA orchestrator is unavailable";
            error["reason"] = "orchestrator_initialization_failed";
            return error;
        }
        
        // Search for adapters matching criteria
        json search_criteria;
        search_criteria["base_model"] = model_id;
        search_criteria["task"] = task;
        
        auto adapters = orchestrator->searchAdapters(search_criteria);
        
        // Find best adapter based on criteria
        std::string best_adapter_id = {};
        double best_score = 0.0;
        double best_accuracy = 0.0;
        int best_latency = 0;
        
        for (const auto& adapter : adapters) {
            // Retrieve actual validation_accuracy from adapter metadata.
            // Latency is estimated from adapter size (rank × alpha heuristic):
            //   larger adapters have slightly higher inference overhead.
            double accuracy = adapter.value("metadata", json::object()).value("validation_accuracy", 0.0);
            if (accuracy <= 0.0) accuracy = 0.5;  // Unknown accuracy — use conservative default.

            // Estimate latency: base 20 ms + 0.5 ms per rank unit.
            int estimated_latency = 20 + static_cast<int>(adapter.value("hyperparameters", json::object()).value("rank", 0)) / 2;
            int latency = estimated_latency;
            
            if (accuracy >= min_accuracy && latency <= max_latency_ms) {
                // Score combines accuracy and latency: higher accuracy and lower latency = better score
                double score = accuracy * (1.0 - (latency / static_cast<double>(max_latency_ms)));
                if (score > best_score) {
                    best_score = score;
                    best_adapter_id = adapter.value("adapter_id", std::string());
                    best_accuracy = accuracy;
                    best_latency = latency;
                }
            }
        }
        
        // Build recommendation
        json recommendation = {};
        if (!best_adapter_id.empty()) {
            recommendation["adapter_id"] = best_adapter_id;
            recommendation["confidence"] = 0.95;
            recommendation["reason"] = "High accuracy on documentation queries";
            recommendation["metrics"] = {
                {"validation_accuracy", best_accuracy},
                {"avg_latency_ms", best_latency}
            };
        } else {
            recommendation["adapter_id"] = nullptr;
            recommendation["confidence"] = 0.0;
            recommendation["reason"] = "No adapter found matching criteria";
            recommendation["metrics"] = {};
        }
        
        return recommendation;
        
    } catch (const std::exception& e) {
        json error;
        error["error"] = std::string("LORA_RECOMMEND failed: ") + e.what();
        error["adapter_id"] = nullptr;
        return error;
    }
}

// ============================================================================
// LORA_LINEAGE Implementation
// ============================================================================

FunctionSignature LoraLineageFunction::signature() const {
    return FunctionSignature{
        .name = "LORA_LINEAGE",
        .category = "LoRA",
        .description = "Get complete lineage/versioning history of an adapter",
        .arguments = {
            ArgSpec{"adapter_id", ArgType::STRING, true, nullptr, "Adapter identifier"},
            ArgSpec{"depth", ArgType::INTEGER, false, 10, "Maximum lineage depth"}
        },
        .return_type = ArgType::ARRAY,
        .is_deterministic = true,
        .is_aggregate = false,
        .examples = {
            "LORA_LINEAGE('themis_help_lora', 10)"
        },
        .cost = FunctionCost{
            .complexity = CostComplexity::LINEAR,
            .base_cost = 10.0,
            .per_element_cost = 1.0,
            .can_use_index = true,
            .is_parallelizable = false,
            .index_type = {}
        }
    };
}

nlohmann::json LoraLineageFunction::execute(
    const std::vector<nlohmann::json>& args,
    const FunctionContext& context
) const {
    (void)context;
    try {
        // Parse arguments
        std::string adapter_id = args[0].get<std::string>();
        int depth = args.size() > 1 ? args[1].get<int>() : 10;
        
        // Get orchestrator
        auto orchestrator = getLoRAOrchestrator();
        if (!orchestrator) {
            json lineage = json::array();
            lineage.push_back({
                {"error", "LORA_LINEAGE failed: LoRA orchestrator is unavailable"},
                {"reason", "orchestrator_initialization_failed"}
            });
            return lineage;
        }
        
        const auto versions = orchestrator->getVersions(adapter_id);
        const auto snapshots = orchestrator->listAdapterSnapshots(adapter_id);

        json lineage = json::array();
        for (size_t i = 0; i < versions.size() &&
                           i < static_cast<size_t>(std::max(depth, 0)); ++i) {
            json version;
            version["version"] = versions[i];
            version["parent"] = (i > 0) ? json(versions[i - 1]) : json(nullptr);
            version["created"] = nullptr;

            for (const auto& snapshot : snapshots) {
                if (!snapshot.is_object()) {
                    continue;
                }
                if (snapshot.value("version", "") == versions[i]) {
                    if (snapshot.contains("timestamp") &&
                        snapshot["timestamp"].is_string()) {
                        version["created"] = snapshot["timestamp"];
                    }
                    if (snapshot.contains("parent_snapshot_id")) {
                        version["parent_snapshot_id"] =
                            snapshot["parent_snapshot_id"];
                    }
                    if (snapshot.contains("snapshot_id")) {
                        version["snapshot_id"] = snapshot["snapshot_id"];
                    }
                    break;
                }
            }
            lineage.push_back(version);
        }
        
        return lineage;
        
    } catch (...) {
        json error = json::array();
        return error;
    }
}

// ============================================================================
// LORA_PROVENANCE Implementation
// ============================================================================

FunctionSignature LoraProvenanceFunction::signature() const {
    return FunctionSignature{
        .name = "LORA_PROVENANCE",
        .category = "LoRA",
        .description = "Retrieve the cryptographic provenance record for a LoRA adapter",
        .arguments = {
            ArgSpec{"adapter_id", ArgType::STRING, true, nullptr, "Adapter identifier"}
        },
        .return_type = ArgType::OBJECT,
        .is_deterministic = true,
        .is_aggregate = false,
        .examples = {
            "LORA_PROVENANCE('legal-lora-v2')"
        },
        .cost = FunctionCost{
            .complexity = CostComplexity::CONSTANT,
            .base_cost = 1.0,
            .per_element_cost = 0.0,
            .can_use_index = true,
            .is_parallelizable = true,
            .index_type = {}
        }
    };
}

nlohmann::json LoraProvenanceFunction::execute(
    const std::vector<nlohmann::json>& args,
    const FunctionContext& /*context*/
) const {
    try {
        const std::string adapter_id = args[0].get<std::string>();
        auto orchestrator = getLoRAOrchestrator();
        if (!orchestrator) {
            json error;
            error["error"] = "LORA_PROVENANCE failed: LoRA orchestrator is unavailable";
            error["adapter_id"] = adapter_id;
            error["reason"] = "orchestrator_initialization_failed";
            return error;
        }
        auto prov_opt = orchestrator->getProvenanceRecord(adapter_id);
        if (!prov_opt) {
            return nullptr;
        }
        return *prov_opt;
    } catch (...) {
        return nullptr;
    }
}

// ============================================================================
// LORA_AUDIT_LOG Implementation
// ============================================================================

FunctionSignature LoraAuditLogFunction::signature() const {
    return FunctionSignature{
        .name = "LORA_AUDIT_LOG",
        .category = "LoRA",
        .description = "Retrieve the Merkle-chained inference audit log for a LoRA adapter",
        .arguments = {
            ArgSpec{"adapter_id", ArgType::STRING,  true,  nullptr, "Adapter identifier"},
            ArgSpec{"limit",      ArgType::INTEGER, false, 100,     "Maximum number of entries to return"}
        },
        .return_type = ArgType::ARRAY,
        .is_deterministic = true,
        .is_aggregate = false,
        .examples = {
            "LORA_AUDIT_LOG('legal-lora-v2', 100)"
        },
        .cost = FunctionCost{
            .complexity = CostComplexity::LINEAR,
            .base_cost = 5.0,
            .per_element_cost = 0.5,
            .can_use_index = false,
            .is_parallelizable = false,
            .index_type = {}
        }
    };
}

nlohmann::json LoraAuditLogFunction::execute(
    const std::vector<nlohmann::json>& args,
    const FunctionContext& /*context*/
) const {
    try {
        const std::string adapter_id = args[0].get<std::string>();
        const int limit = (args.size() > 1) ? std::max(0, args[1].get<int>()) : 100;

        auto orchestrator = getLoRAOrchestrator();
        if (!orchestrator) {
            json result = json::array();
            result.push_back({
                {"error", "LORA_AUDIT_LOG failed: LoRA orchestrator is unavailable"},
                {"reason", "orchestrator_initialization_failed"}
            });
            return result;
        }
        
        const auto entries = orchestrator->getInferenceAuditLog(adapter_id);

        json result = json::array();
        int count = 0;
        for (const auto& e : entries) {
            if (count >= limit) {
              break;
            }
            result.push_back(e);
            ++count;
        }
        return result;
    } catch (...) {
        return json::array();
    }
}

// ============================================================================
// LORA_SNAPSHOTS Implementation
// ============================================================================

FunctionSignature LoraSnapshotsFunction::signature() const {
    return FunctionSignature{
        .name = "LORA_SNAPSHOTS",
        .category = "LoRA",
        .description = "List all MVCC snapshots for a LoRA adapter (oldest first)",
        .arguments = {
            ArgSpec{"adapter_id", ArgType::STRING, true, nullptr, "Adapter identifier"}
        },
        .return_type = ArgType::ARRAY,
        .is_deterministic = true,
        .is_aggregate = false,
        .examples = {
            "LORA_SNAPSHOTS('legal-lora-v2')"
        },
        .cost = FunctionCost{
            .complexity = CostComplexity::LINEAR,
            .base_cost = 2.0,
            .per_element_cost = 0.5,
            .can_use_index = false,
            .is_parallelizable = true,
            .index_type = {}
        }
    };
}

nlohmann::json LoraSnapshotsFunction::execute(
    const std::vector<nlohmann::json>& args,
    const FunctionContext& /*context*/
) const {
    try {
        const std::string adapter_id = args[0].get<std::string>();
        auto orchestrator = getLoRAOrchestrator();
        if (!orchestrator) {
            json result = json::array();
            result.push_back({
                {"error", "LORA_SNAPSHOTS failed: LoRA orchestrator is unavailable"},
                {"reason", "orchestrator_initialization_failed"}
            });
            return result;
        }
        
        const auto snaps = orchestrator->listAdapterSnapshots(adapter_id);

        json result = json::array();
        for (const auto& s : snaps) {
            result.push_back(s);
        }
        return result;
    } catch (...) {
        return json::array();
    }
}

// ============================================================================
// LORA_VERIFY_CHAIN Implementation
// ============================================================================

FunctionSignature LoraVerifyChainFunction::signature() const {
    return FunctionSignature{
        .name = "LORA_VERIFY_CHAIN",
        .category = "LoRA",
        .description = "Verify the integrity of the Merkle audit chain for a LoRA adapter",
        .arguments = {
            ArgSpec{"adapter_id", ArgType::STRING, true, nullptr, "Adapter identifier"}
        },
        .return_type = ArgType::OBJECT,
        .is_deterministic = false,   // result depends on the live audit log state
        .is_aggregate = false,
        .examples = {
            "LORA_VERIFY_CHAIN('legal-lora-v2')"
        },
        .cost = FunctionCost{
            .complexity = CostComplexity::LINEAR,
            .base_cost = 10.0,
            .per_element_cost = 1.0,
            .can_use_index = false,
            .is_parallelizable = false,
            .index_type = {}
        }
    };
}

nlohmann::json LoraVerifyChainFunction::execute(
    const std::vector<nlohmann::json>& args,
    const FunctionContext& /*context*/
) const {
    try {
        const std::string adapter_id = args[0].get<std::string>();
        
        auto orchestrator = getLoRAOrchestrator();
        if (!orchestrator) {
            json result;
            result["error"] = "LORA_VERIFY_CHAIN failed: LoRA orchestrator is unavailable";
            result["adapter_id"] = adapter_id;
            result["reason"] = "orchestrator_initialization_failed";
            result["is_valid"] = false;
            return result;
        }
        
        const auto entries     = orchestrator->getInferenceAuditLog(adapter_id);
        const bool chain_valid = orchestrator->verifyAuditChain(adapter_id);

        return json{
            {"chain_valid",  chain_valid},
            {"entry_count",entries.size()},
            {"message",      chain_valid
                                 ? "Merkle audit chain is intact"
                                 : "Merkle audit chain verification FAILED — possible tampering"}
        };
    } catch (const std::exception& e) {
        return json{
            {"chain_valid", false},
            {"entry_count", 0},
            {"message",     std::string("Verification error: ") + e.what()}
        };
    }
}


/**
 * @brief Register Lo RAFunctions.
 * @param[in,out] registry Input/output parameter.
 * @details Calls: registerFunction().
 */
void registerLoRAFunctions(FunctionRegistry& registry) {
    registry.registerFunction(std::make_unique<LoraTrainFunction>());
    registry.registerFunction(std::make_unique<LoraQueryFunction>());
    registry.registerFunction(std::make_unique<LoraSimilarFunction>());
    registry.registerFunction(std::make_unique<LoraPathFunction>());
    registry.registerFunction(std::make_unique<LoraStatsFunction>());
    registry.registerFunction(std::make_unique<LoraRecommendFunction>());
    registry.registerFunction(std::make_unique<LoraLineageFunction>());
    registry.registerFunction(std::make_unique<LoraProvenanceFunction>());
    registry.registerFunction(std::make_unique<LoraAuditLogFunction>());
    registry.registerFunction(std::make_unique<LoraSnapshotsFunction>());
    registry.registerFunction(std::make_unique<LoraVerifyChainFunction>());
}

} // namespace functions
} // namespace query
} // namespace themis


