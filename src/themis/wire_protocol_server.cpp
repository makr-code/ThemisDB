/**
 * @file wire_protocol_server.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.15
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


// ThemisDB Wire Protocol Server – themis::wire module implementation
//
// Implements WireProtocolSession, WireProtocolServer, and MessageDispatcher
// as declared in include/themis/network/wire_protocol_server.hpp.
//
// Phase-3 deliverable for the Themis Core Framework module (ROADMAP item:
// "wire_protocol_server.cpp – move wire protocol implementation from
// src/server/"). Classes live in namespace themis::wire and are compiled into
// themis_core alongside the existing src/network/wire_protocol_server.cpp
// 
// ✓ SECURITY FIX #6: Legacy Path Governance Marker
// Legacy Compatibility Path: v1.7.0 Wire Protocol Migration
// Purpose: Dual-namespace support during v1.7.0 consolidation
// Activation: When both themis::network and themis::wire namespaces are in use
// Behavior Delta: Same implementation compiled into both namespaces
// Approver: @makr-code (PR #3696)
// Removal Target: v1.8.0 – Once all callers migrated to themis::wire namespace
// 
// (themis::network namespace) for backward compatibility during the v1.7.0

#include "themis/network/wire_protocol_server.hpp"
#include "network/wire_bootstrap_validation.h"
#include "query/aql_runner.h"
#include "index/spatial_index.h"
#include "timeseries/tsstore.h"
#include "index/process_graph.h"

#include <chrono>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <functional>
#include <iostream>
#include <limits>
#include <memory>
#include <mutex>
#include <sstream>
#include <stdexcept>

#include <boost/asio.hpp>
#include <boost/asio/ssl.hpp>
#include <nlohmann/json.hpp>
#include <openssl/bio.h>
#include <openssl/pem.h>
#include <openssl/ssl.h>
#include <openssl/x509_vfy.h>
#include <spdlog/spdlog.h>

#ifdef _WIN32
#  include <winsock2.h>
#else
#  include <arpa/inet.h>
#endif

namespace themis {
namespace wire {

namespace net = boost::asio;
namespace ssl = net::ssl;
using json       = nlohmann::json;
using tcp        = net::ip::tcp;
using error_code = boost::system::error_code;

namespace detail {

struct WireTlsContext {
    explicit WireTlsContext(const WireTlsConfig& config)
        : context(ssl::context::tlsv12_server) {
        context.set_options(
            ssl::context::default_workarounds |
            ssl::context::no_sslv2 |
            ssl::context::no_sslv3 |
            ssl::context::no_tlsv1 |
            ssl::context::no_tlsv1_1 |
            ssl::context::no_compression |
            ssl::context::single_dh_use);
        if (SSL_CTX_set_min_proto_version(
                context.native_handle(), TLS1_2_VERSION) != 1) {
            throw std::runtime_error("failed to enforce TLS 1.2 minimum");
        }
        context.use_certificate_chain_file(config.certificate_chain_file);
        context.use_private_key_file(
            config.private_key_file, ssl::context::pem);
        if (SSL_CTX_check_private_key(context.native_handle()) != 1) {
            throw std::runtime_error(
                "TLS private key does not match the configured certificate");
        }
        if (config.mode == WireTlsMode::MUTUAL_TLS) {
            context.load_verify_file(config.client_ca_file);
            if (!config.client_crl_file.empty()) {
                auto* store = SSL_CTX_get_cert_store(context.native_handle());
                using BioPtr = std::unique_ptr<BIO, decltype(&BIO_free)>;
                BioPtr crl_bio(
                    BIO_new_file(config.client_crl_file.c_str(), "r"),
                    BIO_free);
                if (store == nullptr || !crl_bio) {
                    throw std::runtime_error(
                        "failed to load configured client certificate CRL");
                }
                BioPtr ca_bio(
                    BIO_new_file(config.client_ca_file.c_str(), "r"),
                    BIO_free);
                if (!ca_bio) {
                    throw std::runtime_error(
                        "failed to read client certificate CA for CRL validation");
                }
                std::vector<std::unique_ptr<X509, decltype(&X509_free)>>
                    ca_certificates;
                while (auto* raw_ca =
                           PEM_read_bio_X509(
                               ca_bio.get(), nullptr, nullptr, nullptr)) {
                    ca_certificates.emplace_back(raw_ca, X509_free);
                }
                if (ca_certificates.empty()) {
                    throw std::runtime_error(
                        "client CA contains no PEM certificates for CRL validation");
                }
                std::size_t crl_count = 0;
                auto now = std::time(nullptr);
                while (auto* raw_crl =
                           PEM_read_bio_X509_CRL(
                               crl_bio.get(), nullptr, nullptr, nullptr)) {
                    std::unique_ptr<X509_CRL, decltype(&X509_CRL_free)>
                        crl(raw_crl, X509_CRL_free);
                    bool issuer_verified = false;
                    for (const auto& ca : ca_certificates) {
                        if (X509_NAME_cmp(
                                X509_CRL_get_issuer(crl.get()),
                                X509_get_subject_name(ca.get())) == 0 &&
                            X509_CRL_verify(
                                crl.get(), X509_get0_pubkey(ca.get())) == 1) {
                            issuer_verified = true;
                            break;
                        }
                    }
                    if (!issuer_verified) {
                        throw std::runtime_error(
                            "configured client CRL issuer or signature is invalid");
                    }
                    const auto* last_update =
                        X509_CRL_get0_lastUpdate(crl.get());
                    const auto* next_update =
                        X509_CRL_get0_nextUpdate(crl.get());
                    if (last_update == nullptr || next_update == nullptr ||
                        ASN1_TIME_check(last_update) != 1 ||
                        ASN1_TIME_check(next_update) != 1 ||
                        X509_cmp_time(last_update, &now) > 0 ||
                        X509_cmp_time(next_update, &now) < 0) {
                        throw std::runtime_error(
                            "configured client CRL is outside its validity window");
                    }
                    if (X509_STORE_add_crl(store, crl.get()) != 1) {
                        throw std::runtime_error(
                            "failed to register configured client certificate CRL");
                    }
                    ++crl_count;
                }
                if (crl_count == 0) {
                    throw std::runtime_error(
                        "client certificate CRL contains no PEM CRLs");
                }
                if (X509_STORE_set_flags(
                        store,
                        X509_V_FLAG_CRL_CHECK |
                            X509_V_FLAG_CRL_CHECK_ALL) != 1) {
                    throw std::runtime_error(
                        "failed to enforce client certificate CRL checks");
                }
            }
            context.set_verify_mode(
                ssl::verify_peer | ssl::verify_fail_if_no_peer_cert);
        } else {
            context.set_verify_mode(ssl::verify_none);
        }
    }

    ssl::context context;
};

class WireSessionTransport
    : public std::enable_shared_from_this<WireSessionTransport> {
public:
    using completion_t =
        std::function<void(const error_code&, std::size_t)>;
    using handshake_completion_t =
        std::function<void(const error_code&)>;

    virtual ~WireSessionTransport() = default;

    [[nodiscard]] virtual bool is_tls() const noexcept = 0;
    [[nodiscard]] virtual const tcp::socket& socket() const = 0;
    virtual void async_read(net::mutable_buffer buffer,
                            completion_t completion) = 0;
    virtual void async_write(net::const_buffer buffer,
                             completion_t completion) = 0;
    virtual void async_server_handshake(
        std::chrono::milliseconds timeout,
        handshake_completion_t completion) = 0;
    virtual void close() noexcept = 0;
};

class PlainWireSessionTransport final : public WireSessionTransport {
public:
    explicit PlainWireSessionTransport(tcp::socket socket)
        : socket_(std::move(socket)) {}

    [[nodiscard]] bool is_tls() const noexcept override { return false; }
    [[nodiscard]] const tcp::socket& socket() const override { return socket_; }

    void async_read(net::mutable_buffer buffer,
                    completion_t completion) override {
        net::async_read(socket_, buffer, std::move(completion));
    }

    void async_write(net::const_buffer buffer,
                     completion_t completion) override {
        net::async_write(socket_, buffer, std::move(completion));
    }

    void async_server_handshake(
        std::chrono::milliseconds,
        handshake_completion_t completion) override {
        completion({});
    }

    void close() noexcept override {
        error_code ec;
        socket_.cancel(ec);
        if (socket_.is_open()) {
            socket_.shutdown(tcp::socket::shutdown_both, ec);
            socket_.close(ec);
        }
    }

private:
    tcp::socket socket_;
};

class TlsWireSessionTransport final : public WireSessionTransport {
public:
    TlsWireSessionTransport(
        tcp::socket socket,
        std::shared_ptr<WireTlsContext> tls_context,
        std::chrono::milliseconds handshake_timeout)
        : tls_context_(std::move(tls_context))
        , stream_(std::move(socket), tls_context_->context)
        , handshake_timer_(stream_.get_executor())
        , handshake_timeout_(handshake_timeout) {}

    [[nodiscard]] bool is_tls() const noexcept override { return true; }
    [[nodiscard]] const tcp::socket& socket() const override {
        return stream_.next_layer();
    }

    void async_read(net::mutable_buffer buffer,
                    completion_t completion) override {
        net::async_read(stream_, buffer, std::move(completion));
    }

    void async_write(net::const_buffer buffer,
                     completion_t completion) override {
        net::async_write(stream_, buffer, std::move(completion));
    }

    void async_server_handshake(
        std::chrono::milliseconds,
        handshake_completion_t completion) override {
        struct HandshakeState {
            std::once_flag once;
            handshake_completion_t completion;
        };
        auto state = std::make_shared<HandshakeState>();
        state->completion = std::move(completion);
        auto self = shared_from_this();

        handshake_timer_.expires_after(handshake_timeout_);
        handshake_timer_.async_wait(
            [this, self, state](const error_code& ec) {
                if (ec) {
                    return;
                }
                error_code cancel_ec;
                stream_.lowest_layer().cancel(cancel_ec);
                std::call_once(state->once, [&] {
                    state->completion(
                        net::error::make_error_code(net::error::timed_out));
                });
            });
        stream_.async_handshake(
            ssl::stream_base::server,
            [self, state, this](const error_code& ec) {
                try {
                    handshake_timer_.cancel();
                } catch (const boost::system::system_error& error) {
                    spdlog::warn(
                        "Failed to cancel wire TLS handshake timer: {}",
                        error.what());
                }
                std::call_once(state->once, [&] {
                    state->completion(ec);
                });
            });
    }

    void close() noexcept override {
        error_code ec;
        try {
            handshake_timer_.cancel();
        } catch (const boost::system::system_error& error) {
            spdlog::warn(
                "Failed to cancel wire TLS handshake timer during close: {}",
                error.what());
        }
        stream_.lowest_layer().cancel(ec);
        if (stream_.lowest_layer().is_open()) {
            stream_.lowest_layer().shutdown(
                tcp::socket::shutdown_both, ec);
            stream_.lowest_layer().close(ec);
        }
    }

private:
    std::shared_ptr<WireTlsContext> tls_context_;
    ssl::stream<tcp::socket> stream_;
    net::steady_timer handshake_timer_;
    std::chrono::milliseconds handshake_timeout_;
};

struct WireServerTlsState {
    std::shared_ptr<WireTlsContext> context;
    std::chrono::milliseconds handshake_timeout;
};

std::mutex g_wire_tls_mutex;
std::unordered_map<const WireProtocolSession*,
                   std::shared_ptr<WireSessionTransport>>
    g_session_transports;
std::unordered_map<const WireProtocolServer*, WireServerTlsState>
    g_server_tls_states;

void registerSessionTransport(
    const WireProtocolSession* session,
    std::shared_ptr<WireSessionTransport> transport) {
    std::lock_guard<std::mutex> lock(g_wire_tls_mutex);
    g_session_transports[session] = std::move(transport);
}

std::shared_ptr<WireSessionTransport> sessionTransport(
    const WireProtocolSession* session) {
    std::lock_guard<std::mutex> lock(g_wire_tls_mutex);
    const auto it = g_session_transports.find(session);
    return it == g_session_transports.end()
        ? std::shared_ptr<WireSessionTransport>{}
        : it->second;
}

void eraseSessionTransport(const WireProtocolSession* session) {
    std::lock_guard<std::mutex> lock(g_wire_tls_mutex);
    g_session_transports.erase(session);
}

std::optional<WireServerTlsState> serverTlsState(
    const WireProtocolServer* server) {
    std::lock_guard<std::mutex> lock(g_wire_tls_mutex);
    const auto it = g_server_tls_states.find(server);
    if (it == g_server_tls_states.end()) {
        return std::nullopt;
    }
    return it->second;
}

void eraseServerTlsState(const WireProtocolServer* server) {
    std::lock_guard<std::mutex> lock(g_wire_tls_mutex);
    g_server_tls_states.erase(server);
}

} // namespace detail

// ============================================================================
// MessageDispatcher
// ============================================================================

// ---------------------------------------------------------------------------
// Injection bridge globals for WireProtocolSession (stub #281 replacement)
// ---------------------------------------------------------------------------
namespace {
std::mutex           g_wire_bridge_mutex;
WireAqlExecFn        g_wire_aql_exec_fn;
WireCursorNextFn     g_wire_cursor_next_fn;
WireCursorCloseFn    g_wire_cursor_close_fn;
WireGeoQueryFn       g_wire_geo_query_fn;
WireTSQueryFn        g_wire_ts_query_fn;
WireGraphTraversalFn g_wire_graph_traversal_fn;
} // namespace

/**
 * @brief Set Wire Aql Exec Fn.
 * @param[in] fn Input parameter.
 * @details Calls: lock(), std::move().
 */
void setWireAqlExecFn(WireAqlExecFn fn) {
    std::lock_guard<std::mutex> lock(g_wire_bridge_mutex);
    g_wire_aql_exec_fn = std::move(fn);
}
/**
 * @brief Set Wire Cursor Next Fn.
 * @param[in] fn Input parameter.
 * @details Calls: lock(), std::move().
 */
void setWireCursorNextFn(WireCursorNextFn fn) {
    std::lock_guard<std::mutex> lock(g_wire_bridge_mutex);
    g_wire_cursor_next_fn = std::move(fn);
}
/**
 * @brief Set Wire Cursor Close Fn.
 * @param[in] fn Input parameter.
 * @details Calls: lock(), std::move().
 */
void setWireCursorCloseFn(WireCursorCloseFn fn) {
    std::lock_guard<std::mutex> lock(g_wire_bridge_mutex);
    g_wire_cursor_close_fn = std::move(fn);
}
/**
 * @brief Set Wire Geo Query Fn.
 * @param[in] fn Input parameter.
 * @details Calls: lock(), std::move().
 */
void setWireGeoQueryFn(WireGeoQueryFn fn) {
    std::lock_guard<std::mutex> lock(g_wire_bridge_mutex);
    g_wire_geo_query_fn = std::move(fn);
}
/**
 * @brief Set Wire TSQuery Fn.
 * @param[in] fn Input parameter.
 * @details Calls: lock(), std::move().
 */
void setWireTSQueryFn(WireTSQueryFn fn) {
    std::lock_guard<std::mutex> lock(g_wire_bridge_mutex);
    g_wire_ts_query_fn = std::move(fn);
}
/**
 * @brief Set Wire Graph Traversal Fn.
 * @param[in] fn Input parameter.
 * @details Calls: lock(), std::move().
 */
void setWireGraphTraversalFn(WireGraphTraversalFn fn) {
    std::lock_guard<std::mutex> lock(g_wire_bridge_mutex);
    g_wire_graph_traversal_fn = std::move(fn);
}

/**
 * @brief Register handler.
 * @param[in] opcode Input parameter.
 * @param[in] handler Input parameter.
 * @details Calls: std::move().
 */
void MessageDispatcher::register_handler(OpCode opcode, handler_fn handler) {
    handlers_[opcode] = std::move(handler);
}

/**
 * @brief Dispatch.
 * @param[in,out] session Input/output parameter.
 * @param[in] opcode Input parameter.
 * @param[in] payload Input parameter.
 * @details Calls: find(), end(), second().
 */
void MessageDispatcher::dispatch(WireProtocolSession&        session,
                                 OpCode                      opcode,
                                 const std::vector<uint8_t>& payload) {
    auto it = handlers_.find(opcode);
    if (it != handlers_.end()) {
        it->second(session, payload);
    } else {
        std::cerr << "[WireV1] No handler for opcode 0x"
                  << std::hex << static_cast<unsigned>(opcode) << std::dec
                  << '\n';
    }
}

// ============================================================================
// Internal helpers (anonymous namespace)
// ============================================================================

namespace {

// CRC32 (ISO-HDLC) look-up table.
static const uint32_t kCrc32Table[256] = {
    0x00000000u, 0x77073096u, 0xEE0E612Cu, 0x990951BAu,
    0x076DC419u, 0x706AF48Fu, 0xE963A535u, 0x9E6495A3u,
    0x0EDB8832u, 0x79DCB8A4u, 0xE0D5E91Eu, 0x97D2D988u,
    0x09B64C2Bu, 0x7EB17CBDu, 0xE7B82D07u, 0x90BF1D91u,
    0x1DB71064u, 0x6AB020F2u, 0xF3B97148u, 0x84BE41DEu,
    0x1ADAD47Du, 0x6DDDE4EBu, 0xF4D4B551u, 0x83D385C7u,
    0x136C9856u, 0x646BA8C0u, 0xFD62F97Au, 0x8A65C9ECu,
    0x14015C4Fu, 0x63066CD9u, 0xFA0F3D63u, 0x8D080DF5u,
    0x3B6E20C8u, 0x4C69105Eu, 0xD56041E4u, 0xA2677172u,
    0x3C03E4D1u, 0x4B04D447u, 0xD20D85FDu, 0xA50AB56Bu,
    0x35B5A8FAu, 0x42B2986Cu, 0xDBBBC9D6u, 0xACBCF940u,
    0x32D86CE3u, 0x45DF5C75u, 0xDCD60DCFu, 0xABD13D59u,
    0x26D930ACu, 0x51DE003Au, 0xC8D75180u, 0xBFD06116u,
    0x21B4F4B5u, 0x56B3C423u, 0xCFBA9599u, 0xB8BDA50Fu,
    0x2802B89Eu, 0x5F058808u, 0xC60CD9B2u, 0xB10BE924u,
    0x2F6F7C87u, 0x58684C11u, 0xC1611DABu, 0xB6662D3Du,
    0x76DC4190u, 0x01DB7106u, 0x98D220BCu, 0xEFD5102Au,
    0x71B18589u, 0x06B6B51Fu, 0x9FBFE4A5u, 0xE8B8D433u,
    0x7807C9A2u, 0x0F00F934u, 0x9609A88Eu, 0xE10E9818u,
    0x7F6A0DBBu, 0x086D3D2Du, 0x91646C97u, 0xE6635C01u,
    0x6B6B51F4u, 0x1C6C6162u, 0x856530D8u, 0xF262004Eu,
    0x6C0695EDu, 0x1B01A57Bu, 0x8208F4C1u, 0xF50FC457u,
    0x65B0D9C6u, 0x12B7E950u, 0x8BBEB8EAu, 0xFCB9887Cu,
    0x62DD1DDFu, 0x15DA2D49u, 0x8CD37CF3u, 0xFBD44C65u,
    0x4DB26158u, 0x3AB551CEu, 0xA3BC0074u, 0xD4BB30E2u,
    0x4ADFA541u, 0x3DD895D7u, 0xA4D1C46Du, 0xD3D6F4FBu,
    0x4369E96Au, 0x346ED9FCu, 0xAD678846u, 0xDA60B8D0u,
    0x44042D73u, 0x33031DE5u, 0xAA0A4C5Fu, 0xDD0D7CC9u,
    0x5005713Cu, 0x270241AAu, 0xBE0B1010u, 0xC90C2086u,
    0x5768B525u, 0x206F85B3u, 0xB966D409u, 0xCE61E49Fu,
    0x5EDEF90Eu, 0x29D9C998u, 0xB0D09822u, 0xC7D7A8B4u,
    0x59B33D17u, 0x2EB40D81u, 0xB7BD5C3Bu, 0xC0BA6CADu,
    0xEDB88320u, 0x9ABFB3B6u, 0x03B6E20Cu, 0x74B1D29Au,
    0xEAD54739u, 0x9DD277AFu, 0x04DB2615u, 0x73DC1683u,
    0xE3630B12u, 0x94643B84u, 0x0D6D6A3Eu, 0x7A6A5AA8u,
    0xE40ECF0Bu, 0x9309FF9Du, 0x0A00AE27u, 0x7D079EB1u,
    0xF00F9344u, 0x8708A3D2u, 0x1E01F268u, 0x6906C2FEu,
    0xF762575Du, 0x806567CBu, 0x196C3671u, 0x6E6B06E7u,
    0xFED41B76u, 0x89D32BE0u, 0x10DA7A5Au, 0x67DD4ACCu,
    0xF9B9DF6Fu, 0x8EBEEFF9u, 0x17B7BE43u, 0x60B08ED5u,
    0xD6D6A3E8u, 0xA1D1937Eu, 0x38D8C2C4u, 0x4FDFF252u,
    0xD1BB67F1u, 0xA6BC5767u, 0x3FB506DDu, 0x48B2364Bu,
    0xD80D2BDAu, 0xAF0A1B4Cu, 0x36034AF6u, 0x41047A60u,
    0xDF60EFC3u, 0xA867DF55u, 0x316E8EEFu, 0x4669BE79u,
    0xCB61B38Cu, 0xBC66831Au, 0x256FD2A0u, 0x5268E236u,
    0xCC0C7795u, 0xBB0B4703u, 0x220216B9u, 0x5505262Fu,
    0xC5BA3BBEu, 0xB2BD0B28u, 0x2BB45A92u, 0x5CB36A04u,
    0xC2D7FFA7u, 0xB5D0CF31u, 0x2CD99E8Bu, 0x5BDEAE1Du,
    0x9B64C2B0u, 0xEC63F226u, 0x756AA39Cu, 0x026D930Au,
    0x9C0906A9u, 0xEB0E363Fu, 0x72076785u, 0x05005713u,
    0x95BF4A82u, 0xE2B87A14u, 0x7BB12BAEu, 0x0CB61B38u,
    0x92D28E9Bu, 0xE5D5BE0Du, 0x7CDCEFB7u, 0x0BDBDF21u,
    0x86D3D2D4u, 0xF1D4E242u, 0x68DDB3F8u, 0x1FDA836Eu,
    0x81BE16CDu, 0xF6B9265Bu, 0x6FB077E1u, 0x18B74777u,
    0x88085AE6u, 0xFF0F6A70u, 0x66063BCAu, 0x11010B5Cu,
    0x8F659EFFu, 0xF862AE69u, 0x616BFFD3u, 0x166CCF45u,
    0xA00AE278u, 0xD70DD2EEu, 0x4E048354u, 0x3903B3C2u,
    0xA7672661u, 0xD06016F7u, 0x4969474Du, 0x3E6E77DBu,
    0xAED16A4Au, 0xD9D65ADCu, 0x40DF0B66u, 0x37D83BF0u,
    0xA9BCAE53u, 0xDEBB9EC5u, 0x47B2CF7Fu, 0x30B5FFE9u,
    0xBDBDF21Cu, 0xCABAC28Au, 0x53B39330u, 0x24B4A3A6u,
    0xBAD03605u, 0xCDD70693u, 0x54DE5729u, 0x23D967BFu,
    0xB3667A2Eu, 0xC4614AB8u, 0x5D681B02u, 0x2A6F2B94u,
    0xB40BBE37u, 0xC30C8EA1u, 0x5A05DF1Bu, 0x2D02EF8Du,
};

/**
 * @brief Crc32 Compute.
 * @param[in] data Input parameter.
 * @param[in] len Input parameter.
 * @return Return value.
 * @details Implements crc32Compute without additional internal calls.
 */
static uint32_t crc32Compute(const uint8_t* data, std::size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (std::size_t i = 0; i < len; ++i)
        crc = kCrc32Table[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
    return ~crc;
}

static std::array<uint8_t, HEADER_SIZE> serializeHeader(const WireFrameHeader& h) {
    std::array<uint8_t, HEADER_SIZE> buf{};
    const uint32_t magic_be = htonl(h.magic);
    std::memcpy(buf.data(), &magic_be, 4);
    buf[4] = h.version;
    buf[5] = h.opcode;
    const uint16_t flags_be = htons(h.flags);
    std::memcpy(buf.data() + 6, &flags_be, 2);
    const uint32_t len_be = htonl(h.payload_length);
    std::memcpy(buf.data() + 8, &len_be, 4);
    return buf;
}

/**
 * @brief Deserialize Header.
 * @param[in] buf Input parameter.
 * @return Return value.
 * @details Calls: std::memcpy(), ntohl(), ntohs().
 */
static WireFrameHeader deserializeHeader(const uint8_t* buf) {
    WireFrameHeader h{};
    uint32_t magic_be = {};
    std::memcpy(&magic_be, buf, 4);
    h.magic = ntohl(magic_be);
    h.version = buf[4];
    h.opcode  = buf[5];
    uint16_t flags_be;
    std::memcpy(&flags_be, buf + 6, 2);
    h.flags = ntohs(flags_be);
    uint32_t len_be = {};
    std::memcpy(&len_be, buf + 8, 4);
    h.payload_length = ntohl(len_be);
    return h;
}

/**
 * @brief Make Session Id.
 * @param[in] socket Input parameter.
 * @return Return value.
 * @details Calls: remote_endpoint(), address(), to_string(), port(), std::chrono::steady_clock::now(), time_since_epoch(), count(), str().
 */
static std::string makeSessionId(const tcp::socket& socket) {
    std::ostringstream ss = {};
    try {
        ss << socket.remote_endpoint().address().to_string()
           << ':' << socket.remote_endpoint().port()
           << '@' << std::chrono::steady_clock::now().time_since_epoch().count();
    } catch (...) {
        ss << "unknown@"
           << std::chrono::steady_clock::now().time_since_epoch().count();
    }
    return ss.str();
}

#if THEMIS_WIRE_V1_PB_HEADER_FOUND
/**
 * @brief Proto Value To Json.
 * @param[in] value Input parameter.
 * @return Return value.
 * @details Calls: kind_case(), string_value(), int_value(), double_value(), bool_value(), bytes_value(), json::array(), list_value().
 */
json protoValueToJson(const v1::Value& value) {
    switch (value.kind_case()) {
        case v1::Value::kStringValue:
            return value.string_value();
        case v1::Value::kIntValue:
            return value.int_value();
        case v1::Value::kDoubleValue:
            return value.double_value();
        case v1::Value::kBoolValue:
            return value.bool_value();
        case v1::Value::kBytesValue:
            return value.bytes_value();
        case v1::Value::kListValue: {
            json result = json::array();
            for (const auto& entry : value.list_value().values()) {
                result.push_back(protoValueToJson(entry));
            }
            return result;
        }
        case v1::Value::kMapValue: {
            json result = json::object();
            for (const auto& [key, entry] : value.map_value().entries()) {
                result[key] = protoValueToJson(entry);
            }
            return result;
        }
        case v1::Value::KIND_NOT_SET:
        [[fallthrough]];
        default:
            return nullptr;
    }
}

template <typename MapLike>
/**
 * @brief Proto Map To Json.
 * @param[in] values Input parameter.
 * @return Return value.
 * @details Calls: json::object(), protoValueToJson().
 */
json protoMapToJson(const MapLike& values) {
    json result = json::object();
    for (const auto& [key, value] : values) {
        result[key] = protoValueToJson(value);
    }
    return result;
}
#endif

/**
 * @brief Sanitize For Message.
 * @param[in] s Input parameter.
 * @return Return value.
 * @details Calls: reserve(), size().
 */
static std::string sanitizeForMessage(const std::string& s) {
    std::string out = {};
    out.reserve(s.size());
    for (unsigned char c : s) {
        if (c < 0x20u || c == 0x7Fu) {
            out += '?';
        } else {
            out += static_cast<char>(c);
        }
    }
    return out;
}

} // anonymous namespace

// ============================================================================
// Static engine-bridge storage and setter implementations (stub #281)
// ============================================================================

#if THEMIS_WIRE_V1_PB_HEADER_FOUND
namespace {
std::mutex        s_bridge_mutex;
WireProtocolSession::AqlQueryFn      s_query_aql_fn;
WireProtocolSession::GeoQueryFn      s_geo_query_fn;
WireProtocolSession::TimeseriesQueryFn s_timeseries_query_fn;
WireProtocolSession::GraphTraverseFn   s_graph_traverse_fn;
} // anonymous namespace

/**
 * @brief Set Query Aql Fn.
 * @param[in] fn Input parameter.
 * @details Calls: lock(), std::move().
 */
void WireProtocolSession::setQueryAqlFn(AqlQueryFn fn) {
    std::lock_guard<std::mutex> lock(s_bridge_mutex);
    s_query_aql_fn = std::move(fn);
}

/**
 * @brief Set Geo Query Fn.
 * @param[in] fn Input parameter.
 * @details Calls: lock(), std::move().
 */
void WireProtocolSession::setGeoQueryFn(GeoQueryFn fn) {
    std::lock_guard<std::mutex> lock(s_bridge_mutex);
    s_geo_query_fn = std::move(fn);
}

/**
 * @brief Set Timeseries Query Fn.
 * @param[in] fn Input parameter.
 * @details Calls: lock(), std::move().
 */
void WireProtocolSession::setTimeseriesQueryFn(TimeseriesQueryFn fn) {
    std::lock_guard<std::mutex> lock(s_bridge_mutex);
    s_timeseries_query_fn = std::move(fn);
}

/**
 * @brief Set Graph Traverse Fn.
 * @param[in] fn Input parameter.
 * @details Calls: lock(), std::move().
 */
void WireProtocolSession::setGraphTraverseFn(GraphTraverseFn fn) {
    std::lock_guard<std::mutex> lock(s_bridge_mutex);
    s_graph_traverse_fn = std::move(fn);
}

namespace {

struct ProtobufBootstrapState {
    bool has_aql = false;
    bool has_geo = false;
    bool has_timeseries = false;
    bool has_graph = false;

    bool has_all_required() const {
        return has_aql && has_geo && has_timeseries && has_graph;
    }
};

/**
 * @brief Collect Protobuf Bootstrap State.
 * @param[in] aql_query_fn Input parameter.
 * @param[in] geo_query_fn Input parameter.
 * @param[in] timeseries_query_fn Input parameter.
 * @param[in] graph_traverse_fn Input parameter.
 * @return Return value.
 * @details Calls: lock().
 */
ProtobufBootstrapState collectProtobufBootstrapState(
    const WireProtocolSession::AqlQueryFn& aql_query_fn,
    const WireProtocolSession::GeoQueryFn& geo_query_fn,
    const WireProtocolSession::TimeseriesQueryFn& timeseries_query_fn,
    const WireProtocolSession::GraphTraverseFn& graph_traverse_fn,
    const WireProtocolSession::AqlQueryContextFn& aql_query_context_fn,
    const WireProtocolSession::GeoQueryContextFn& geo_query_context_fn,
    const WireProtocolSession::TimeseriesQueryContextFn& timeseries_query_context_fn,
    const WireProtocolSession::GraphTraverseContextFn& graph_traverse_context_fn,
    bool requires_authenticated_context) {
    auto state = ProtobufBootstrapState{};
    state.has_aql = static_cast<bool>(aql_query_context_fn);
    state.has_geo = static_cast<bool>(geo_query_context_fn);
    state.has_timeseries = static_cast<bool>(timeseries_query_context_fn);
    state.has_graph = static_cast<bool>(graph_traverse_context_fn);
    if (!requires_authenticated_context) {
        state.has_aql = state.has_aql || static_cast<bool>(aql_query_fn);
        state.has_geo = state.has_geo || static_cast<bool>(geo_query_fn);
        state.has_timeseries =
            state.has_timeseries || static_cast<bool>(timeseries_query_fn);
        state.has_graph =
            state.has_graph || static_cast<bool>(graph_traverse_fn);
        std::lock_guard<std::mutex> lock(s_bridge_mutex);
        state.has_aql = state.has_aql || static_cast<bool>(s_query_aql_fn);
        state.has_geo = state.has_geo || static_cast<bool>(s_geo_query_fn);
        state.has_timeseries =
            state.has_timeseries || static_cast<bool>(s_timeseries_query_fn);
        state.has_graph =
            state.has_graph || static_cast<bool>(s_graph_traverse_fn);
    }
    return state;
}

} // anonymous namespace
#endif  // THEMIS_WIRE_V1_PB_HEADER_FOUND

// ============================================================================
// WireProtocolSession
// ============================================================================

WireProtocolSession::WireProtocolSession(socket_t socket)
    : socket_(std::move(socket))
    , session_id_(makeSessionId(socket_))
    , authenticated_(false)
    , disconnect_notified_(false)
    , messages_received_(0)
    , messages_sent_(0)
    , bytes_received_(0)
    , bytes_sent_(0)
{
    detail::registerSessionTransport(
        this,
        std::make_shared<detail::PlainWireSessionTransport>(
            std::move(socket_)));
}

WireProtocolSession::WireProtocolSession(
    socket_t socket,
    std::shared_ptr<detail::WireTlsContext> tls_context,
    std::chrono::milliseconds handshake_timeout)
    : socket_(std::move(socket))
    , session_id_(makeSessionId(socket_))
    , authenticated_(false)
    , disconnect_notified_(false)
    , messages_received_(0)
    , messages_sent_(0)
    , bytes_received_(0)
    , bytes_sent_(0)
{
    detail::registerSessionTransport(
        this,
        std::make_shared<detail::TlsWireSessionTransport>(
            std::move(socket_), std::move(tls_context), handshake_timeout));
}

WireProtocolSession::~WireProtocolSession() {
    close();
    detail::eraseSessionTransport(this);
}

/**
 * @brief Start.
 * @details Calls: async_read_header().
 */
void WireProtocolSession::start() {
    const auto transport = detail::sessionTransport(this);
    if (!transport || !transport->is_tls()) {
        async_read_header();
        return;
    }

    auto self = shared_from_this();
    transport->async_server_handshake(
        std::chrono::milliseconds{},
        [this, self](const error_code& ec) {
            if (ec) {
                if (ec != net::error::operation_aborted) {
                    std::cerr << "[WireV1:" << session_id_
                              << "] TLS handshake failed: "
                              << ec.message() << '\n';
                }
                close("TLS handshake failed");
                return;
            }
            {
                std::lock_guard<std::mutex> lock(session_mutex_);
                credential_transport_trusted_ = true;
                ++credential_transport_epoch_;
            }
            async_read_header();
        });
}

void WireProtocolSession::set_disconnect_callback(
    std::function<void(const std::string&)> callback) {
    /**
     * @brief Lock.
     * @param[in] session_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(session_mutex_);
    disconnect_callback_ = std::move(callback);
}

void WireProtocolSession::setAuthenticationFn(WireAuthenticationFn fn) {
    std::lock_guard<std::mutex> lock(session_mutex_);
    authentication_fn_ = std::move(fn);
}

void WireProtocolSession::setAuthorizationFn(WireAuthorizationFn fn) {
    std::lock_guard<std::mutex> lock(session_mutex_);
    authorization_fn_ = std::move(fn);
}

void WireProtocolSession::setCredentialTransportTrusted(bool trusted) {
    {
        std::lock_guard<std::mutex> lock(session_mutex_);
        credential_transport_trusted_ = trusted;
        ++credential_transport_epoch_;
        if (!trusted) {
            authenticated_ = false;
            username_.clear();
            namespace_.clear();
            principal_.reset();
        }
    }
#if THEMIS_WIRE_V1_PB_HEADER_FOUND
    if (!trusted) {
        std::lock_guard<std::mutex> lock(cursors_mutex_);
        cursors_.clear();
    }
#endif
}

void WireProtocolSession::setAqlQueryContextFn(AqlQueryContextFn fn) {
    std::lock_guard<std::mutex> lock(session_mutex_);
    aql_query_context_fn_ = std::move(fn);
}

void WireProtocolSession::setGeoQueryContextFn(GeoQueryContextFn fn) {
    std::lock_guard<std::mutex> lock(session_mutex_);
    geo_query_context_fn_ = std::move(fn);
}

void WireProtocolSession::setTimeseriesQueryContextFn(
    TimeseriesQueryContextFn fn) {
    std::lock_guard<std::mutex> lock(session_mutex_);
    timeseries_query_context_fn_ = std::move(fn);
}

void WireProtocolSession::setGraphTraverseContextFn(
    GraphTraverseContextFn fn) {
    std::lock_guard<std::mutex> lock(session_mutex_);
    graph_traverse_context_fn_ = std::move(fn);
}

void WireProtocolSession::setBpmnStartContextFn(BpmnStartContextFn fn) {
    std::lock_guard<std::mutex> lock(session_mutex_);
    bpmn_start_context_fn_ = std::move(fn);
}

void WireProtocolSession::setBpmnTaskCompleteContextFn(
    BpmnTaskCompleteContextFn fn) {
    std::lock_guard<std::mutex> lock(session_mutex_);
    bpmn_task_complete_context_fn_ = std::move(fn);
}

void WireProtocolSession::setBpmnQueryContextFn(BpmnQueryContextFn fn) {
    std::lock_guard<std::mutex> lock(session_mutex_);
    bpmn_query_context_fn_ = std::move(fn);
}

std::optional<WirePrincipal> WireProtocolSession::principal() const {
    std::lock_guard<std::mutex> lock(session_mutex_);
    return principal_;
}

bool WireProtocolSession::is_authenticated() const {
    std::lock_guard<std::mutex> lock(session_mutex_);
    return authenticated_;
}

/**
 * @brief Close.
 * @param[in] param Input parameter.
 * @details Calls: void(), lock(), is_open(), shutdown(), disconnect_callback().
 */
void WireProtocolSession::close(const std::string& /*reason*/) {
    std::function<void(const std::string&)> disconnect_callback;
    {
        std::lock_guard<std::mutex> lock(session_mutex_);
        if (disconnect_notified_) {
          return;
        }
        disconnect_notified_ = true;
        disconnect_callback = disconnect_callback_;
    }

    if (const auto transport = detail::sessionTransport(this)) {
        transport->close();
    }

    if (disconnect_callback) {
        disconnect_callback(session_id_);
    }
}

/**
 * @brief ---- async read pipeline ----
 * @details Calls: shared_from_this(), resize(), net::async_read(), net::buffer(), message(), close(), deserializeHeader(), data().
 */

void WireProtocolSession::async_read_header() {
    auto self = shared_from_this();
    read_buffer_.resize(HEADER_SIZE);

    const auto transport = detail::sessionTransport(this);
    if (!transport) {
        close("session transport unavailable");
        return;
    }
    transport->async_read(
        net::buffer(read_buffer_, HEADER_SIZE),
        [this, self](const error_code& ec, std::size_t bytes_read) {
            if (ec) {
                if (ec != net::error::eof &&
                    ec != net::error::operation_aborted)
                    std::cerr << "[WireV1:" << session_id_
                              << "] header read: " << ec.message() << '\n';
                close();
                return;
            }
            bytes_received_ += bytes_read;

            const WireFrameHeader hdr =
                deserializeHeader(read_buffer_.data());
            if (!hdr.is_valid()) {
                send_error(0x01, "Invalid frame header");
                return;
            }
            if (hdr.payload_length > MAX_PAYLOAD_SIZE) {
                send_error(0x02, "Payload exceeds maximum allowed size");
                return;
            }
            async_read_payload(hdr);
        });
}

/**
 * @brief Async read payload.
 * @param[in] header Input parameter.
 * @details Calls: shared_from_this(), has_flag(), get_opcode(), defined(), send_error(), handle_ping(), handle_close(), async_read_header().
 */
void WireProtocolSession::async_read_payload(const WireFrameHeader& header) {
    auto self = shared_from_this();
    const bool        with_checksum =
        !header.has_flag(MessageFlags::SKIP_CHECKSUM);
    const std::size_t total =
        header.payload_length + (with_checksum ? CHECKSUM_SIZE : 0);

    if (total == 0) {
        ++messages_received_;
        // Dispatch with empty payload inline (captures `this`).
        const OpCode opcode = header.get_opcode();
#if !defined(THEMIS_WIRE_V1_PROTO_AVAILABLE) || !THEMIS_WIRE_V1_PB_HEADER_FOUND
        send_error(0xFF, "Protobuf not compiled in this build");
#else
        switch (opcode) {
            case OpCode::OP_PING:   handle_ping(v1::PingRequest{});     break;
            case OpCode::OP_CLOSE:  handle_close(v1::CloseRequest{});   break;
            default:
                send_error(0x04, "Unsupported opcode for empty payload");
                break;
        }
#endif
        async_read_header();
        return;
    }

    read_buffer_.resize(total);

    const auto transport = detail::sessionTransport(this);
    if (!transport) {
        close("session transport unavailable");
        return;
    }
    transport->async_read(
        net::buffer(read_buffer_, total),
        [this, self, header, with_checksum](const error_code& ec,
                                            std::size_t       bytes_read) {
            if (ec) {
                if (ec != net::error::eof &&
                    ec != net::error::operation_aborted)
                    std::cerr << "[WireV1:" << session_id_
                              << "] payload read: " << ec.message() << '\n';
                close();
                return;
            }
            bytes_received_ += bytes_read;

            std::vector<uint8_t> payload(
                read_buffer_.begin(),
                read_buffer_.begin() +
                    static_cast<std::ptrdiff_t>(header.payload_length));

            // ✓ SECURITY FIX #1: Added bounds checking
            if (with_checksum) {
                // Bounds check before reading CRC
                const std::size_t required_size = header.payload_length + CHECKSUM_SIZE;
                if (read_buffer_.size() < required_size) {
                    send_error(0x04, "Incomplete message with checksum");
                    return;
                }
                uint32_t recv_crc_be = 0;  // ✓ SECURITY FIX #1: Initialize before memcpy
                std::memcpy(&recv_crc_be,
                            read_buffer_.data() + header.payload_length,
                            CHECKSUM_SIZE);
                if (!verify_checksum(header, payload, ntohl(recv_crc_be))) {
                    send_error(0x03, "Checksum mismatch");
                    return;
                }
            }

            ++messages_received_;

            // Dispatch to the appropriate handler.  Because this lambda
            // captures `this` (as `self`), private members are accessible.
            const OpCode opcode = header.get_opcode();
            if (payload.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
                send_error(0x04, "Message too large");
                return;
            }
            const int isz = static_cast<int>(payload.size());
#if defined(THEMIS_WIRE_V1_PROTO_AVAILABLE) && THEMIS_WIRE_V1_PB_HEADER_FOUND
            // Helper lambda: log a parse failure and send an error response.
            auto on_parse_fail = [this](const char* name) {
                std::cerr << "[WireV1:" << session_id_
                          << "] protobuf parse failed for " << name << '\n';
                send_error(0x06, std::string("Malformed protobuf message: ") + name);
            };
            switch (opcode) {
                case OpCode::OP_HELLO: {
                    v1::HelloRequest req;
                    if (req.ParseFromArray(payload.data(), isz))
                        handle_hello(req);
                    else
                        on_parse_fail("HelloRequest");
                    break;
                }
                case OpCode::OP_AUTH_RESPONSE: {
                    v1::AuthResponse req;
                    if (req.ParseFromArray(payload.data(), isz))
                        handle_auth_response(req);
                    else
                        on_parse_fail("AuthResponse");
                    break;
                }
                case OpCode::OP_GET: {
                    v1::GetRequest req;
                    if (req.ParseFromArray(payload.data(), isz))
                        handle_get(req);
                    else
                        on_parse_fail("GetRequest");
                    break;
                }
                case OpCode::OP_PUT: {
                    v1::PutRequest req;
                    if (req.ParseFromArray(payload.data(), isz))
                        handle_put(req);
                    else
                        on_parse_fail("PutRequest");
                    break;
                }
                case OpCode::OP_DELETE: {
                    v1::DeleteRequest req;
                    if (req.ParseFromArray(payload.data(), isz))
                        handle_delete(req);
                    else
                        on_parse_fail("DeleteRequest");
                    break;
                }
                case OpCode::OP_BATCH_GET: {
                    v1::BatchGetRequest req;
                    if (req.ParseFromArray(payload.data(), isz))
                        handle_batch_get(req);
                    else
                        on_parse_fail("BatchGetRequest");
                    break;
                }
                case OpCode::OP_BATCH_PUT: {
                    v1::BatchPutRequest req;
                    if (req.ParseFromArray(payload.data(), isz))
                        handle_batch_put(req);
                    else
                        on_parse_fail("BatchPutRequest");
                    break;
                }
                case OpCode::OP_QUERY_AQL: {
                    v1::QueryRequest req;
                    if (req.ParseFromArray(payload.data(), isz))
                        handle_query_aql(req);
                    else
                        on_parse_fail("QueryRequest");
                    break;
                }
                case OpCode::OP_CURSOR_NEXT: {
                    v1::CursorNextRequest req;
                    if (req.ParseFromArray(payload.data(), isz))
                        handle_cursor_next(req);
                    else
                        on_parse_fail("CursorNextRequest");
                    break;
                }
                case OpCode::OP_CURSOR_CLOSE: {
                    v1::CursorCloseRequest req;
                    if (req.ParseFromArray(payload.data(), isz))
                        handle_cursor_close(req);
                    else
                        on_parse_fail("CursorCloseRequest");
                    break;
                }
                case OpCode::OP_TRANSACTION_BEGIN: {
                    v1::TransactionBeginRequest req;
                    if (req.ParseFromArray(payload.data(), isz))
                        handle_transaction_begin(req);
                    else
                        on_parse_fail("TransactionBeginRequest");
                    break;
                }
                case OpCode::OP_TRANSACTION_COMMIT: {
                    v1::TransactionCommitRequest req;
                    if (req.ParseFromArray(payload.data(), isz))
                        handle_transaction_commit(req);
                    else
                        on_parse_fail("TransactionCommitRequest");
                    break;
                }
                case OpCode::OP_TRANSACTION_ABORT: {
                    v1::TransactionAbortRequest req;
                    if (req.ParseFromArray(payload.data(), isz))
                        handle_transaction_abort(req);
                    else
                        on_parse_fail("TransactionAbortRequest");
                    break;
                }
                case OpCode::OP_VECTOR_SEARCH: {
                    v1::VectorSearchRequest req;
                    if (req.ParseFromArray(payload.data(), isz))
                        handle_vector_search(req);
                    else
                        on_parse_fail("VectorSearchRequest");
                    break;
                }
                case OpCode::OP_GRAPH_TRAVERSE:
                    handle_graph_traverse(std::string_view(
                        reinterpret_cast<const char*>(payload.data()), isz));
                    break;
                case OpCode::OP_GEO_QUERY: {
                    v1::GeoQueryRequest req;
                    if (req.ParseFromArray(payload.data(), isz))
                        handle_geo_query(req);
                    else
                        on_parse_fail("GeoQueryRequest");
                    break;
                }
                case OpCode::OP_TIMESERIES_QUERY: {
                    v1::TimeSeriesQueryRequest req;
                    if (req.ParseFromArray(payload.data(), isz))
                        handle_timeseries_query(req);
                    else
                        on_parse_fail("TimeSeriesQueryRequest");
                    break;
                }
                case OpCode::OP_BPMN_START_PROCESS: {
                    v1::BpmnStartProcessRequest req;
                    if (req.ParseFromArray(payload.data(), isz))
                        handle_bpmn_start(req);
                    else
                        on_parse_fail("BpmnStartProcessRequest");
                    break;
                }
                case OpCode::OP_BPMN_TASK_COMPLETE: {
                    v1::BpmnTaskCompleteRequest req;
                    if (req.ParseFromArray(payload.data(), isz))
                        handle_bpmn_task_complete(req);
                    else
                        on_parse_fail("BpmnTaskCompleteRequest");
                    break;
                }
                case OpCode::OP_BPMN_QUERY_INSTANCE: {
                    v1::BpmnQueryInstanceRequest req;
                    if (req.ParseFromArray(payload.data(), isz))
                        handle_bpmn_query_instance(req);
                    else
                        on_parse_fail("BpmnQueryInstanceRequest");
                    break;
                }
                case OpCode::OP_PING: {
                    v1::PingRequest req;
                    if (req.ParseFromArray(payload.data(), isz))
                        handle_ping(req);
                    else
                        on_parse_fail("PingRequest");
                    break;
                }
                case OpCode::OP_CLOSE: {
                    v1::CloseRequest req;
                    if (req.ParseFromArray(payload.data(), isz))
                        handle_close(req);
                    else
                        on_parse_fail("CloseRequest");
                    break;
                }
                default:
                    send_error(0x04, "Unsupported opcode");
                    break;
            }
#else
            send_error(0xFF, "Protobuf not compiled in this build");
#endif
            async_read_header();
        });
}

/**
 * @brief Async write response.
 * @param[in] opcode Input parameter.
 * @param[in] message Input parameter.
 * @details Calls: defined(), SerializeToString(), send_error(), size(), serializeHeader(), crc32Compute(), data(), htonl().
 */
void WireProtocolSession::async_write_response(
    OpCode opcode, const google::protobuf::Message& message) {
#if defined(THEMIS_WIRE_V1_PROTO_AVAILABLE) && THEMIS_WIRE_V1_PB_HEADER_FOUND
    std::string serialized = {};
    if (!message.SerializeToString(&serialized)) {
        send_error(0x05, "Failed to serialize response");
        return;
    }

    WireFrameHeader resp_hdr{};
    resp_hdr.magic          = WIRE_MAGIC;
    resp_hdr.version        = WIRE_VERSION_1;
    resp_hdr.opcode         = static_cast<uint8_t>(opcode);
    resp_hdr.flags          = 0;
    resp_hdr.payload_length = static_cast<uint32_t>(serialized.size());

    const auto     hdr_bytes = serializeHeader(resp_hdr);
    const uint32_t crc    = crc32Compute(
        reinterpret_cast<const uint8_t*>(serialized.data()),
        serialized.size());
    const uint32_t crc_be = htonl(crc);

    std::vector<uint8_t> frame;
    frame.reserve(hdr_bytes.size() + serialized.size() + CHECKSUM_SIZE);
    frame.insert(frame.end(), hdr_bytes.begin(), hdr_bytes.end());
    frame.insert(frame.end(), serialized.begin(), serialized.end());
    frame.insert(frame.end(),
                 reinterpret_cast<const uint8_t*>(&crc_be),
                 reinterpret_cast<const uint8_t*>(&crc_be) + CHECKSUM_SIZE);
    async_write_bytes(std::move(frame));
#else
    send_error(0xFF, "Protobuf not compiled in this build");
#endif
}

/**
 * @brief ---- utility methods ----
 * @param[in] err_code Input parameter.
 * @param[in] message Input parameter.
 * @details Calls: payload(), size(), htonl(), std::memcpy(), data(), serializeHeader(), clear(), insert().
 */

void WireProtocolSession::send_error(uint32_t           err_code,
                                     const std::string& message) {
    std::vector<uint8_t> payload(4 + message.size() );
    const uint32_t code_be = htonl(err_code);
    std::memcpy(payload.data(), &code_be, 4);
    std::memcpy(payload.data() + 4, message.data(),message.size());

    WireFrameHeader hdr{};
    hdr.magic          = WIRE_MAGIC;
    hdr.version        = WIRE_VERSION_1;
    hdr.opcode         = static_cast<uint8_t>(OpCode::OP_ERROR);
    hdr.flags          = static_cast<uint16_t>(MessageFlags::SKIP_CHECKSUM);
    hdr.payload_length = static_cast<uint32_t>(payload.size());

    const auto hdr_bytes = serializeHeader(hdr);
    std::vector<uint8_t> frame;
    frame.reserve(hdr_bytes.size() + payload.size());
    frame.insert(frame.end(), hdr_bytes.begin(), hdr_bytes.end());
    frame.insert(frame.end(), payload.begin(), payload.end());
    async_write_bytes(std::move(frame));
}

std::optional<WireRequestContext> WireProtocolSession::authorizeRequest(
    std::string_view action, std::string_view resource) {
    std::optional<WirePrincipal> trusted_principal;
    WireAuthorizationFn authorize;
    bool transport_trusted = false;
    uint64_t transport_epoch = 0;
    bool secure_aql_only = false;
    std::string bound_tenant;
    {
        std::lock_guard<std::mutex> lock(session_mutex_);
        transport_trusted = credential_transport_trusted_;
        transport_epoch = credential_transport_epoch_;
        secure_aql_only = secure_aql_only_;
        bound_tenant = namespace_;
        if (authenticated_ && principal_) {
            trusted_principal = principal_;
        }
        authorize = authorization_fn_;
    }
    if (!transport_trusted) {
        {
            std::lock_guard<std::mutex> lock(session_mutex_);
            authenticated_ = false;
            username_.clear();
            namespace_.clear();
            principal_.reset();
        }
#if THEMIS_WIRE_V1_PB_HEADER_FOUND
        {
            std::lock_guard<std::mutex> lock(cursors_mutex_);
            cursors_.clear();
        }
#endif
        send_error(503, "Trusted encrypted transport is no longer available");
        return std::nullopt;
    }
    if (!trusted_principal) {
        send_error(0x0401, "Authentication required");
        return std::nullopt;
    }
    if (trusted_principal->subject.empty() ||
        trusted_principal->tenant_id.empty() ||
        trusted_principal->tenant_id != bound_tenant) {
        {
            std::lock_guard<std::mutex> lock(session_mutex_);
            authenticated_ = false;
            username_.clear();
            namespace_.clear();
            principal_.reset();
        }
#if THEMIS_WIRE_V1_PB_HEADER_FOUND
        {
            std::lock_guard<std::mutex> lock(cursors_mutex_);
            cursors_.clear();
        }
#endif
        send_error(0x0403, "Trusted principal and tenant binding is invalid");
        return std::nullopt;
    }
    std::string effective_resource(resource);
    if (action == "query_aql") {
        effective_resource = bound_tenant;
    }
    if (action.empty() || effective_resource.empty()) {
        send_error(0x0403, "Authorization action and resource are required");
        return std::nullopt;
    }
    if (secure_aql_only &&
        action != "query_aql" &&
        action != "cursor_next" &&
        action != "cursor_close") {
        send_error(503, "Operation is outside the secure AQL ingress contract");
        return std::nullopt;
    }
    if (trusted_principal->expires_at != std::chrono::system_clock::time_point{} &&
        trusted_principal->expires_at <= std::chrono::system_clock::now()) {
        {
            std::lock_guard<std::mutex> lock(session_mutex_);
            authenticated_ = false;
            username_.clear();
            namespace_.clear();
            principal_.reset();
        }
#if THEMIS_WIRE_V1_PB_HEADER_FOUND
        {
            std::lock_guard<std::mutex> lock(cursors_mutex_);
            cursors_.clear();
        }
#endif
        send_error(0x0401, "Authentication expired");
        return std::nullopt;
    }
    if (!authorize) {
        send_error(503, "Authorization provider is not configured");
        return std::nullopt;
    }
    try {
        if (authorize(*trusted_principal, action, effective_resource)) {
            bool request_binding_current = false;
            {
                std::lock_guard<std::mutex> lock(session_mutex_);
                request_binding_current =
                    credential_transport_trusted_ &&
                    credential_transport_epoch_ == transport_epoch &&
                    authenticated_ && principal_ &&
                    principal_->subject == trusted_principal->subject &&
                    principal_->tenant_id == trusted_principal->tenant_id &&
                    principal_->credential_id ==
                        trusted_principal->credential_id &&
                    namespace_ == bound_tenant;
            }
            if (!request_binding_current) {
                send_error(
                    503,
                    "Trusted principal or transport changed during authorization");
                return std::nullopt;
            }
            return WireRequestContext{
                *trusted_principal,
                std::string(action),
                effective_resource,
                session_id_,
                transport_epoch};
        }
    } catch (const std::exception&) {
        send_error(503, "Authorization provider is degraded");
        return std::nullopt;
    }
    send_error(0x0403, "Authorization denied");
    return std::nullopt;
}

bool WireProtocolSession::isRequestContextCurrent(
    const WireRequestContext& context) const {
    std::lock_guard<std::mutex> lock(session_mutex_);
    return credential_transport_trusted_ &&
        credential_transport_epoch_ == context.transport_epoch &&
        authenticated_ && principal_ &&
        principal_->subject == context.principal.subject &&
        principal_->tenant_id == context.principal.tenant_id &&
        principal_->credential_id == context.principal.credential_id &&
        namespace_ == context.principal.tenant_id;
}

/**
 * @brief Send ok.
 * @param[in] message Input parameter.
 * @details Calls: size(), serializeHeader(), clear(), insert(), end(), begin(), shared_from_this(), net::async_write().
 */
void WireProtocolSession::send_ok(const std::string& message) {
    WireFrameHeader hdr{};
    hdr.magic          = WIRE_MAGIC;
    hdr.version        = WIRE_VERSION_1;
    hdr.opcode         = static_cast<uint8_t>(OpCode::OP_OK);
    hdr.flags          = static_cast<uint16_t>(MessageFlags::SKIP_CHECKSUM);
    hdr.payload_length = static_cast<uint32_t>(message.size());

    const auto hdr_bytes = serializeHeader(hdr);
    std::vector<uint8_t> frame;
    frame.reserve(hdr_bytes.size() + message.size());
    frame.insert(frame.end(), hdr_bytes.begin(), hdr_bytes.end());
    frame.insert(frame.end(), message.begin(), message.end());
    async_write_bytes(std::move(frame));
}

void WireProtocolSession::async_write_bytes(std::vector<uint8_t> bytes) {
    auto frame = std::make_shared<std::vector<uint8_t>>(std::move(bytes));
    bool overflow = false;
    {
        std::lock_guard<std::mutex> lock(session_mutex_);
        if (frame->size() > MAX_QUEUED_WRITE_BYTES ||
            queued_write_bytes_ >
                MAX_QUEUED_WRITE_BYTES - frame->size()) {
            overflow = true;
        } else {
            queued_write_bytes_ += frame->size();
            write_queue_.push_back(std::move(frame));
            if (!write_in_progress_) {
                write_in_progress_ = true;
                async_write_next_locked();
            }
        }
    }
    if (overflow) {
        close("outbound write queue limit exceeded");
    }
}

void WireProtocolSession::async_write_next_locked() {
    if (write_queue_.empty()) {
        write_in_progress_ = false;
        return;
    }
    const auto frame = write_queue_.front();
    auto self = shared_from_this();
    const auto transport = detail::sessionTransport(this);
    if (!transport) {
        close("session transport unavailable");
        return;
    }
    transport->async_write(
        net::buffer(*frame),
        [this, self, frame](const error_code& ec, std::size_t written) {
            if (ec) {
                if (ec != net::error::operation_aborted) {
                    std::cerr << "[WireV1:" << session_id_
                              << "] write error: " << ec.message() << '\n';
                }
                close();
                return;
            }
            bytes_sent_ += written;
            ++messages_sent_;
            {
                std::lock_guard<std::mutex> lock(session_mutex_);
                if (!write_queue_.empty()) {
                    queued_write_bytes_ -= write_queue_.front()->size();
                    write_queue_.pop_front();
                }
                async_write_next_locked();
            }
        });
}

/**
 * @brief Compute checksum.
 * @param[in] header Input parameter.
 * @param[in] payload Input parameter.
 * @return Return value.
 * @details Calls: serializeHeader().
 */
uint32_t WireProtocolSession::compute_checksum(
    const WireFrameHeader&      header,
    const std::vector<uint8_t>& payload) {
    const auto hdr_bytes = serializeHeader(header);
    uint32_t crc = 0xFFFFFFFFu;
    for (const uint8_t b : hdr_bytes)
        crc = kCrc32Table[(crc ^ b) & 0xFFu] ^ (crc >> 8);
    for (const uint8_t b : payload)
        crc = kCrc32Table[(crc ^ b) & 0xFFu] ^ (crc >> 8);
    return ~crc;
}

/**
 * @brief Verify checksum.
 * @param[in] header Input parameter.
 * @param[in] payload Input parameter.
 * @param[in] checksum Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: compute_checksum().
 */
bool WireProtocolSession::verify_checksum(
    const WireFrameHeader&      header,
    const std::vector<uint8_t>& payload,
    uint32_t                    checksum) {
    return compute_checksum(header, payload) == checksum;
}

/**
 * @brief Decompress lz4.
 * @param[in] compressed Input parameter.
 * @return Return value.
 * @details Implements decompress_lz4 without additional internal calls.
 */
std::vector<uint8_t> WireProtocolSession::decompress_lz4(
    const std::vector<uint8_t>& compressed) {
    // LZ4 decompression deferred until dependency is unconditionally available.
    return {};
}

/**
 * @brief Compress lz4.
 * @param[in] data Input parameter.
 * @return Return value.
 * @details Implements compress_lz4 without additional internal calls.
 */
std::vector<uint8_t> WireProtocolSession::compress_lz4(
    const std::vector<uint8_t>& data) {
    return {};
}

// ---- message handlers ----

#if defined(THEMIS_WIRE_V1_PROTO_AVAILABLE) && THEMIS_WIRE_V1_PB_HEADER_FOUND

/**
 * @brief Handle hello.
 * @param[in] param Input parameter.
 * @details Calls: send_ok().
 */
void WireProtocolSession::handle_hello(const v1::HelloRequest& /*req*/) {
    send_ok("HELLO_ACK");
}

/**
 * @brief Handle auth response.
 * @param[in] req Versioned credential envelope; legacy identity assertions
 *        remain denied.
 * @note Provider output must contain a subject and tenant. Any attempt clears
 *       prior identity and cursors before validation.
 */
void WireProtocolSession::handle_auth_response(const v1::AuthResponse& req) {
    {
        std::lock_guard<std::mutex> lock(session_mutex_);
        authenticated_ = false;
        username_.clear();
        namespace_.clear();
        principal_.reset();
    }
#if THEMIS_WIRE_V1_PB_HEADER_FOUND
    {
        std::lock_guard<std::mutex> lock(cursors_mutex_);
        cursors_.clear();
    }
#endif

    constexpr uint32_t kCredentialAuthVersion = 1;
    if (req.authentication_version() != kCredentialAuthVersion ||
        req.authentication_scheme().empty() ||
        req.credential().empty()) {
        send_error(0x0401,
            "Authentication rejected: missing or unsupported credential envelope");
        return;
    }
    bool transport_trusted = false;
    uint64_t transport_epoch = 0;
    {
        std::lock_guard<std::mutex> lock(session_mutex_);
        transport_trusted = credential_transport_trusted_;
        transport_epoch = credential_transport_epoch_;
    }
    if (!transport_trusted) {
        send_error(503, "Authentication requires trusted encrypted transport");
        return;
    }

    WireAuthenticationFn authenticate;
    {
        std::lock_guard<std::mutex> lock(session_mutex_);
        authenticate = authentication_fn_;
    }
    if (!authenticate) {
        send_error(503, "Authentication provider is not configured");
        return;
    }

    std::optional<WirePrincipal> verified;
    try {
        verified = authenticate(req.authentication_scheme(), req.credential());
    } catch (const std::exception&) {
        send_error(503, "Authentication provider is degraded");
        return;
    }
    if (!verified || verified->subject.empty() ||
        verified->tenant_id.empty()) {
        send_error(0x0401, "Authentication rejected: invalid or expired credential");
        return;
    }
    if (verified->expires_at != std::chrono::system_clock::time_point{} &&
        verified->expires_at <= std::chrono::system_clock::now()) {
        send_error(0x0401, "Authentication rejected: expired credential");
        return;
    }
    if (!req.namespace_().empty() &&
        req.namespace_() != verified->tenant_id) {
        send_error(0x0403, "Authentication rejected: tenant mismatch");
        return;
    }

    bool authentication_context_current = false;
    {
        std::lock_guard<std::mutex> lock(session_mutex_);
        authentication_context_current =
            credential_transport_trusted_ &&
            credential_transport_epoch_ == transport_epoch;
        if (authentication_context_current) {
            principal_ = std::move(verified);
            authenticated_ = true;
            username_ = principal_->subject;
            namespace_ = principal_->tenant_id;
        }
    }
    if (!authentication_context_current) {
        send_error(503,
            "Authentication transport changed during verification");
        return;
    }
    send_ok("AUTH_OK");
}

/**
 * @brief Handle get.
 * @param[in] req Input parameter.
 * @details Calls: send_error(), collection(), empty(), uuid(), sanitizeForMessage().
 */
void WireProtocolSession::handle_get(const v1::GetRequest& req) {
    // GET: retrieve a document by collection and UUID.
    // Requires an authenticated session; validates collection and UUID fields.
    if (!authorizeRequest("get", req.collection() + "/" + req.uuid())) return;
    if (req.collection().empty()) {
        send_error(400, "Missing 'collection' in GET request");
        return;
    }
    if (req.uuid().empty()) {
        send_error(400, "Missing 'uuid' in GET request");
        return;
    }
    // Storage dispatch is managed by the themis::network::WireProtocolServer
    // (JSON wire protocol) and the HTTP REST API. This protobuf-based session
    // (themis::wire) does not yet hold a storage reference.
    send_error(503,
        "Storage not connected to protobuf wire session. "
        "Use the JSON wire protocol port (8766) or HTTP REST API "
        "GET /api/v1/collection/" + sanitizeForMessage(req.collection()) +
        "/" + sanitizeForMessage(req.uuid()));
}

/**
 * @brief Handle put.
 * @param[in] req Input parameter.
 * @details Calls: send_error(), collection(), empty(), uuid(), entity(), sanitizeForMessage().
 */
void WireProtocolSession::handle_put(const v1::PutRequest& req) {
    // PUT: store a document by collection and UUID.
    // Requires an authenticated session; validates collection, UUID, and entity.
    if (!authorizeRequest("put", req.collection() + "/" + req.uuid())) return;
    if (req.collection().empty()) {
        send_error(400, "Missing 'collection' in PUT request");
        return;
    }
    if (req.uuid().empty()) {
        send_error(400, "Missing 'uuid' in PUT request");
        return;
    }
    if (req.entity().empty()) {
        send_error(400, "Missing 'entity' in PUT request");
        return;
    }
    send_error(503,
        "Storage not connected to protobuf wire session. "
        "Use the JSON wire protocol port (8766) or HTTP REST API "
        "PUT /api/v1/collection/" + sanitizeForMessage(req.collection()) +
        "/" + sanitizeForMessage(req.uuid()));
}

/**
 * @brief Handle delete.
 * @param[in] req Input parameter.
 * @details Calls: send_error(), collection(), empty(), uuid(), sanitizeForMessage().
 */
void WireProtocolSession::handle_delete(const v1::DeleteRequest& req) {
    // DELETE: remove a document by collection and UUID.
    // Requires an authenticated session; validates collection and UUID fields.
    if (!authorizeRequest("delete", req.collection() + "/" + req.uuid())) return;
    if (req.collection().empty()) {
        send_error(400, "Missing 'collection' in DELETE request");
        return;
    }
    if (req.uuid().empty()) {
        send_error(400, "Missing 'uuid' in DELETE request");
        return;
    }
    send_error(503,
        "Storage not connected to protobuf wire session. "
        "Use the JSON wire protocol port (8766) or HTTP REST API "
        "DELETE /api/v1/collection/" + sanitizeForMessage(req.collection()) +
        "/" + sanitizeForMessage(req.uuid()));
}

/**
 * @brief Handle query aql.
 * @param[in] req Input parameter.
 * @note A missing backend is reported as an observable 503 error.
 * @details Calls: send_error(), aql(), empty(), lock(), fn(), batch_size(), size(), add_results().
 */
void WireProtocolSession::handle_query_aql(const v1::QueryRequest& req) {
    // QUERY_AQL: execute an AQL query string.
    // MANDATORY: AqlQueryFn must be injected via setQueryAqlFn() before calling.
    // Fail-closed design: throws std::runtime_error if AQL engine is not wired.
    const auto request_context = authorizeRequest("query_aql", {});
    if (!request_context) return;
    if (req.aql().empty()) {
        send_error(400, "Missing 'aql' field in QUERY_AQL request");
        return;
    }

#if THEMIS_WIRE_V1_PB_HEADER_FOUND
    AqlQueryContextFn context_fn = aql_query_context_fn_;
    if (!context_fn) {
        send_error(503,
            "AQL context-aware backend is not connected to the protobuf wire session");
        return;
    }
    try {
        auto results = context_fn(req.aql(), *request_context);
        if (!isRequestContextCurrent(*request_context)) {
            send_error(503,
                "Trusted principal or transport changed during AQL execution");
            return;
        }

        const auto batch_sz = req.batch_size() > 0 ? req.batch_size() : 100;
        v1::QueryResult qr;

        if (results.size() > batch_sz) {
            // Large result-set: store remainder in per-session cursor map.
            for (uint32_t i = 0; i < batch_sz; ++i)
                qr.add_results(results[i]);
            qr.set_has_more(true);

            auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
            uint64_t cursor_sequence = 0;
            {
                std::lock_guard<std::mutex> lk(cursors_mutex_);
                cursor_sequence = ++cursor_sequence_;
            }
            char buf[128];
            std::snprintf(buf, sizeof(buf), "c-%s-%lld-%llu",
                session_id_.c_str(),
                static_cast<long long>(now_ms),
                static_cast<unsigned long long>(cursor_sequence));
            std::string cid(buf);
            qr.set_cursor_id(cid);
            qr.set_total_count(static_cast<uint64_t>(results.size()));

            CursorEntry entry;
            entry.results   = std::move(results);
            entry.offset    = batch_sz;
            entry.expires_ms = now_ms + 300'000; // 5 min TTL
            entry.owner_subject = request_context->principal.subject;
            entry.owner_tenant = request_context->principal.tenant_id;
            entry.owner_credential_id = request_context->principal.credential_id;
            bool cursor_stored = false;
            {
                std::lock_guard<std::mutex> session_lock(session_mutex_);
                const bool context_current =
                    credential_transport_trusted_ &&
                    credential_transport_epoch_ ==
                        request_context->transport_epoch &&
                    authenticated_ && principal_ &&
                    principal_->subject == request_context->principal.subject &&
                    principal_->tenant_id == request_context->principal.tenant_id &&
                    principal_->credential_id ==
                        request_context->principal.credential_id &&
                    namespace_ == request_context->principal.tenant_id;
                if (context_current) {
                    std::lock_guard<std::mutex> cursor_lock(cursors_mutex_);
                    cursors_[cid] = std::move(entry);
                    cursor_stored = true;
                }
            }
            if (!cursor_stored) {
                send_error(503,
                    "Trusted principal or transport changed while storing cursor");
                return;
            }
        } else {
            for (const auto& r : results) {
              qr.add_results(r);
            }
            qr.set_has_more(false);
            qr.set_total_count(static_cast<uint64_t>(results.size()));
        }
        async_write_response(OpCode::OP_QUERY_RESULT, qr);
    } catch (const std::exception& e) {
        send_error(0x0007, std::string("AQL query failed: ") + e.what());
    }
#else
    send_error(503,
        "AQL query execution is unavailable in this protobuf wire build");
#endif
}

/**
 * @brief Handle cursor next.
 * @param[in] req Input parameter.
 * @details Calls: send_error(), cursor_id(), empty(), lk(), find(), end(), sanitizeForMessage(), batch_size().
 */
void WireProtocolSession::handle_cursor_next(const v1::CursorNextRequest& req) {
    // CURSOR_NEXT: fetch the next batch of results from an open AQL query cursor.
    const auto request_context = authorizeRequest("cursor_next", req.cursor_id());
    if (!request_context) return;
    if (req.cursor_id().empty()) {
        send_error(400, "Missing 'cursor_id' in CURSOR_NEXT request");
        return;
    }

#if THEMIS_WIRE_V1_PB_HEADER_FOUND
    CursorEntry entry;
    bool found = false;
    const auto now_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
    {
        std::lock_guard<std::mutex> lk(cursors_mutex_);
        auto it = cursors_.find(req.cursor_id());
        if (it != cursors_.end()) {
            const bool principal_matches =
                it->second.owner_subject == request_context->principal.subject &&
                it->second.owner_tenant == request_context->principal.tenant_id &&
                it->second.owner_credential_id ==
                    request_context->principal.credential_id;
            if (!principal_matches || it->second.expires_ms <= now_ms) {
                cursors_.erase(it);
            } else {
                entry = it->second; // copy
                found = true;
            }
        }
    }
    if (!found) {
        send_error(404,
            "Cursor not found or expired: " +
            sanitizeForMessage(req.cursor_id()));
        return;
    }
    const auto batch_sz =
        req.batch_size() > 0 ? static_cast<size_t>(req.batch_size()) : 100;
    v1::QueryResult qr;
    size_t end = std::min(entry.offset + batch_sz, entry.results.size());
    for (size_t i = entry.offset; i < end; ++i)
        qr.add_results(entry.results[i]);

    const bool has_more = (end < entry.results.size());
    qr.set_has_more(has_more);
    qr.set_total_count(static_cast<uint64_t>(entry.results.size()));
    if (has_more)
        qr.set_cursor_id(req.cursor_id());

    {
        std::lock_guard<std::mutex> lk(cursors_mutex_);
        auto it = cursors_.find(req.cursor_id());
        if (it != cursors_.end()) {
            if (has_more)
                it->second.offset = end;
            else
                cursors_.erase(it);
        }
    }
    async_write_response(OpCode::OP_QUERY_RESULT, qr);
#else
    send_error(501,
        "Cursor pagination is not yet available on the protobuf wire port. "
    "Use the JSON wire protocol port (8766) or HTTP REST API "
    "endpoint GET /api/v1/cursor/" +
        sanitizeForMessage(req.cursor_id()) + " instead.");
#endif
}

/**
 * @brief Handle cursor close.
 * @param[in] req Input parameter.
 * @details Calls: send_error(), cursor_id(), empty(), lk(), erase(), send_ok(), sanitizeForMessage().
 */
void WireProtocolSession::handle_cursor_close(const v1::CursorCloseRequest& req) {
    // CURSOR_CLOSE: close an open AQL query cursor and release server-side resources.
    const auto request_context = authorizeRequest("cursor_close", req.cursor_id());
    if (!request_context) return;
    if (req.cursor_id().empty()) {
        send_error(400, "Missing 'cursor_id' in CURSOR_CLOSE request");
        return;
    }

#if THEMIS_WIRE_V1_PB_HEADER_FOUND
    bool removed = false;
    {
        std::lock_guard<std::mutex> lk(cursors_mutex_);
        auto it = cursors_.find(req.cursor_id());
        if (it != cursors_.end() &&
            it->second.owner_subject == request_context->principal.subject &&
            it->second.owner_tenant == request_context->principal.tenant_id &&
            it->second.owner_credential_id ==
                request_context->principal.credential_id) {
            cursors_.erase(it);
            removed = true;
        }
    }
    if (!removed) {
        send_error(404, "Cursor not found or owned by another principal");
        return;
    }
    send_ok("Cursor " + sanitizeForMessage(req.cursor_id()) + " closed");
#else
    send_error(501,
        "Cursor management is not yet available on the protobuf wire port. "
    "Use the JSON wire protocol port (8766) or HTTP REST API "
    "endpoint DELETE /api/v1/cursor/" +
        sanitizeForMessage(req.cursor_id()) + " instead.");
#endif
}

/**
 * @brief Handle vector search.
 * @param[in] req Input parameter.
 * @details Calls: send_error(), collection(), empty(), vector_size(), sanitizeForMessage().
 */
void WireProtocolSession::handle_vector_search(
    const v1::VectorSearchRequest& req) {
    // VECTOR_SEARCH: k-nearest-neighbour search via VectorIndexManager.
    // Requires authentication; validates collection and non-empty query vector.
    if (!authorizeRequest("vector_search", req.collection())) return;
    if (req.collection().empty()) {
        send_error(400, "Missing 'collection' in VECTOR_SEARCH request");
        return;
    }
    if (req.vector_size() == 0) {
        send_error(400, "Empty query vector in VECTOR_SEARCH request");
        return;
    }
    send_error(503,
        "Vector index not connected to protobuf wire session. "
        "Use the JSON wire protocol port (8766) or HTTP REST API "
        "POST /api/v1/vector/" + sanitizeForMessage(req.collection()) + "/search");
}

/**
 * @brief Handle geo query.
 * @param[in] req Input parameter.
 * @note A missing backend is reported as an observable 503 error.
 * @details Calls: send_error(), collection(), empty(), lock(), fn(), async_write_response(), std::string(), what().
 */
void WireProtocolSession::handle_geo_query(
    const v1::GeoQueryRequest& req) {
    // GEO_QUERY: geospatial proximity / containment query.
    // MANDATORY: GeoQueryFn must be injected via setGeoQueryFn() before calling.
    // Fail-closed design: throws std::runtime_error if Geo engine is not wired.
    const auto request_context = authorizeRequest("geo_query", req.collection());
    if (!request_context) return;
    if (req.collection().empty()) {
        send_error(400, "Missing 'collection' in GEO_QUERY request");
        return;
    }

#if THEMIS_WIRE_V1_PB_HEADER_FOUND
    GeoQueryContextFn context_fn = geo_query_context_fn_;
    if (!context_fn) {
        send_error(503,
            "Geospatial context-aware backend is not connected to the protobuf wire session");
        return;
    }
    try {
        auto response = context_fn(req, *request_context);
        async_write_response(OpCode::OP_GEO_QUERY, response);
    } catch (const std::exception& e) {
        send_error(0x0007, std::string("GEO_QUERY failed: ") + e.what());
    }
#else
    send_error(503,
        "Geospatial query execution is unavailable in this protobuf wire build");
#endif
}

/**
 * @brief Handle timeseries query.
 * @param[in] req Input parameter.
 * @note A missing backend is reported as an observable 503 error.
 * @details Calls: send_error(), collection(), empty(), start_time_ns(), end_time_ns(), lock(), fn(), async_write_response().
 */
void WireProtocolSession::handle_timeseries_query(
    const v1::TimeSeriesQueryRequest& req) {
    // TIMESERIES_QUERY: time-range aggregation query against TSStore.
    // MANDATORY: TimeseriesQueryFn must be injected via setTimeseriesQueryFn() before calling.
    // Fail-closed design: throws std::runtime_error if Timeseries engine is not wired.
    const auto request_context =
        authorizeRequest("timeseries_query", req.collection());
    if (!request_context) return;
    if (req.collection().empty()) {
        send_error(400, "Missing 'collection' in TIMESERIES_QUERY request");
        return;
    }
    if (req.start_time_ns() >= req.end_time_ns()) {
        send_error(400,
            "Invalid time range in TIMESERIES_QUERY: "
            "start time must be less than end time");
        return;
    }

#if THEMIS_WIRE_V1_PB_HEADER_FOUND
    TimeseriesQueryContextFn context_fn = timeseries_query_context_fn_;
    if (!context_fn) {
        send_error(503,
            "Time-series context-aware backend is not connected to the protobuf wire session");
        return;
    }
    try {
        auto response = context_fn(req, *request_context);
        async_write_response(OpCode::OP_TIMESERIES_QUERY, response);
    } catch (const std::exception& e) {
        send_error(0x0007, std::string("TIMESERIES_QUERY failed: ") + e.what());
    }
#else
    send_error(503,
        "Time-series query execution is unavailable in this protobuf wire build");
#endif
}

/**
 * @brief Handle bpmn start.
 * @param[in] req Input parameter.
 * @note Dispatch requires a context-aware process adapter; direct identity-less
 *       engine access is intentionally unavailable.
 */
void WireProtocolSession::handle_bpmn_start(
    const v1::BpmnStartProcessRequest& req) {
    const auto request_context =
        authorizeRequest("bpmn_start_process", req.process_definition_key());
    if (!request_context) return;
    if (req.process_definition_key().empty()) {
        send_error(400,
            "Missing 'process_definition_key' in BPMN_START_PROCESS request");
        return;
    }
    if (!bpmn_start_context_fn_) {
        send_error(503,
            "Context-aware process start adapter is not connected to protobuf wire session");
        return;
    }
    try {
        send_ok(bpmn_start_context_fn_(req, *request_context));
    } catch (const std::exception& e) {
        send_error(0x0007, std::string("BPMN_START error: ") + e.what());
    }
}

/**
 * @brief Handle batch get.
 * @param[in] req Input parameter.
 * @details Calls: send_error(), collection(), empty(), uuids_size(), sanitizeForMessage().
 */
void WireProtocolSession::handle_batch_get(const v1::BatchGetRequest& req) {
    // BATCH_GET: retrieve multiple documents by collection and UUID list.
    if (!authorizeRequest("batch_get", req.collection())) return;
    if (req.collection().empty()) {
        send_error(400, "Missing 'collection' in BATCH_GET request");
        return;
    }
    if (req.uuids_size() == 0) {
        send_error(400, "Empty 'uuids' list in BATCH_GET request");
        return;
    }
    send_error(503,
        "Storage not connected to protobuf wire session. "
        "Use the JSON wire protocol port (8766) or HTTP REST API "
        "POST /api/v1/collection/" + sanitizeForMessage(req.collection()) + "/batch-get");
}

/**
 * @brief Handle batch put.
 * @param[in] req Input parameter.
 * @details Calls: send_error(), collection(), empty(), items_size(), sanitizeForMessage().
 */
void WireProtocolSession::handle_batch_put(const v1::BatchPutRequest& req) {
    // BATCH_PUT: store multiple documents by collection.
    if (!authorizeRequest("batch_put", req.collection())) return;
    if (req.collection().empty()) {
        send_error(400, "Missing 'collection' in BATCH_PUT request");
        return;
    }
    if (req.items_size() == 0) {
        send_error(400, "Empty 'items' list in BATCH_PUT request");
        return;
    }
    send_error(503,
        "Storage not connected to protobuf wire session. "
        "Use the JSON wire protocol port (8766) or HTTP REST API "
        "POST /api/v1/collection/" + sanitizeForMessage(req.collection()) + "/batch-put");
}

/**
 * @brief Handle transaction begin.
 * @param[in] req Input parameter.
 * @details Calls: send_error(), sanitizeForMessage(), isolation_level().
 */
void WireProtocolSession::handle_transaction_begin(
    const v1::TransactionBeginRequest& req) {
    // TRANSACTION_BEGIN: transaction manager not yet injected into this session.
    if (!authorizeRequest("transaction_begin", namespace_)) return;
    send_error(503,
        "Transaction manager not connected to protobuf wire session. "
        "Use the JSON wire protocol port (8766) or HTTP REST API "
        "POST /api/v1/transaction/begin (isolation: " +
        sanitizeForMessage(req.isolation_level()) + ")");
}

/**
 * @brief Handle transaction commit.
 * @param[in] req Input parameter.
 * @details Calls: send_error(), transaction_id(), empty(), sanitizeForMessage().
 */
void WireProtocolSession::handle_transaction_commit(
    const v1::TransactionCommitRequest& req) {
    // TRANSACTION_COMMIT: transaction manager not yet injected into this session.
    if (!authorizeRequest("transaction_commit", req.transaction_id())) return;
    if (req.transaction_id().empty()) {
        send_error(400, "Missing 'transaction_id' in TRANSACTION_COMMIT request");
        return;
    }
    send_error(503,
        "Transaction manager not connected to protobuf wire session. "
        "Use the JSON wire protocol port (8766) or HTTP REST API "
        "POST /api/v1/transaction/" +
        sanitizeForMessage(req.transaction_id()) + "/commit");
}

/**
 * @brief Handle transaction abort.
 * @param[in] req Input parameter.
 * @details Calls: send_error(), transaction_id(), empty(), sanitizeForMessage().
 */
void WireProtocolSession::handle_transaction_abort(
    const v1::TransactionAbortRequest& req) {
    // TRANSACTION_ABORT: transaction manager not yet injected into this session.
    if (!authorizeRequest("transaction_abort", req.transaction_id())) return;
    if (req.transaction_id().empty()) {
        send_error(400, "Missing 'transaction_id' in TRANSACTION_ABORT request");
        return;
    }
    send_error(503,
        "Transaction manager not connected to protobuf wire session. "
        "Use the JSON wire protocol port (8766) or HTTP REST API "
        "POST /api/v1/transaction/" +
        sanitizeForMessage(req.transaction_id()) + "/abort");
}

// Stub #281 resolved: GraphTraverseFn injection bridge wired; handler now accepts
// the raw payload bytes forwarded from the dispatch switch and delegates to the
// injected callback.  Falls back to 501 when no callback is installed.

/**
 * @brief Handle graph traverse.
 * @param[in] raw_payload Input parameter.
 * @note A missing backend is reported as an observable 503 error.
 * @details Calls: send_error(), lock(), fn(), size(), serializeHeader(), crc32Compute(), data(), htonl().
 */
void WireProtocolSession::handle_graph_traverse(std::string_view raw_payload) {
    // GRAPH_TRAVERSE: traverse graph edges from a start vertex.
    // MANDATORY: GraphTraverseFn must be injected via setGraphTraverseFn() before calling.
    // Fail-closed design: throws std::runtime_error if Graph engine is not wired.
    const auto request_context = authorizeRequest("graph_traverse", namespace_);
    if (!request_context) return;

#if THEMIS_WIRE_V1_PB_HEADER_FOUND
    GraphTraverseContextFn context_fn = graph_traverse_context_fn_;
    if (!context_fn) {
        send_error(503,
            "Graph context-aware backend is not connected to the protobuf wire session");
        return;
    }
    try {
        const std::string response_bytes =
            context_fn(raw_payload, *request_context);

        // Frame the pre-serialised response bytes directly onto the wire.
        WireFrameHeader resp_hdr{};
        resp_hdr.magic          = WIRE_MAGIC;
        resp_hdr.version        = WIRE_VERSION_1;
        resp_hdr.opcode         = static_cast<uint8_t>(OpCode::OP_GRAPH_TRAVERSE);
        resp_hdr.flags          = 0;
        resp_hdr.payload_length = static_cast<uint32_t>(response_bytes.size());

        const auto hdr_bytes = serializeHeader(resp_hdr);
        const uint32_t crc    = crc32Compute(
            reinterpret_cast<const uint8_t*>(response_bytes.data()),
            response_bytes.size());
        const uint32_t crc_be = htonl(crc);

        std::vector<uint8_t> frame;
        frame.reserve(hdr_bytes.size() + response_bytes.size() + CHECKSUM_SIZE);
        frame.insert(frame.end(), hdr_bytes.begin(), hdr_bytes.end());
        frame.insert(frame.end(), response_bytes.begin(), response_bytes.end());
        frame.insert(frame.end(),
                     reinterpret_cast<const uint8_t*>(&crc_be),
                     reinterpret_cast<const uint8_t*>(&crc_be) + CHECKSUM_SIZE);
        async_write_bytes(std::move(frame));
    } catch (const std::exception& e) {
        send_error(0x0007, std::string("GRAPH_TRAVERSE failed: ") + e.what());
    }
#else
    send_error(503,
        "Graph traversal is unavailable in this protobuf wire build");
    auto _ = raw_payload;
#endif
}

/**
 * @brief Handle bpmn task complete.
 * @param[in] req Input parameter.
 * @note Dispatch requires a context-aware task adapter.
 */
void WireProtocolSession::handle_bpmn_task_complete(
    const v1::BpmnTaskCompleteRequest& req) {
    const auto request_context =
        authorizeRequest("bpmn_task_complete", req.task_id());
    if (!request_context) return;
    if (req.task_id().empty()) {
        send_error(400, "Missing 'task_id' in BPMN_TASK_COMPLETE request");
        return;
    }
    if (!bpmn_task_complete_context_fn_) {
        send_error(503,
            "Context-aware task adapter is not connected to protobuf wire session");
        return;
    }
    try {
        send_ok(bpmn_task_complete_context_fn_(req, *request_context));
    } catch (const std::exception& e) {
        send_error(0x0007,
            std::string("BPMN_TASK_COMPLETE error: ") + e.what());
    }
}

/**
 * @brief Handle bpmn query instance.
 * @param[in] req Input parameter.
 * @note Dispatch requires a context-aware process query adapter.
 */
void WireProtocolSession::handle_bpmn_query_instance(
    const v1::BpmnQueryInstanceRequest& req) {
    const auto request_context =
        authorizeRequest("bpmn_query_instance", req.process_instance_id());
    if (!request_context) return;
    if (req.process_instance_id().empty()) {
        send_error(400,
            "Missing 'process_instance_id' in BPMN_QUERY_INSTANCE request");
        return;
    }
    if (!bpmn_query_context_fn_) {
        send_error(503,
            "Context-aware process query adapter is not connected to protobuf wire session");
        return;
    }
    try {
        send_ok(bpmn_query_context_fn_(req, *request_context));
    } catch (const std::exception& e) {
        send_error(0x0007,
            std::string("BPMN_QUERY_INSTANCE error: ") + e.what());
    }
}

/**
 * @brief Handle ping.
 * @param[in] param Input parameter.
 * @details Calls: send_ok().
 */
void WireProtocolSession::handle_ping(const v1::PingRequest& /*req*/) {
    send_ok("PONG");
}

/**
 * @brief Handle close.
 * @param[in] param Input parameter.
 * @details Calls: close().
 */
void WireProtocolSession::handle_close(const v1::CloseRequest& /*req*/) {
    close("client requested close");
}

#endif  // THEMIS_WIRE_V1_PROTO_AVAILABLE && THEMIS_WIRE_V1_PB_HEADER_FOUND

// ============================================================================
// WireProtocolServer
// ============================================================================

WireProtocolServer::WireProtocolServer(boost::asio::io_context& io_context,
                                       uint16_t                 port)
    : WireProtocolServer(
        io_context, tcp::endpoint(tcp::v4(), port))
{}

WireProtocolServer::WireProtocolServer(boost::asio::io_context& io_context,
                                       endpoint_t endpoint)
    : io_context_(io_context)
    , acceptor_(io_context, endpoint)
    , port_(acceptor_.local_endpoint().port())
    , total_connections_(0)
    , total_messages_(0)
    , running_(false)
{}

WireProtocolServer::WireProtocolServer(boost::asio::io_context& io_context,
                                       uint16_t                 port,
                                       WireEngineConfig         engines)
    : WireProtocolServer(
        io_context,
        tcp::endpoint(tcp::v4(), port),
        std::move(engines))
{}

WireProtocolServer::WireProtocolServer(boost::asio::io_context& io_context,
                                       endpoint_t endpoint,
                                       WireEngineConfig engines)
    : io_context_(io_context)
    , acceptor_(io_context, endpoint)
    , port_(acceptor_.local_endpoint().port())
    , total_connections_(0)
    , total_messages_(0)
    , running_(false)
    , engines_(std::move(engines))
{}

WireProtocolServer::~WireProtocolServer() {
    stop();
    detail::eraseServerTlsState(this);
}

/**
 * @brief Start.
 * @details Calls: lock(), collectProtobufBootstrapState(), network::wire_bootstrap::validateRequiredBackends(), async_accept().
 */
void WireProtocolServer::start() {
#if THEMIS_WIRE_V1_PB_HEADER_FOUND
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        const auto bootstrap_state = collectProtobufBootstrapState(
            aql_query_fn_, geo_query_fn_, timeseries_query_fn_, graph_traverse_fn_,
            aql_query_context_fn_, geo_query_context_fn_,
            timeseries_query_context_fn_, graph_traverse_context_fn_,
            static_cast<bool>(authentication_fn_));
        if (!network::wire_bootstrap::validateRequiredBackends(
                "WireV1",
                {
                    {"aql", bootstrap_state.has_aql},
                    {"geo", bootstrap_state.has_geo},
                    {"timeseries", bootstrap_state.has_timeseries},
                    {"graph", bootstrap_state.has_graph},
                },
                std::cerr)) {
            return;
        }
    }
#endif

    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        if (running_) {
          return;
        }
        running_ = true;
    }
    async_accept();
}

bool WireProtocolServer::startSecure(std::string& diagnostic) {
    diagnostic.clear();
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        if (!detail::serverTlsState(this)) {
            diagnostic = "listener-owned TLS is not configured";
            return false;
        }
        if (!authentication_fn_) {
            diagnostic = "authentication provider is not configured";
            return false;
        }
        if (!authorization_fn_) {
            diagnostic = "authorization provider is not configured";
            return false;
        }
        if (!aql_query_context_fn_) {
            diagnostic = "context-aware AQL backend is not configured";
            return false;
        }
        if (running_) {
            if (secure_aql_only_) {
                return true;
            }
            diagnostic =
                "listener is already running without the secure AQL contract";
            return false;
        }
        secure_aql_only_ = true;
        running_ = true;
    }
    try {
        async_accept();
    } catch (const std::exception& error) {
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            running_ = false;
            secure_aql_only_ = false;
        }
        diagnostic = std::string("secure listener bootstrap failed: ") +
            error.what();
        return false;
    }
    return true;
}

/**
 * @brief Stop.
 * @details Calls: lock(), push_back(), clear(), close().
 */
void WireProtocolServer::stop() {
    std::vector<std::shared_ptr<WireProtocolSession>> sessions_to_close;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        if (!running_) {
          return;
        }
        running_ = false;
        secure_aql_only_ = false;
        for (const auto& kv : sessions_)
            sessions_to_close.push_back(kv.second);
        sessions_.clear();
    }

    error_code ec;
    acceptor_.close(ec);
    for (const auto& session : sessions_to_close)
        session->close("server shutdown");
}

size_t WireProtocolServer::active_sessions() const {
    /**
     * @brief Lock.
     * @param[in] state_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(state_mutex_);
    return sessions_.size();
}

uint64_t WireProtocolServer::total_connections() const {
    /**
     * @brief Lock.
     * @param[in] state_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(state_mutex_);
    return total_connections_;
}

uint64_t WireProtocolServer::total_messages() const {
    /**
     * @brief Lock.
     * @param[in] state_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(state_mutex_);
    return total_messages_;
}

uint16_t WireProtocolServer::bound_port() const {
    error_code ec;
    const auto endpoint = acceptor_.local_endpoint(ec);
    return ec ? uint16_t{0} : endpoint.port();
}

// ── Engine injection bridge setters (stub #281) ──────────────────────────────

/**
 * @brief Set Aql Query Fn.
 * @param[in] fn Input parameter.
 * @details Calls: lock(), std::move().
 */
void WireProtocolServer::setAqlQueryFn(WireProtocolSession::AqlQueryFn fn) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    aql_query_fn_ = std::move(fn);
}

/**
 * @brief Set Cursor Next Fn.
 * @param[in] fn Input parameter.
 * @details Calls: lock(), std::move().
 */
void WireProtocolServer::setCursorNextFn(WireProtocolSession::CursorNextFn fn) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    cursor_next_fn_ = std::move(fn);
}

/**
 * @brief Set Cursor Close Fn.
 * @param[in] fn Input parameter.
 * @details Calls: lock(), std::move().
 */
void WireProtocolServer::setCursorCloseFn(WireProtocolSession::CursorCloseFn fn) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    cursor_close_fn_ = std::move(fn);
}

/**
 * @brief Set Geo Query Fn.
 * @param[in] fn Input parameter.
 * @details Calls: lock(), std::move().
 */
void WireProtocolServer::setGeoQueryFn(WireProtocolSession::GeoQueryFn fn) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    geo_query_fn_ = std::move(fn);
}

/**
 * @brief Set Timeseries Query Fn.
 * @param[in] fn Input parameter.
 * @details Calls: lock(), std::move().
 */
void WireProtocolServer::setTimeseriesQueryFn(WireProtocolSession::TimeseriesQueryFn fn) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    timeseries_query_fn_ = std::move(fn);
}

/**
 * @brief Set Graph Traverse Fn.
 * @param[in] fn Input parameter.
 * @details Calls: lock(), std::move().
 */
void WireProtocolServer::setGraphTraverseFn(WireProtocolSession::GraphTraverseFn fn) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    graph_traverse_fn_ = std::move(fn);
}

void WireProtocolServer::setAqlQueryContextFn(
    WireProtocolSession::AqlQueryContextFn fn) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    aql_query_context_fn_ = std::move(fn);
}

void WireProtocolServer::setGeoQueryContextFn(
    WireProtocolSession::GeoQueryContextFn fn) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    geo_query_context_fn_ = std::move(fn);
}

void WireProtocolServer::setTimeseriesQueryContextFn(
    WireProtocolSession::TimeseriesQueryContextFn fn) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    timeseries_query_context_fn_ = std::move(fn);
}

void WireProtocolServer::setGraphTraverseContextFn(
    WireProtocolSession::GraphTraverseContextFn fn) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    graph_traverse_context_fn_ = std::move(fn);
}

void WireProtocolServer::setBpmnStartContextFn(
    WireProtocolSession::BpmnStartContextFn fn) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    bpmn_start_context_fn_ = std::move(fn);
}

void WireProtocolServer::setBpmnTaskCompleteContextFn(
    WireProtocolSession::BpmnTaskCompleteContextFn fn) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    bpmn_task_complete_context_fn_ = std::move(fn);
}

void WireProtocolServer::setBpmnQueryContextFn(
    WireProtocolSession::BpmnQueryContextFn fn) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    bpmn_query_context_fn_ = std::move(fn);
}

void WireProtocolServer::setAuthenticationFn(WireAuthenticationFn fn) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    authentication_fn_ = std::move(fn);
}

void WireProtocolServer::setAuthorizationFn(WireAuthorizationFn fn) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    authorization_fn_ = std::move(fn);
}

void WireProtocolServer::setCredentialTransportTrusted(bool trusted) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    credential_transport_trusted_ = trusted;
}

void WireProtocolServer::enableTls(const WireTlsConfig& config) {
    if (config.certificate_chain_file.empty() ||
        config.private_key_file.empty()) {
        throw std::invalid_argument(
            "TLS requires a certificate chain and private key");
    }
    if (config.handshake_timeout <= std::chrono::milliseconds::zero()) {
        throw std::invalid_argument(
            "TLS handshake timeout must be greater than zero");
    }
    if (config.mode == WireTlsMode::MUTUAL_TLS &&
        config.client_ca_file.empty()) {
        throw std::invalid_argument(
            "Mutual TLS requires a client CA certificate");
    }

    std::lock_guard<std::mutex> lock(state_mutex_);
    if (running_) {
        throw std::logic_error("TLS must be configured before server start");
    }
    {
        std::lock_guard<std::mutex> tls_lock(detail::g_wire_tls_mutex);
        detail::g_server_tls_states[this] = detail::WireServerTlsState{
            std::make_shared<detail::WireTlsContext>(config),
            config.handshake_timeout};
    }
}

void WireProtocolServer::reloadTls(const WireTlsConfig& config) {
    if (config.certificate_chain_file.empty() ||
        config.private_key_file.empty()) {
        throw std::invalid_argument(
            "TLS requires a certificate chain and private key");
    }
    if (config.handshake_timeout <= std::chrono::milliseconds::zero()) {
        throw std::invalid_argument(
            "TLS handshake timeout must be greater than zero");
    }
    if (config.mode == WireTlsMode::MUTUAL_TLS &&
        config.client_ca_file.empty()) {
        throw std::invalid_argument(
            "Mutual TLS requires a client CA certificate");
    }

    auto replacement = detail::WireServerTlsState{
        std::make_shared<detail::WireTlsContext>(config),
        config.handshake_timeout};
    std::lock_guard<std::mutex> lock(detail::g_wire_tls_mutex);
    const auto current = detail::g_server_tls_states.find(this);
    if (current == detail::g_server_tls_states.end()) {
        throw std::logic_error(
            "TLS reload requires listener-owned TLS to be enabled");
    }
    current->second = std::move(replacement);
}

void WireProtocolServer::bindSessionCallbacksLocked(WireProtocolSession& session) const {
    session.aql_query_fn_ = aql_query_fn_;
    session.cursor_next_fn_ = cursor_next_fn_;
    session.cursor_close_fn_ = cursor_close_fn_;
    session.geo_query_fn_ = geo_query_fn_;
    session.timeseries_query_fn_ = timeseries_query_fn_;
    session.graph_traverse_fn_ = graph_traverse_fn_;
    session.aql_query_context_fn_ = aql_query_context_fn_;
    session.geo_query_context_fn_ = geo_query_context_fn_;
    session.timeseries_query_context_fn_ = timeseries_query_context_fn_;
    session.graph_traverse_context_fn_ = graph_traverse_context_fn_;
    session.bpmn_start_context_fn_ = bpmn_start_context_fn_;
    session.bpmn_task_complete_context_fn_ = bpmn_task_complete_context_fn_;
    session.bpmn_query_context_fn_ = bpmn_query_context_fn_;
    session.authentication_fn_ = authentication_fn_;
    session.authorization_fn_ = authorization_fn_;
    session.credential_transport_trusted_ =
        !detail::serverTlsState(this).has_value() &&
        credential_transport_trusted_;
    session.secure_aql_only_ = secure_aql_only_;
    session.set_engines(&engines_);
}

/**
 * @brief Async accept.
 * @details Calls: std::move(), lock(), bindSessionCallbacksLocked(), handle_accept().
 */
void WireProtocolServer::async_accept() {
    acceptor_.async_accept(
        [this](const error_code& ec, tcp::socket socket) {
            if (ec) {
                bool should_continue = false;
                {
                    std::lock_guard<std::mutex> lock(state_mutex_);
                    should_continue =
                        running_ && ec != net::error::operation_aborted;
                }
                if (should_continue) {
                    async_accept();
                }
                return;
            }

            std::shared_ptr<WireProtocolSession> session;
            {
                std::lock_guard<std::mutex> lock(state_mutex_);
                const auto tls_state = detail::serverTlsState(this);
                if (tls_state) {
                    session.reset(new WireProtocolSession(
                        std::move(socket), tls_state->context,
                        tls_state->handshake_timeout));
                } else {
                    session = std::make_shared<WireProtocolSession>(
                        std::move(socket));
                }
                bindSessionCallbacksLocked(*session);
            }
            handle_accept(session, {});
        });
}

/**
 * @brief Handle accept.
 * @param[in] session Input parameter.
 * @param[in] error Input parameter.
 * @details Calls: set_disconnect_callback(), lock(), erase(), session_id(), start(), close(), async_accept().
 */
void WireProtocolServer::handle_accept(
    std::shared_ptr<WireProtocolSession> session,
    const boost::system::error_code&     error) {
    bool accepted_session = false;
    if (!error) {
        session->set_disconnect_callback(
            [this](const std::string& session_id) {
                std::lock_guard<std::mutex> lock(state_mutex_);
                sessions_.erase(session_id);
            });
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            if (running_) {
                sessions_[session->session_id()] = session;
                ++total_connections_;
                accepted_session = true;
            }
        }
        if (accepted_session) {
            session->start();
        } else {
            session->close("server stopping");
        }
    }

    bool should_continue = false;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        should_continue = running_;
    }
    if (should_continue) {
      async_accept();
    }
}

} // namespace wire
} // namespace themis
