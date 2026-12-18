/**
 * @file wire_protocol_server.hpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


// ThemisDB Wire Protocol Server
// Binary TCP protocol handler for high-performance client connections

#pragma once

#include <cstdint>
#include <chrono>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include <unordered_map>
#include <functional>
#include <mutex>
#include <boost/asio.hpp>
#include <google/protobuf/message.h>

#ifdef FAILURE
#undef FAILURE
#endif

#ifdef DELETE
#undef DELETE
#endif

#ifdef GET
#undef GET
#endif

#ifdef PUT
#undef PUT
#endif

#ifdef PING
#undef PING
#endif

#ifdef PONG
#undef PONG
#endif

#ifdef CLOSE
#undef CLOSE
#endif

#if __has_include("themis_wire_v1.pb.h")
#define THEMIS_WIRE_V1_PB_HEADER_FOUND 1
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4267)
#endif
#include "themis_wire_v1.pb.h"
#ifdef _MSC_VER
#pragma warning(pop)
#endif
#else
#define THEMIS_WIRE_V1_PB_HEADER_FOUND 0
namespace themis {
namespace wire {
namespace v1 {
class HelloRequest;
class AuthResponse;
class GetRequest;
class PutRequest;
class DeleteRequest;
class BatchGetRequest;
class BatchPutRequest;
class QueryRequest;
class CursorNextRequest;
class CursorCloseRequest;
class TransactionBeginRequest;
class TransactionCommitRequest;
class TransactionAbortRequest;
class VectorSearchRequest;
class GeoQueryRequest;
class TimeSeriesQueryRequest;
class BpmnStartProcessRequest;
class BpmnTaskCompleteRequest;
class BpmnQueryInstanceRequest;
class PingRequest;
class CloseRequest;
class GeoQueryResponse;
class TimeSeriesQueryResponse;
}
}
}
#endif

namespace themis {

// Forward declarations for injectable engine types (stub #281)
class QueryEngine;
class TSStore;
class ProcessGraphManager;
namespace index { class SpatialIndexManager; }

namespace wire {

namespace detail {
class WireSessionTransport;
struct WireTlsContext;
}

// =============================================================================
// Wire Protocol Constants
// =============================================================================

constexpr uint32_t WIRE_MAGIC = 0x544D4442;  // "TMDB" in ASCII
constexpr uint8_t WIRE_VERSION_1 = 0x01;
constexpr size_t HEADER_SIZE = 12;
constexpr size_t CHECKSUM_SIZE = 4;
constexpr size_t MAX_PAYLOAD_SIZE = 64 * 1024 * 1024;  // 64MB
constexpr size_t MAX_QUEUED_WRITE_BYTES = 4 * 1024 * 1024;

// OpCodes
enum class OpCode : uint8_t {
    OP_HELLO = 0x01,
    OP_HELLO_ACK = 0x02,
    OP_AUTH_REQUEST = 0x03,
    OP_AUTH_RESPONSE = 0x04,
    OP_AUTH_SUCCESS = 0x05,
    OP_AUTH_FAILURE = 0x06,
    
    OP_GET = 0x10,
    OP_PUT = 0x11,
    OP_DELETE = 0x12,
    OP_BATCH_GET = 0x13,
    OP_BATCH_PUT = 0x14,
    
    OP_QUERY_AQL = 0x20,
    OP_QUERY_RESULT = 0x21,
    OP_QUERY_CURSOR = 0x22,
    OP_CURSOR_NEXT = 0x23,
    OP_CURSOR_CLOSE = 0x24,
    
    OP_TRANSACTION_BEGIN = 0x30,
    OP_TRANSACTION_COMMIT = 0x31,
    OP_TRANSACTION_ABORT = 0x32,
    
    OP_VECTOR_SEARCH = 0x40,
    OP_GRAPH_TRAVERSE = 0x41,
    
    OP_GEO_QUERY = 0x50,
    OP_TIMESERIES_QUERY = 0x51,
    
    OP_BPMN_START_PROCESS = 0x60,
    OP_BPMN_TASK_COMPLETE = 0x61,
    OP_BPMN_QUERY_INSTANCE = 0x62,
    
    OP_ERROR = 0xF0,
    OP_OK = 0xF1,
    OP_PING = 0xFE,
    OP_PONG = 0xFE,
    OP_CLOSE = 0xFF
};

// Message Flags
enum class MessageFlags : uint16_t {
    NONE = 0x0000,
    SKIP_CHECKSUM = 0x0001,  // Checksum optional (TLS enabled)
    COMPRESSED = 0x0002,      // Payload is LZ4 compressed
    ENCRYPTED = 0x0004        // Payload is encrypted (ChaCha20-Poly1305)
};

// =============================================================================
// Wire Frame Header
// =============================================================================

#pragma pack(push, 1)
struct WireFrameHeader {
    uint32_t magic = 0;           // 0x544D4442 ("TMDB")
    uint8_t version;          // 0x01
    uint8_t opcode;           // Operation code
    uint16_t flags;           // Message flags
    uint32_t payload_length;  // Payload size in bytes
    
    bool is_valid() const {
        return magic == WIRE_MAGIC && version == WIRE_VERSION_1;
    }
    
    OpCode get_opcode() const {
        return static_cast<OpCode>(opcode);
    }
    
    bool has_flag(MessageFlags flag) const {
        return (flags & static_cast<uint16_t>(flag)) != 0;
    }
};
#pragma pack(pop)

static_assert(sizeof(WireFrameHeader) == HEADER_SIZE, "Header must be 12 bytes");

// =============================================================================
// Engine injection configuration (stub #281)
// Declared before WireProtocolSession so the session can reference it.
// =============================================================================

/**
 * @brief Engine references for the Protobuf wire protocol handlers.
 *
 * Passed to WireProtocolServer at construction time and forwarded to each
 * new WireProtocolSession.  All fields are optional shared_ptrs; a null
 * pointer keeps the corresponding handler returning a redirect error.
 */
struct WireEngineConfig {
    /// @brief AQL query engine (enables QUERY_AQL, CURSOR_NEXT, CURSOR_CLOSE)
    std::shared_ptr<QueryEngine> query_engine;
    /// @brief Spatial index for GEO_QUERY dispatch
    std::shared_ptr<index::SpatialIndexManager> spatial_index;
    /// @brief Time-series store for TIMESERIES_QUERY dispatch
    std::shared_ptr<TSStore> ts_store;
    /// @brief BPMN process graph manager (enables BPMN_START, BPMN_TASK_COMPLETE,
    ///        BPMN_QUERY_INSTANCE)
    std::shared_ptr<ProcessGraphManager> process_graph;
};

/**
 * @brief Provider-derived identity trusted by a wire protocol session.
 * @note Construct this only from a verified authentication provider.
 *       Username and namespace fields from a wire message are untrusted.
 */
struct WirePrincipal {
    std::string subject;
    std::string tenant_id;
    std::vector<std::string> roles;
    std::vector<std::string> scopes;
    std::string credential_id; ///< Opaque non-secret credential identity for audit.
    std::chrono::system_clock::time_point expires_at{}; ///< Zero means no fixed expiry.
};

/**
 * @brief Immutable provider-derived request identity passed to backends.
 * @note Created only after successful authentication and authorization. The
 *       embedded principal is a value copy so later reauthentication cannot
 *       mutate an in-flight callback's identity.
 */
struct WireRequestContext {
    WirePrincipal principal;
    std::string action;
    std::string resource;
    std::string session_id;
    uint64_t transport_epoch = 0; ///< Internal trust-interval consistency token.
};

/**
 * @brief Authenticate a versioned wire credential.
 * @param scheme Provider-selected scheme, for example `bearer` or `api_key`.
 * @param credential Opaque credential bytes; never log this value.
 * @return Verified principal, or `std::nullopt` for invalid, revoked, or
 *         expired credentials.
 * @throws Provider exceptions are treated as a degraded provider and denied.
 * @note Implementations must be bounded by the host. The wire server performs
 *       one authentication attempt and never retries.
 */
using WireAuthenticationFn =
    std::function<std::optional<WirePrincipal>(
        std::string_view scheme, std::string_view credential)>;

/**
 * @brief Authorize a protected wire operation.
 * @param principal Provider-derived session principal.
 * @param action Stable operation name.
 * @param resource Decoded resource identifier.
 * @return True only for an explicit allow decision.
 * @throws Policy exceptions are treated as degraded authorization and denied.
 * @note A missing callback or `NOT_APPLICABLE`-equivalent result is deny-by-default.
 */
using WireAuthorizationFn =
    std::function<bool(
        const WirePrincipal& principal,
        std::string_view action,
        std::string_view resource)>;

enum class WireTlsMode {
    TLS,
    MUTUAL_TLS
};

/**
 * @brief Listener-owned TLS configuration for a Protobuf wire server.
 *
 * @note Enabling TLS applies to every accepted connection. There is no
 *       opportunistic TLS or fallback to plaintext on negotiation failure.
 */
struct WireTlsConfig {
    WireTlsMode mode = WireTlsMode::TLS;
    std::string certificate_chain_file;
    std::string private_key_file;
    std::string client_ca_file;
    /// @brief Optional PEM CRL used to reject revoked mTLS client certificates.
    std::string client_crl_file;
    std::chrono::milliseconds handshake_timeout{10'000};
};

// =============================================================================
// Wire Protocol Session
// =============================================================================

// ---------------------------------------------------------------------------
// Injection bridge type aliases for WireProtocolSession (stub #281 replacement)
// ---------------------------------------------------------------------------

/**
 * @brief AQL query execution bridge for the Protobuf wire protocol.
 *
 * When set, QUERY_AQL messages are dispatched to this function instead of
 * returning HTTP 501.  The function receives the AQL string and the
 * authenticated session's namespace and must return a JSON-encoded result
 * string.  An exception or empty return keeps the error path.
 *
 * @param aql  AQL query string.
 * @param ns   Namespace / tenant derived from the authenticated session.
 * @return     JSON-encoded query result.
 */
using WireAqlExecFn = std::function<std::string(
    const std::string& aql, const std::string& ns)>;

/**
 * @brief Cursor next-page bridge for the Protobuf wire protocol.
 *
 * @param cursor_id  Cursor identifier from the CURSOR_NEXT request.
 * @return           JSON-encoded next page of results.
 */
using WireCursorNextFn = std::function<std::string(const std::string& cursor_id)>;

/**
 * @brief Cursor close bridge for the Protobuf wire protocol.
 *
 * @param cursor_id  Cursor identifier from the CURSOR_CLOSE request.
 * @return           true if the cursor was found and closed, false otherwise.
 */
using WireCursorCloseFn = std::function<bool(const std::string& cursor_id)>;

/**
 * @brief Geospatial query bridge for the Protobuf wire protocol.
 *
 * @param collection  Target collection name.
 * @param lat         Latitude of the search centre (WGS84, decimal degrees).
 * @param lon         Longitude of the search centre (WGS84, decimal degrees).
 * @param radius_m    Search radius in metres.
 * @param limit       Maximum number of results.
 * @return            JSON-encoded array of matching document objects.
 */
using WireGeoQueryFn = std::function<std::string(
    const std::string& collection, double lat, double lon,
    double radius_m, int limit)>;

/**
 * @brief Time-series query bridge for the Protobuf wire protocol.
 *
 * @param collection  Collection / series name.
 * @param start_ns    Start of the query range (nanoseconds since Unix epoch).
 * @param end_ns      End of the query range (nanoseconds since Unix epoch).
 * @return            JSON-encoded time-series data points.
 */
using WireTSQueryFn = std::function<std::string(
    const std::string& collection, int64_t start_ns, int64_t end_ns)>;

/**
 * @brief Graph traversal bridge for the Protobuf wire protocol.
 *
 * @param collection   Collection / edge-set name.
 * @param start_vertex Start vertex identifier.
 * @param max_depth    Maximum traversal depth (0 = unlimited).
 * @return             JSON-encoded traversal result.
 */
using WireGraphTraversalFn = std::function<std::string(
    const std::string& collection, const std::string& start_vertex, int max_depth)>;

/**
 * @brief Register the AQL execution bridge for the Protobuf wire protocol.
 *
 * Thread-safe.  Pass nullptr to clear.  Registered once at server startup.
 * @deprecated Use WireProtocolServer::setAqlQueryFn() for per-server wiring or
 *             WireProtocolSession::setQueryAqlFn() for the process-global
 *             Protobuf fallback hook.
 */
[[deprecated("Use WireProtocolServer::setAqlQueryFn() or WireProtocolSession::setQueryAqlFn() instead.")]]
void setWireAqlExecFn(WireAqlExecFn fn);

/**
 * @brief Register the cursor next-page bridge for the Protobuf wire protocol.
 * Thread-safe.  Pass nullptr to clear.
 * @deprecated Use WireProtocolServer::setCursorNextFn() instead.
 */
[[deprecated("Use WireProtocolServer::setCursorNextFn() instead.")]]
void setWireCursorNextFn(WireCursorNextFn fn);

/**
 * @brief Register the cursor close bridge for the Protobuf wire protocol.
 * Thread-safe.  Pass nullptr to clear.
 * @deprecated Use WireProtocolServer::setCursorCloseFn() instead.
 */
[[deprecated("Use WireProtocolServer::setCursorCloseFn() instead.")]]
void setWireCursorCloseFn(WireCursorCloseFn fn);

/**
 * @brief Register the geospatial query bridge for the Protobuf wire protocol.
 * Thread-safe.  Pass nullptr to clear.
 * @deprecated Use WireProtocolServer::setGeoQueryFn() for per-server wiring or
 *             WireProtocolSession::setGeoQueryFn() for the process-global
 *             Protobuf fallback hook.
 */
[[deprecated("Use WireProtocolServer::setGeoQueryFn() or WireProtocolSession::setGeoQueryFn() instead.")]]
void setWireGeoQueryFn(WireGeoQueryFn fn);

/**
 * @brief Register the time-series query bridge for the Protobuf wire protocol.
 * Thread-safe.  Pass nullptr to clear.
 * @deprecated Use WireProtocolServer::setTimeseriesQueryFn() for per-server
 *             wiring or WireProtocolSession::setTimeseriesQueryFn() for the
 *             process-global Protobuf fallback hook.
 */
[[deprecated("Use WireProtocolServer::setTimeseriesQueryFn() or WireProtocolSession::setTimeseriesQueryFn() instead.")]]
void setWireTSQueryFn(WireTSQueryFn fn);

/**
 * @brief Register the graph traversal bridge for the Protobuf wire protocol.
 * Thread-safe.  Pass nullptr to clear.
 * @deprecated Use WireProtocolServer::setGraphTraverseFn() for per-server
 *             wiring or WireProtocolSession::setGraphTraverseFn() for the
 *             process-global Protobuf fallback hook.
 */
[[deprecated("Use WireProtocolServer::setGraphTraverseFn() or WireProtocolSession::setGraphTraverseFn() instead.")]]
void setWireGraphTraversalFn(WireGraphTraversalFn fn);

/**
 * @brief Protobuf wire-protocol session with explicit degraded authentication.
 *
 * Credential authentication is supported only through the versioned envelope
 * in `AuthResponse` and only when the server explicitly declares a trusted
 * encrypted transport and installs authentication plus authorization providers.
 * Legacy username/namespace-only assertions remain rejected. Callers must never
 * treat request-supplied identity fields as proof.
 */
class WireProtocolSession : public std::enable_shared_from_this<WireProtocolSession> {
public:
    using socket_t = boost::asio::ip::tcp::socket;
    using error_code = boost::system::error_code;

    // -------------------------------------------------------------------------
    // Engine injection bridges (stub #281)
    // These function types allow the server to wire real engine backends into
    // WireProtocolSession without creating a hard compile-time dependency on the
    // engine headers.  Each function receives the relevant request fields and
    // returns a serialised JSON response string (ready to wrap in send_ok/send_error).
    // -------------------------------------------------------------------------

    /// Cursor-next executor: (cursor_id) -> JSON response string.
    using CursorNextFn = std::function<std::string(const std::string& cursor_id)>;

    /// Cursor-close executor: (cursor_id) -> JSON response string.
    using CursorCloseFn = std::function<std::string(const std::string& cursor_id)>;

    /// Context-aware AQL executor. Preferred over the legacy callback.
    using AqlQueryContextFn =
        std::function<std::vector<std::string>(
            const std::string&, const WireRequestContext&)>;
    /// Context-aware geo executor. Preferred over the legacy callback.
    using GeoQueryContextFn =
        std::function<v1::GeoQueryResponse(
            const v1::GeoQueryRequest&, const WireRequestContext&)>;
    /// Context-aware time-series executor. Preferred over the legacy callback.
    using TimeseriesQueryContextFn =
        std::function<v1::TimeSeriesQueryResponse(
            const v1::TimeSeriesQueryRequest&, const WireRequestContext&)>;
    /// Context-aware graph executor. Preferred over the legacy callback.
    using GraphTraverseContextFn =
        std::function<std::string(
            std::string_view, const WireRequestContext&)>;
    using BpmnStartContextFn =
        std::function<std::string(
            const v1::BpmnStartProcessRequest&, const WireRequestContext&)>;
    using BpmnTaskCompleteContextFn =
        std::function<std::string(
            const v1::BpmnTaskCompleteRequest&, const WireRequestContext&)>;
    using BpmnQueryContextFn =
        std::function<std::string(
            const v1::BpmnQueryInstanceRequest&, const WireRequestContext&)>;

#if !THEMIS_WIRE_V1_PB_HEADER_FOUND
    /// AQL query executor: (aql_string, db_namespace) -> JSON response string.
    using AqlQueryFn = std::function<std::string(const std::string& aql,
                                                 const std::string& ns)>;

    /// Geospatial query executor: (collection, lat, lon, radius_m, limit) -> JSON response string.
    using GeoQueryFn = std::function<std::string(const std::string& collection,
                                                 double lat, double lon,
                                                 double radius_m, int limit)>;

    /// Time-series query executor: (collection, start_ns, end_ns, aggregation) -> JSON string.
    using TimeseriesQueryFn = std::function<std::string(const std::string& collection,
                                                        int64_t start_ns,
                                                        int64_t end_ns,
                                                        const std::string& aggregation)>;

    /// Graph traversal executor: () -> JSON response string.
    using GraphTraverseFn = std::function<std::string()>;
#endif
    
    explicit WireProtocolSession(socket_t socket);
    ~WireProtocolSession();
    
    void start();
    void close(const std::string& reason = "");
    void set_disconnect_callback(std::function<void(const std::string&)> callback);

    /**
     * @brief Install the provider that verifies credentials for this session.
     * @param fn Bounded provider callback; empty denies all authentication.
     */
    void setAuthenticationFn(WireAuthenticationFn fn);

    /**
     * @brief Install the required per-operation authorization callback.
     * @param fn Policy callback; empty denies all protected operations.
     */
    void setAuthorizationFn(WireAuthorizationFn fn);

    /// @brief Set the context-aware AQL backend used by authenticated requests.
    void setAqlQueryContextFn(AqlQueryContextFn fn);
    /// @brief Set the context-aware geospatial backend.
    void setGeoQueryContextFn(GeoQueryContextFn fn);
    /// @brief Set the context-aware time-series backend.
    void setTimeseriesQueryContextFn(TimeseriesQueryContextFn fn);
    /// @brief Set the context-aware graph backend.
    void setGraphTraverseContextFn(GraphTraverseContextFn fn);
    void setBpmnStartContextFn(BpmnStartContextFn fn);
    void setBpmnTaskCompleteContextFn(BpmnTaskCompleteContextFn fn);
    void setBpmnQueryContextFn(BpmnQueryContextFn fn);

    /**
     * @brief Mark the transport as terminated by a trusted encrypted ingress.
     * @param trusted Must be true only when TLS/mTLS is established upstream and
     *        the peer cannot bypass that boundary.
     * @note The default false value rejects credential-bearing authentication.
     *       Changing an authenticated session to false immediately revokes its
     *       principal and clears cursor state; protected operations must await a
     *       new authentication attempt over trusted transport.
     */
    void setCredentialTransportTrusted(bool trusted);

    /**
     * @brief Inject engine references for stub #281.
     *
     * Called by WireProtocolServer immediately after session construction.
     * The pointer is non-owning (the WireProtocolServer's engines_ field owns
     * the WireEngineConfig).
     */
    void set_engines(const WireEngineConfig* engines) noexcept {
        engines_ = engines;
    }
    
    const std::string& session_id() const { return session_id_; }
    /// @brief True only when a protocol version has completed verified authentication.
    [[nodiscard]] bool is_authenticated() const;

    /// @brief Provider-verified principal name; empty until authentication succeeds.
    const std::string& username() const { return username_; }

    /// @brief Provider-derived principal; absent until authentication succeeds.
    std::optional<WirePrincipal> principal() const;

    // ─── Engine injection (stub #281 bridge) ─────────────────────────────
    // Static callbacks installed at startup to wire Protobuf session handlers
    // to real engine implementations. Missing callbacks return 503 after the
    // mandatory authentication and authorization checks.
#if THEMIS_WIRE_V1_PB_HEADER_FOUND
    /// AQL query executor.
    /// @param aql  The AQL query string.
    /// @return     A vector of serialised entity byte-strings (one per row).
    ///             May be empty for non-SELECT queries.  Throws on engine error.
    using AqlQueryFn =
        std::function<std::vector<std::string>(const std::string& aql)>;

    /// Geospatial query executor.
    /// @param req  Parsed GeoQueryRequest proto.
    /// @return     Fully populated GeoQueryResponse proto.  Throws on error.
    using GeoQueryFn =
        std::function<v1::GeoQueryResponse(const v1::GeoQueryRequest& req)>;

    /// Time-series query executor.
    /// @param req  Parsed TimeSeriesQueryRequest proto.
    /// @return     Fully populated TimeSeriesQueryResponse proto.  Throws on error.
    using TimeseriesQueryFn =
        std::function<v1::TimeSeriesQueryResponse(
            const v1::TimeSeriesQueryRequest& req)>;

    /// Graph traversal executor (injection bridge for stub #281).
    ///
    /// Called with the raw protobuf payload bytes of the client's OP_GRAPH_TRAVERSE
    /// frame.  The callback is responsible for parsing the payload as whatever
    /// schema the client negotiated (e.g. a JSON-encoded traversal request serialised
    /// into the payload field) and returning the pre-serialised response bytes.
    ///
    /// @param raw_payload  Raw bytes from the GRAPH_TRAVERSE wire frame payload.
    /// @return             Pre-serialised response bytes that will be framed and sent
    ///                     back to the client verbatim.  Throws on traversal error.
    using GraphTraverseFn =
        std::function<std::string(std::string_view raw_payload)>;

    /**
     * @brief Install the AQL executor callback (thread-safe, process-global).
     *
     * Must be called before the first client connection executes a QUERY_AQL
     * request.  The callback is invoked from session handler threads; it must
     * be thread-safe.
     */
    static void setQueryAqlFn(AqlQueryFn fn);

    /**
     * @brief Install the geospatial executor callback (thread-safe, process-global).
     */
    static void setGeoQueryFn(GeoQueryFn fn);

    /**
     * @brief Install the time-series executor callback (thread-safe, process-global).
     */
    static void setTimeseriesQueryFn(TimeseriesQueryFn fn);

    /**
     * @brief Install the graph-traversal executor callback (thread-safe, process-global).
     *
     * Resolves stub #281: after this call, OP_GRAPH_TRAVERSE frames are dispatched to
     * the injected callback instead of returning HTTP 501.  The callback receives the
     * raw payload bytes and must return serialised response bytes.
     */
    static void setGraphTraverseFn(GraphTraverseFn fn);
#endif  // THEMIS_WIRE_V1_PB_HEADER_FOUND
    
private:
    friend class WireProtocolServer;

    WireProtocolSession(
        socket_t socket,
        std::shared_ptr<detail::WireTlsContext> tls_context,
        std::chrono::milliseconds handshake_timeout);

    // Async read/write operations
    void async_read_header();
    void async_read_payload(const WireFrameHeader& header);
    void async_write_response(OpCode opcode, const google::protobuf::Message& message);
    
    // Message handlers
    void handle_hello(const v1::HelloRequest& req);
    void handle_auth_response(const v1::AuthResponse& req);
    void handle_get(const v1::GetRequest& req);
    void handle_put(const v1::PutRequest& req);
    void handle_delete(const v1::DeleteRequest& req);
    void handle_batch_get(const v1::BatchGetRequest& req);
    void handle_batch_put(const v1::BatchPutRequest& req);
    void handle_query_aql(const v1::QueryRequest& req);
    void handle_cursor_next(const v1::CursorNextRequest& req);
    void handle_cursor_close(const v1::CursorCloseRequest& req);
    void handle_transaction_begin(const v1::TransactionBeginRequest& req);
    void handle_transaction_commit(const v1::TransactionCommitRequest& req);
    void handle_transaction_abort(const v1::TransactionAbortRequest& req);
    void handle_vector_search(const v1::VectorSearchRequest& req);
    void handle_graph_traverse(std::string_view raw_payload);
    void handle_geo_query(const v1::GeoQueryRequest& req);
    void handle_timeseries_query(const v1::TimeSeriesQueryRequest& req);
    void handle_bpmn_start(const v1::BpmnStartProcessRequest& req);
    void handle_bpmn_task_complete(const v1::BpmnTaskCompleteRequest& req);
    void handle_bpmn_query_instance(const v1::BpmnQueryInstanceRequest& req);
    void handle_ping(const v1::PingRequest& req);
    void handle_close(const v1::CloseRequest& req);
    
    // Utility methods
    std::optional<WireRequestContext> authorizeRequest(
        std::string_view action, std::string_view resource);
    [[nodiscard]] bool isRequestContextCurrent(
        const WireRequestContext& context) const;
    void async_write_bytes(std::vector<uint8_t> bytes);
    void async_write_next_locked();
    void send_error(uint32_t error_code, const std::string& message);
    void send_ok(const std::string& message = "");
    uint32_t compute_checksum(const WireFrameHeader& header, const std::vector<uint8_t>& payload);
    bool verify_checksum(const WireFrameHeader& header, const std::vector<uint8_t>& payload, uint32_t checksum);
    
    std::vector<uint8_t> decompress_lz4(const std::vector<uint8_t>& compressed);
    std::vector<uint8_t> compress_lz4(const std::vector<uint8_t>& data);
    
    socket_t socket_;
    std::string session_id_;
    bool authenticated_;
    std::string username_;
    std::string namespace_;
    std::optional<WirePrincipal> principal_;
    WireAuthenticationFn authentication_fn_;
    WireAuthorizationFn authorization_fn_;
    bool credential_transport_trusted_ = false;
    uint64_t credential_transport_epoch_ = 0;
    bool secure_aql_only_ = false;
    
    std::vector<uint8_t> read_buffer_;
    std::function<void(const std::string&)> disconnect_callback_;
    bool disconnect_notified_;
    mutable std::mutex session_mutex_;
    std::deque<std::shared_ptr<std::vector<uint8_t>>> write_queue_;
    size_t queued_write_bytes_ = 0;
    bool write_in_progress_ = false;
    const WireEngineConfig* engines_ = nullptr;

    // Engine injection bridges stored per-session (stub #281)
    AqlQueryFn        aql_query_fn_;
    CursorNextFn      cursor_next_fn_;
    CursorCloseFn     cursor_close_fn_;
    GeoQueryFn        geo_query_fn_;
    TimeseriesQueryFn timeseries_query_fn_;
    GraphTraverseFn   graph_traverse_fn_;
    AqlQueryContextFn aql_query_context_fn_;
    GeoQueryContextFn geo_query_context_fn_;
    TimeseriesQueryContextFn timeseries_query_context_fn_;
    GraphTraverseContextFn graph_traverse_context_fn_;
    BpmnStartContextFn bpmn_start_context_fn_;
    BpmnTaskCompleteContextFn bpmn_task_complete_context_fn_;
    BpmnQueryContextFn bpmn_query_context_fn_;
    
    // Statistics
    uint64_t messages_received_;
    uint64_t messages_sent_;
    uint64_t bytes_received_;
    uint64_t bytes_sent_;

#if THEMIS_WIRE_V1_PB_HEADER_FOUND
    // Per-session AQL cursor state for paginated query results.
    struct CursorEntry {
        std::vector<std::string> results; ///< Serialised entity payloads.
        std::size_t offset = 0;           ///< Next unread result index.
        int64_t     expires_ms = 0;       ///< Expiry (epoch ms).
        std::string owner_subject;       ///< Provider-verified cursor owner.
        std::string owner_tenant;        ///< Provider-verified tenant owner.
        std::string owner_credential_id; ///< Credential binding at creation.
    };
    mutable std::mutex cursors_mutex_;
    uint64_t cursor_sequence_ = 0;
    std::unordered_map<std::string, CursorEntry> cursors_;
#endif
};

// =============================================================================
// Wire Protocol Server
// =============================================================================

/** @brief Wire Protocol Server. */
class WireProtocolServer {
public:
    using acceptor_t = boost::asio::ip::tcp::acceptor;
    using endpoint_t = boost::asio::ip::tcp::endpoint;

    /// @brief Minimal constructor (no engine injection; all advanced handlers return redirect errors).
    WireProtocolServer(boost::asio::io_context& io_context, uint16_t port);
    /**
     * @brief Construct a listener on an explicit IPv4 or IPv6 endpoint.
     * @param io_context Boost.Asio I/O context for async network operations.
     * @param endpoint Requested bind address and port; port zero selects an
     *        available ephemeral port.
     * @note Binding occurs during construction, so invalid or occupied
     *       endpoints throw a `boost::system::system_error`.
     */
    WireProtocolServer(boost::asio::io_context& io_context,
                       endpoint_t endpoint);

    /**
     * @brief Engine-injected constructor.
     *
     * @param io_context Boost.Asio I/O context for async network operations.
     * @param port        TCP port to listen on.
     * @param engines     Engine references to wire into session handlers.
     */
    WireProtocolServer(boost::asio::io_context& io_context, uint16_t port,
                       WireEngineConfig engines);
    /** @brief Engine-injected constructor for an explicit listener endpoint. */
    WireProtocolServer(boost::asio::io_context& io_context,
                       endpoint_t endpoint,
                       WireEngineConfig engines);

    ~WireProtocolServer();
    
    void start();
    /**
     * @brief Start the bounded secure AQL listener contract.
     * @param diagnostic Output describing the first missing prerequisite.
     * @return True after listener acceptance starts; false without mutating
     *         listener state when listener TLS, providers, or the AQL adapter is missing.
     * @note The secure AQL backend is invoked only with a provider-derived
     *       principal after effective TLS and exact action/resource authorization.
     *       Other domain operations are not admitted by this bounded contract.
     */
    [[nodiscard]] bool startSecure(std::string& diagnostic);
    void stop();
    
    // Statistics
    size_t active_sessions() const;
    uint64_t total_connections() const;
    uint64_t total_messages() const;
    /** @brief Bound listener port; zero only before a port is available. */
    [[nodiscard]] uint16_t bound_port() const;

    // -------------------------------------------------------------------------
    // Engine injection bridges (stub #281)
    // Set engine backends before calling start().  Each fn is thread-safely
    // copied into newly accepted WireProtocolSession objects.
    // -------------------------------------------------------------------------

    /** @brief Inject AQL query executor into all new sessions. */
    void setAqlQueryFn(WireProtocolSession::AqlQueryFn fn);
    /** @brief Inject cursor-next executor into all new sessions. */
    void setCursorNextFn(WireProtocolSession::CursorNextFn fn);
    /** @brief Inject cursor-close executor into all new sessions. */
    void setCursorCloseFn(WireProtocolSession::CursorCloseFn fn);
    /** @brief Inject geospatial query executor into all new sessions. */
    void setGeoQueryFn(WireProtocolSession::GeoQueryFn fn);
    /** @brief Inject time-series query executor into all new sessions. */
    void setTimeseriesQueryFn(WireProtocolSession::TimeseriesQueryFn fn);
    /** @brief Inject graph traversal executor into all new sessions. */
    void setGraphTraverseFn(WireProtocolSession::GraphTraverseFn fn);
    void setAqlQueryContextFn(WireProtocolSession::AqlQueryContextFn fn);
    void setGeoQueryContextFn(WireProtocolSession::GeoQueryContextFn fn);
    void setTimeseriesQueryContextFn(
        WireProtocolSession::TimeseriesQueryContextFn fn);
    void setGraphTraverseContextFn(
        WireProtocolSession::GraphTraverseContextFn fn);
    void setBpmnStartContextFn(
        WireProtocolSession::BpmnStartContextFn fn);
    void setBpmnTaskCompleteContextFn(
        WireProtocolSession::BpmnTaskCompleteContextFn fn);
    void setBpmnQueryContextFn(
        WireProtocolSession::BpmnQueryContextFn fn);
    /** @brief Configure the fail-closed credential provider for new sessions. */
    void setAuthenticationFn(WireAuthenticationFn fn);
    /** @brief Configure the required authorization provider for new sessions. */
    void setAuthorizationFn(WireAuthorizationFn fn);
    /** @brief Declare trusted encrypted transport for newly accepted sessions. */
    void setCredentialTransportTrusted(bool trusted);
    /**
     * @brief Enable listener-owned TLS for all accepted connections.
     * @param config Certificate, client-verification, and handshake-timeout
     *        settings. All TLS/mTLS failures terminate the connection.
     * @throws std::invalid_argument for incomplete or contradictory settings.
     * @throws std::runtime_error when certificate material cannot be loaded.
     * @note Must be called before start(); there is no plaintext downgrade.
     */
    void enableTls(const WireTlsConfig& config);
    /**
     * @brief Atomically replace TLS material for subsequently accepted sessions.
     * @param config Complete replacement TLS configuration.
     * @throws std::invalid_argument for incomplete or contradictory settings.
     * @throws std::logic_error when listener-owned TLS was not enabled.
     * @throws std::runtime_error when replacement certificate material is invalid.
     * @note Existing sessions retain their negotiated transport. Validation
     *       completes before replacement, so a failed reload leaves the
     *       current listener context unchanged.
     */
    void reloadTls(const WireTlsConfig& config);
    
private:
    void async_accept();
    void handle_accept(std::shared_ptr<WireProtocolSession> session, const boost::system::error_code& error);
    void bindSessionCallbacksLocked(WireProtocolSession& session) const;
    
    boost::asio::io_context& io_context_;
    acceptor_t acceptor_;
    std::unordered_map<std::string, std::shared_ptr<WireProtocolSession>> sessions_;
    mutable std::mutex state_mutex_;
    
    uint16_t port_;
    uint64_t total_connections_;
    uint64_t total_messages_;
    bool running_;
    WireEngineConfig engines_{};

    // Engine fn storage — guarded by state_mutex_ (same lock used for sessions_)
    WireProtocolSession::AqlQueryFn        aql_query_fn_;
    WireProtocolSession::CursorNextFn      cursor_next_fn_;
    WireProtocolSession::CursorCloseFn     cursor_close_fn_;
    WireProtocolSession::GeoQueryFn        geo_query_fn_;
    WireProtocolSession::TimeseriesQueryFn timeseries_query_fn_;
    WireProtocolSession::GraphTraverseFn   graph_traverse_fn_;
    WireProtocolSession::AqlQueryContextFn aql_query_context_fn_;
    WireProtocolSession::GeoQueryContextFn geo_query_context_fn_;
    WireProtocolSession::TimeseriesQueryContextFn timeseries_query_context_fn_;
    WireProtocolSession::GraphTraverseContextFn graph_traverse_context_fn_;
    WireProtocolSession::BpmnStartContextFn bpmn_start_context_fn_;
    WireProtocolSession::BpmnTaskCompleteContextFn bpmn_task_complete_context_fn_;
    WireProtocolSession::BpmnQueryContextFn bpmn_query_context_fn_;
    WireAuthenticationFn authentication_fn_;
    WireAuthorizationFn authorization_fn_;
    bool credential_transport_trusted_ = false;
    bool secure_aql_only_ = false;
};

// =============================================================================
// Message Dispatcher
// =============================================================================

/** @brief Message Dispatcher. */
class MessageDispatcher {
public:
    using handler_fn = std::function<void(WireProtocolSession&, const std::vector<uint8_t>&)>;
    
    void register_handler(OpCode opcode, handler_fn handler);
    void dispatch(WireProtocolSession& session, OpCode opcode, const std::vector<uint8_t>& payload);
    
private:
    std::unordered_map<OpCode, handler_fn> handlers_;
};

} // namespace wire
} // namespace themis
