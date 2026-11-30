/**
 * @file buffer_api_handler.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include <boost/beast.hpp>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include "timeseries/ts_auto_buffer.h"
#include "index/vector_auto_buffer.h"
#include "index/graph_auto_buffer.h"

namespace themis {

// Forward declarations
class TSStore;
class VectorIndexManager;
class PropertyGraphManager;

namespace server {

namespace beast = boost::beast;
namespace http = beast::http;
using json = nlohmann::json;

class BufferAPIHandler {
public:
    BufferAPIHandler(
        std::shared_ptr<TSStore> tsstore = nullptr,
        std::shared_ptr<VectorIndexManager> vector_index = nullptr,
        std::shared_ptr<PropertyGraphManager> graph_manager = nullptr
    );
    
    ~BufferAPIHandler();
    
    /**
     * @brief Start.
     */
    void start();
    
    /**
     * @brief Stop.
     */
    void stop();
    
    /**
     * @brief Handle TSPut Buffered.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> handleTSPutBuffered(
        const http::request<http::string_body>& req);
    
    /**
     * @brief Enqueue a validated embedding in the vector buffer.
     * @param[in] req Borrowed JSON request with non-empty string `pk` and a
     * finite numeric `embedding` array matching the initialized dimension.
     * Explicit `model_id` is unsupported at request or metadata level.
     * @return HTTP 400 for invalid input, 503 for an unavailable index, 200
     * on enqueue, or 500 on a buffer error. A size-triggered flush failure
     * may already have enqueued or committed the operation; do not resubmit
     * it. An error stating "not enqueued" rejects the new operation before
     * enqueue; a capacity flush may still have committed earlier operations.
     * @note Enqueue success is not a storage commit, ANN visibility, or a
     * model-identity guarantee. This handler does not itself enforce auth.
     */
    http::response<http::string_body> handleVectorAddBuffered(
        const http::request<http::string_body>& req);
    
    /**
     * @brief Handle Graph Add Buffered.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> handleGraphAddBuffered(
        const http::request<http::string_body>& req);
    
    /**
     * @brief Handle Buffer Stats.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> handleBufferStats(
        const http::request<http::string_body>& req);
    
    /**
     * @brief Flush selected buffers.
     * @param[in] req Borrowed JSON request optionally specifying `buffer`.
     * @return HTTP 500 on a vector flush failure, including reported partial
     * progress; otherwise HTTP 200. Previously committed batches are not rolled
     * back, and queued vector operations may already have committed.
     * @note Success is not an ANN consistency guarantee.
     */
    http::response<http::string_body> handleBufferFlush(
        const http::request<http::string_body>& req);

private:
    // Component references
    std::shared_ptr<TSStore> tsstore_;
    std::shared_ptr<VectorIndexManager> vector_index_;
    std::shared_ptr<PropertyGraphManager> graph_manager_;
    
    // AutoBuffer instances
    std::unique_ptr<TSAutoBuffer> ts_buffer_;
    std::unique_ptr<VectorAutoBuffer> vector_buffer_;
    std::unique_ptr<GraphAutoBuffer> graph_buffer_;
    
    // Helper methods
    /**
     * @brief Make Response.
     * @param[in] status Input parameter.
     * @param[in] body Input parameter.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> makeResponse(
        http::status status,
        const json& body,
        const http::request<http::string_body>& req);
    
    /**
     * @brief Make Error Response.
     * @param[in] status Input parameter.
     * @param[in] message Input parameter.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> makeErrorResponse(
        http::status status,
        const std::string& message,
        const http::request<http::string_body>& req);
};

} // namespace server
} // namespace themis
