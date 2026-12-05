/**
 * @file function_registry.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 100/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */

#include "query/functions/function_registry.h"
#include "query/functions/string_functions.h"
#include "query/functions/math_functions.h"
#include "query/functions/array_functions.h"
#include "query/functions/date_functions.h"
#include "query/functions/document_functions.h"
#include "query/functions/json_path_functions.h"
#include "query/functions/geo_functions.h"
#include "query/functions/crs_functions.h"
#include "query/functions/vector_functions.h"
#include "query/functions/graph_functions.h"
#include "query/functions/graph_extensions.h"
#include "query/functions/relational_functions.h"
#include "query/functions/file_functions.h"
#include "query/functions/collection_functions.h"
#include "query/functions/security_functions.h"
#include "query/functions/graphql_functions.h"
#ifdef THEMIS_ENABLE_LLM
#include "query/functions/lora_functions.h"
#include "aql/classify_bridge.h"
#endif
#include "query/functions/ethics_functions.h"
#include "query/functions/process_mining_functions.h"
#include "query/functions/fulltext_functions.h"
#include "query/functions/tensor_functions.h"

#include <iostream>
#include <stdexcept>

namespace themis {
namespace query {
namespace functions {

namespace {

class AutoMLPredictFunction final : public IFunction {
public:
    FunctionSignature signature() const override {
        FunctionSignature sig;
        sig.name = "AUTOML_PREDICT";
        sig.category = "Analytics";
        sig.description =
            "Predict with an authenticated, tenant-scoped immutable AutoML artifact version.";
        sig.arguments = {
            {"model_id", ArgType::STRING, true, nullptr, "Immutable artifact model ID"},
            {"immutable_version", ArgType::STRING, true, nullptr, "Exact artifact version"},
            {"numeric_features", ArgType::OBJECT, true, nullptr,
             "Object containing numeric model features"}
        };
        sig.return_type = ArgType::ANY;
        sig.is_deterministic = false;
        sig.cost.complexity = CostComplexity::EXTERNAL;
        sig.cost.base_cost = 100.0;
        return sig;
    }

    nlohmann::json execute(
        const std::vector<nlohmann::json>& args,
        const FunctionContext& context) const override {
        if (args.size() != 3 || !args[0].is_string() ||
            !args[1].is_string() || !args[2].is_object()) {
            throw std::runtime_error(
                "AUTOML_PREDICT expects (model_id, immutable_version, numeric_features_object)");
        }
        return context.predictAutoML(
            args[0].get<std::string>(),
            args[1].get<std::string>(),
            args[2]);
    }
};

} // namespace

/**
 * @brief Register Builtin Functions.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: FunctionRegistry::instance(), registerStringFunctions(), registerMathFunctions(), registerArrayFunctions(), registerDateFunctions(), registerDocumentFunctions(), registerJsonPathFunctions(), registerGeoFunctions().
 */
void registerBuiltinFunctions() {
    try {
        auto& registry = FunctionRegistry::instance();
        
        // Core data manipulation functions
        registerStringFunctions(registry);
        registerMathFunctions(registry);
        registerArrayFunctions(registry);
        registerDateFunctions(registry);
        registerDocumentFunctions(registry);
        registerJsonPathFunctions(registry);    // JSONPath query functions
        
        // Multi-model functions
        registerGeoFunctions(registry);         // Spatial/GIS operations
        registerCrsFunctions(registry);         // Coordinate transformations (ETRS89, UTM, etc.)
        registerVectorFunctions(registry);      // ML embeddings & similarity
        registerGraphFunctions(registry);       // Graph traversal & analysis
        registerGraphExtensions(registry);      // Advanced graph functions (betweenness centrality, community detection)
        
        // SQL-compatible functions
        registerRelationalFunctions(registry);  // Joins, aggregation, window functions
        
        // File/storage functions
        registerFileFunctions(registry);        // Path manipulation, MIME types
        
        // Collection and logical functions (JSON-native, Excel-style)
        // Includes: ARRAY, DICT, JSON, HOLIDAYS, AND, OR, IF, SWITCH, ALL, ANY, etc.
        registerCollectionFunctions(registry);
        
        // Security functions (validation, sanitization, masking)
        // Includes: IS_EMAIL, IS_URL, IS_UUID, SANITIZE, HAS_INJECTION, MASK, etc.
        registerSecurityFunctions();

        // GraphQL integration function
        // Includes: GRAPHQL(query, variables?) – execute embedded GraphQL documents
        // Cost: CostComplexity::EXTERNAL (base_cost=100) – treated as expensive I/O
        // by the optimizer; complexity guard rejects queries > kGraphQLMaxComplexity.
        registerGraphQLFunctions(registry);
        
#ifdef THEMIS_ENABLE_LLM
        // LoRA functions (LLM adapter management and operations)
        // Includes: LORA_TRAIN, LORA_QUERY, LORA_SIMILAR, LORA_PATH, LORA_STATS, LORA_RECOMMEND, LORA_LINEAGE
        registerLoRAFunctions(registry);
        
        // Wire the CLASSIFY bridge into DocsAssistantFunctions so that
        // detectIntentWithNativeNLP() uses the native NLP path instead of
        // always falling through to the LLM intent-detection round-trip.
        themis::aql::registerClassifyBridge();
#endif
        
        // Ethics AI functions (ethical decision-making and evaluation)
        // Includes: ETHICS_MAKE_DECISION, ETHICS_EVALUATE, ETHICS_GET_ARGUMENTS, ETHICS_FIND_SIMILAR_DILEMMAS, etc.
        registerEthicsFunctions(registry);
        
        // Process Mining functions (process discovery, conformance checking, pattern matching)
        // Includes: PM_EXTRACT_LOG, PM_DISCOVER_PROCESS, PM_FIND_SIMILAR, PM_COMPARE_IDEAL, PM_CONFORMANCE, etc.
        registerProcessMiningFunctions(registry);
        
        // Tensor Network functions (TT-compressed domain operations)
        // Includes: TENSOR_SIMILARITY, TENSOR_NORM, TENSOR_SLICE, TENSOR_COMPRESS, TENSOR_INFO
        // Ref: Oseledets (2011) TT-SVD; Holtz et al. (2012) TT-format algebra
        registerTensorFunctions(registry);
        
        // Fulltext functions (search, phrase matching, fuzzy search, n-gram similarity)
        // Includes: FULLTEXT, PHRASE, FUZZY, NGRAM_MATCH, TOKENS, SOUNDEX, METAPHONE, DOUBLE_METAPHONE
        registerFulltextFunctions(registry);

        // Read-only, request-scoped inference. The function itself has no storage or
        // authentication fallback; the host supplies a verified provider per execution.
        registry.registerFunction(std::make_unique<AutoMLPredictFunction>());
    } catch (const std::exception& ex) {
        // Re-throw with more context - will be caught by FunctionRegistryInitializer
        std::cerr << "registerBuiltinFunctions() exception: " << ex.what() << std::endl;
        throw std::runtime_error(std::string("Failed to register builtin functions: ") + ex.what());
    }
}

} // namespace functions
} // namespace query
} // namespace themis
