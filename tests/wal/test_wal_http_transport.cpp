#include <gtest/gtest.h>

#include <boost/asio.hpp>
#include <boost/asio/ssl.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/beast/ssl.hpp>

#include <openssl/bio.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>

#include <atomic>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <future>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <nlohmann/json.hpp>

#include "index/graph_index.h"
#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "server/wal_api_handler.h"
#include "sharding/mtls_client.h"
#include "sharding/entity_wal_outbox.h"
#include "sharding/replication_coordinator.h"
#include "sharding/wal_applier.h"
#include "sharding/wal_manager.h"
#include "sharding/wal_replica_apply.h"
#include "sharding/wal_shipper.h"
#include "sharding/wal_shipping_state.h"
#include "sharding/wal_transport_detail.h"
#include "storage/base_entity.h"
#include "storage/entity_occ.h"
#include "storage/entity_wal_outbox_schema.h"
#include "storage/key_schema.h"
#include "storage/rocksdb_wrapper.h"
#include "transaction/transaction_manager.h"

namespace {

namespace net = boost::asio;
namespace beast = boost::beast;
namespace http = boost::beast::http;
namespace ssl = boost::asio::ssl;
using tcp = boost::asio::ip::tcp;

using themis::RocksDBWrapper;
using themis::SecondaryIndexManager;
using themis::server::WALApiHandler;
using themis::sharding::LSN;
using themis::sharding::ReplicationCoordinator;
using themis::sharding::WALApplier;
using themis::sharding::WALApplierConfig;
using themis::sharding::WALEntry;
using themis::sharding::WALEntryType;
using themis::sharding::WALManager;
using themis::sharding::WALManagerConfig;
using themis::sharding::WALShipper;
using themis::sharding::WALShipperConfig;
using themis::sharding::WriteConcern;
using themis::sharding::WriteConcernConfig;
using themis::sharding::applyReplicaEntryToRocksDB;
using themis::sharding::kWalReplicaCursorKey;
using themis::sharding::makeProductionReplicaApplyHandler;
using themis::sharding::makeProductionReplicaBatchApplyHandler;

bool readStored(
    const std::shared_ptr<RocksDBWrapper>& db,
    std::string_view key,
    std::string& value) {
    const auto read = db->get(key);
    if (!read || !read.value()) {
        return false;
    }
    value.assign(
        reinterpret_cast<const char*>(read.value()->data()),
        read.value()->size());
    return true;
}

bool readStored(
    const std::shared_ptr<RocksDBWrapper>& db,
    std::string_view key) {
    const auto read = db->get(key);
    if (!read) {
        ADD_FAILURE() << read.error().message();
        return false;
    }
    return read.value().has_value();
}
using themis::sharding::walReplicaMarkerKey;

class TestPki {
public:
    TestPki() {
        const auto nonce =
            std::chrono::high_resolution_clock::now()
                .time_since_epoch().count();
        for (int attempt = 0; attempt < 100; ++attempt) {
            const auto candidate =
                std::filesystem::temp_directory_path() /
                ("themis_wal_mtls_" + std::to_string(nonce) + "_" +
                 std::to_string(attempt));
            std::error_code error;
            if (std::filesystem::create_directory(candidate, error)) {
                directory = candidate;
                break;
            }
        }
        if (directory.empty()) {
            return;
        }

        certificate = (directory / "identity.pem").string();
        private_key = (directory / "identity-key.pem").string();

        std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key(
            EVP_RSA_gen(2048), EVP_PKEY_free);
        std::unique_ptr<X509, decltype(&X509_free)> cert(
            X509_new(), X509_free);
        if (!key || !cert ||
            X509_set_version(cert.get(), 2) != 1 ||
            ASN1_INTEGER_set(X509_get_serialNumber(cert.get()), 1) != 1 ||
            !X509_gmtime_adj(X509_getm_notBefore(cert.get()), 0) ||
            !X509_gmtime_adj(X509_getm_notAfter(cert.get()), 3600) ||
            X509_set_pubkey(cert.get(), key.get()) != 1) {
            return;
        }

        X509_NAME* name = X509_get_subject_name(cert.get());
        if (X509_NAME_add_entry_by_txt(
                name, "CN", MBSTRING_ASC,
                reinterpret_cast<const unsigned char*>("localhost"), -1, -1,
                0) != 1 ||
            X509_set_issuer_name(cert.get(), name) != 1) {
            return;
        }

        if (!addExtension(
                cert.get(), NID_basic_constraints,
                "critical,CA:TRUE") ||
            !addExtension(
                cert.get(), NID_key_usage,
                "critical,digitalSignature,keyEncipherment,keyCertSign") ||
            !addExtension(
                cert.get(), NID_ext_key_usage,
                "serverAuth,clientAuth") ||
            !addExtension(
                cert.get(), NID_subject_alt_name,
                "DNS:localhost,IP:127.0.0.1") ||
            !X509_sign(cert.get(), key.get(), EVP_sha256())) {
            return;
        }

        std::unique_ptr<BIO, decltype(&BIO_free)> key_file(
            BIO_new_file(private_key.c_str(), "wb"), BIO_free);
        std::unique_ptr<BIO, decltype(&BIO_free)> cert_file(
            BIO_new_file(certificate.c_str(), "wb"), BIO_free);
        if (!key_file || !cert_file ||
            PEM_write_bio_PrivateKey(
                key_file.get(), key.get(), nullptr, nullptr, 0, nullptr,
                nullptr) != 1 ||
            PEM_write_bio_X509(cert_file.get(), cert.get()) != 1) {
            return;
        }

        ok = true;
    }

    ~TestPki() {
        std::error_code error;
        std::filesystem::remove_all(directory, error);
    }

    std::filesystem::path directory;
    std::string certificate;
    std::string private_key;
    bool ok = false;

private:
    static bool addExtension(
        X509* cert,
        int nid,
        const char* value) {
        X509V3_CTX context;
        X509V3_set_ctx(&context, cert, cert, nullptr, nullptr, 0);
        std::unique_ptr<X509_EXTENSION, decltype(&X509_EXTENSION_free)>
            extension(
                X509V3_EXT_conf_nid(nullptr, &context, nid, value),
                X509_EXTENSION_free);
        return extension &&
               X509_add_ext(cert, extension.get(), -1) == 1;
    }
};

class LocalMtlsWalServer {
public:
    using Observer = std::function<void(
        size_t,
        const http::request<http::string_body>&,
        const http::response<http::string_body>&)>;

    LocalMtlsWalServer(
        const TestPki& pki,
        WALApiHandler& handler,
        size_t expected_requests,
        Observer observer,
        unsigned short requested_port = 0)
        : LocalMtlsWalServer(
              pki.certificate,
              pki.private_key,
              handler,
              expected_requests,
              std::move(observer),
              requested_port) {}

    LocalMtlsWalServer(
        const std::string& certificate,
        const std::string& private_key,
        WALApiHandler& handler,
        size_t expected_requests,
        Observer observer,
        unsigned short requested_port = 0)
        : handler_(handler),
          expected_requests_(expected_requests),
          observer_(std::move(observer)),
          ssl_context_(ssl::context::tlsv13_server),
          acceptor_(ioc_) {
        ssl_context_.set_options(
            ssl::context::default_workarounds |
            ssl::context::no_sslv2 |
            ssl::context::no_sslv3 |
            ssl::context::no_tlsv1 |
            ssl::context::no_tlsv1_1 |
            ssl::context::no_tlsv1_2);
        ssl_context_.use_certificate_chain_file(certificate);
        ssl_context_.use_private_key_file(
            private_key, ssl::context::pem);
        ssl_context_.load_verify_file(certificate);
        ssl_context_.set_verify_mode(
            ssl::verify_peer | ssl::verify_fail_if_no_peer_cert);

        acceptor_.open(tcp::v4());
        acceptor_.set_option(net::socket_base::reuse_address(true));
        acceptor_.bind(tcp::endpoint(
            net::ip::make_address("127.0.0.1"), requested_port));
        acceptor_.listen();
        port_ = acceptor_.local_endpoint().port();

        worker_ = std::thread([this] {
            beginAccept();
            ioc_.run();
        });
    }

    ~LocalMtlsWalServer() {
        stop();
    }

    std::string endpoint() const {
        return "https://127.0.0.1:" + std::to_string(port_);
    }

    bool waitForRequestCount(size_t count, std::chrono::milliseconds timeout) {
        std::unique_lock<std::mutex> lock(mutex_);
        return cv_.wait_for(
            lock,
            timeout,
            [this, count] { return request_count_ >= count; });
    }

    size_t requestCount() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return request_count_;
    }

    size_t peerCertificateCount() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return peer_certificate_count_;
    }

    size_t healthRequestCount() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return health_request_count_;
    }

    std::string error() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return error_;
    }

private:
    void recordError(std::string message) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (error_.empty()) {
            error_ = std::move(message);
        }
        cv_.notify_all();
    }

    void beginAccept() {
        acceptor_.async_accept(
            [this](const beast::error_code error, tcp::socket socket) {
                if (error) {
                    if (!stopping_.load(std::memory_order_relaxed)) {
                        recordError("accept failed: " + error.message());
                    }
                    return;
                }

                serveConnection(std::move(socket));
                if (!stopping_.load(std::memory_order_relaxed) &&
                    requestCount() < expected_requests_) {
                    beginAccept();
                }
            });
    }

    void serveConnection(tcp::socket socket) {
        try {
            beast::ssl_stream<beast::tcp_stream> stream(
                std::move(socket), ssl_context_);
            beast::get_lowest_layer(stream).expires_after(
                std::chrono::seconds(5));
            stream.handshake(ssl::stream_base::server);

            X509* peer_certificate =
                SSL_get1_peer_certificate(stream.native_handle());
            if (!peer_certificate) {
                throw std::runtime_error(
                    "accepted TLS connection without a peer certificate");
            }
            X509_free(peer_certificate);

            beast::flat_buffer buffer;
            http::request<http::string_body> request;
            http::read(stream, buffer, request);
            bool health_request = false;
            http::response<http::string_body> response;
            if (request.method() == http::verb::get &&
                request.target() == "/api/v1/wal/capabilities") {
                health_request = true;
                response = handler_.handleCapabilities(request);
            } else {
                response = handler_.handleApply(request);
            }

            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (health_request) {
                    ++health_request_count_;
                } else {
                    ++peer_certificate_count_;
                    const size_t request_number = request_count_ + 1;
                    observer_(request_number, request, response);
                    request_count_ = request_number;
                }
                cv_.notify_all();
            }

            beast::get_lowest_layer(stream).expires_after(
                std::chrono::seconds(5));
            http::write(stream, response);
            beast::error_code shutdown_error;
            stream.shutdown(shutdown_error);
        } catch (const std::exception& exception) {
            recordError(
                std::string("TLS WAL request failed: ") +
                exception.what());
            stopping_.store(true, std::memory_order_relaxed);
            beast::error_code error;
            acceptor_.close(error);
        }
    }

    void stop() {
        stopping_.store(true, std::memory_order_relaxed);
        beast::error_code error;
        acceptor_.cancel(error);
        acceptor_.close(error);
        ioc_.stop();
        if (worker_.joinable()) {
            worker_.join();
        }
    }

    WALApiHandler& handler_;
    size_t expected_requests_;
    Observer observer_;
    net::io_context ioc_;
    ssl::context ssl_context_;
    tcp::acceptor acceptor_;
    unsigned short port_ = 0;
    std::atomic<bool> stopping_{false};
    std::thread worker_;
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    size_t request_count_ = 0;
    size_t health_request_count_ = 0;
    size_t peer_certificate_count_ = 0;
    std::string error_;
};

#if defined(_WIN32)
constexpr const char* kReceiverCrashChild =
    "THEMIS_TEST_WAL_RECEIVER_CRASH_CHILD";
constexpr const char* kReceiverCrashDb =
    "THEMIS_TEST_WAL_RECEIVER_CRASH_DB";
constexpr const char* kReceiverCrashCertificate =
    "THEMIS_TEST_WAL_RECEIVER_CRASH_CERT";
constexpr const char* kReceiverCrashKey =
    "THEMIS_TEST_WAL_RECEIVER_CRASH_KEY";
constexpr const char* kReceiverCrashReady =
    "THEMIS_TEST_WAL_RECEIVER_CRASH_READY";
constexpr const char* kReceiverCrashCommitted =
    "THEMIS_TEST_WAL_RECEIVER_CRASH_COMMITTED";
constexpr const char* kReceiverCrashReplica =
    "THEMIS_TEST_WAL_RECEIVER_CRASH_REPLICA";
constexpr const char* kReceiverCrashPrimary =
    "THEMIS_TEST_WAL_RECEIVER_CRASH_PRIMARY";
constexpr const char* kSenderAckCrashChild =
    "THEMIS_TEST_WAL_SENDER_ACK_CRASH_CHILD";
constexpr const char* kSenderAckCrashWal =
    "THEMIS_TEST_WAL_SENDER_ACK_CRASH_WAL";
constexpr const char* kSenderAckCrashEndpoint =
    "THEMIS_TEST_WAL_SENDER_ACK_CRASH_ENDPOINT";
constexpr const char* kSenderAckCrashCertificate =
    "THEMIS_TEST_WAL_SENDER_ACK_CRASH_CERT";
constexpr const char* kSenderAckCrashKey =
    "THEMIS_TEST_WAL_SENDER_ACK_CRASH_KEY";
constexpr const char* kSenderAckCrashMarker =
    "THEMIS_TEST_WAL_PAUSE_AFTER_ACK";
constexpr const char* kSenderAckCrashPrimary =
    "THEMIS_TEST_WAL_SENDER_ACK_CRASH_PRIMARY";
constexpr const char* kSenderAckCrashReplica =
    "THEMIS_TEST_WAL_SENDER_ACK_CRASH_REPLICA";

class ScopedEnvVar {
public:
    ScopedEnvVar(const char* name, std::string value)
        : name_(name) {
        if (const char* previous = std::getenv(name)) {
            previous_ = previous;
        }
        if (::_putenv_s(name, value.c_str()) != 0) {
            throw std::runtime_error(
                "could not set receiver crash test environment");
        }
    }

    ~ScopedEnvVar() {
        (void)::_putenv_s(
            name_, previous_ ? previous_->c_str() : "");
    }

    ScopedEnvVar(const ScopedEnvVar&) = delete;
    ScopedEnvVar& operator=(const ScopedEnvVar&) = delete;

private:
    const char* name_;
    std::optional<std::string> previous_;
};

[[nodiscard]] std::wstring wideFromUtf8(const std::string& value) {
    const int length = ::MultiByteToWideChar(
        CP_UTF8, 0, value.data(), static_cast<int>(value.size()),
        nullptr, 0);
    if (length <= 0) {
        throw std::runtime_error("could not convert receiver crash argument");
    }
    std::wstring converted(static_cast<size_t>(length), L'\0');
    if (::MultiByteToWideChar(
            CP_UTF8, 0, value.data(), static_cast<int>(value.size()),
            converted.data(), length) != length) {
        throw std::runtime_error("could not convert receiver crash argument");
    }
    return converted;
}

[[nodiscard]] std::wstring quoteCommandLineArgument(
    const std::string& value) {
    const auto wide = wideFromUtf8(value);
    if (wide.find_first_of(L" \t\r\n\v\"") == std::wstring::npos) {
        return wide;
    }
    std::wstring quoted = L"\"";
    size_t slashes = 0;
    for (const wchar_t ch : wide) {
        if (ch == L'\\') {
            ++slashes;
        } else if (ch == L'"') {
            quoted.append(slashes * 2 + 1, L'\\');
            quoted.push_back(L'"');
            slashes = 0;
        } else {
            quoted.append(slashes, L'\\');
            quoted.push_back(ch);
            slashes = 0;
        }
    }
    quoted.append(slashes * 2, L'\\');
    quoted.push_back(L'"');
    return quoted;
}

[[nodiscard]] std::string currentExecutablePath() {
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        const DWORD length = ::GetModuleFileNameW(
            nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (length == 0) {
            throw std::runtime_error(
                "could not resolve receiver crash test executable");
        }
        if (length < path.size() - 1) {
            path.resize(length);
            const int bytes = ::WideCharToMultiByte(
                CP_UTF8, 0, path.data(), static_cast<int>(path.size()),
                nullptr, 0, nullptr, nullptr);
            std::string utf8(static_cast<size_t>(bytes), '\0');
            if (::WideCharToMultiByte(
                    CP_UTF8, 0, path.data(), static_cast<int>(path.size()),
                    utf8.data(), bytes, nullptr, nullptr) != bytes) {
                throw std::runtime_error(
                    "could not encode receiver crash test executable");
            }
            return utf8;
        }
        path.resize(path.size() * 2);
    }
}

void writeTextFile(
    const std::filesystem::path& path,
    std::string_view value) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(value.data(), static_cast<std::streamsize>(value.size()));
    file.flush();
    if (!file) {
        throw std::runtime_error(
            "could not publish receiver crash marker");
    }
}

[[nodiscard]] std::string readTextFile(
    const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    std::ostringstream contents;
    contents << file.rdbuf();
    return contents.str();
}

[[nodiscard]] bool waitForFile(
    const std::filesystem::path& path,
    std::chrono::seconds timeout = std::chrono::seconds(30)) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        std::error_code error;
        if (std::filesystem::exists(path, error)) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

class ReceiverCrashChild {
public:
    explicit ReceiverCrashChild(
        std::string test_name =
            "WalHttpTransportTest."
            "ReceiverCommitBeforeAckSurvivesProcessTermination")
        : executable_(currentExecutablePath()) {
        std::wstring command = quoteCommandLineArgument(executable_) +
            L" --gtest_filter=" + quoteCommandLineArgument(test_name);
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION process{};
        const auto wide_executable = wideFromUtf8(executable_);
        if (!::CreateProcessW(
                wide_executable.c_str(), command.data(), nullptr, nullptr,
                FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                &startup, &process)) {
            throw std::runtime_error(
                "could not create receiver crash child: " +
                std::to_string(::GetLastError()));
        }
        process_ = process.hProcess;
        ::CloseHandle(process.hThread);
    }

    ReceiverCrashChild(const ReceiverCrashChild&) = delete;
    ReceiverCrashChild& operator=(const ReceiverCrashChild&) = delete;

    ~ReceiverCrashChild() {
        (void)terminateAndReap();
    }

    [[nodiscard]] bool waitFor(
        const std::filesystem::path& marker) const {
        const auto deadline =
            std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while (std::chrono::steady_clock::now() < deadline) {
            std::error_code error;
            if (std::filesystem::exists(marker, error) &&
                std::filesystem::file_size(marker, error) > 0) {
                return true;
            }
            DWORD exit_code = STILL_ACTIVE;
            if (!::GetExitCodeProcess(process_, &exit_code) ||
                exit_code != STILL_ACTIVE) {
                return false;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return false;
    }

    [[nodiscard]] bool terminateAndReap() {
        if (!process_) {
            return true;
        }
        DWORD exit_code = STILL_ACTIVE;
        if (::GetExitCodeProcess(process_, &exit_code) &&
            exit_code == STILL_ACTIVE &&
            !::TerminateProcess(process_, 0xDEADBEEF)) {
            return false;
        }
        if (::WaitForSingleObject(process_, 10'000) != WAIT_OBJECT_0) {
            return false;
        }
        const bool terminated =
            ::GetExitCodeProcess(process_, &exit_code) &&
            exit_code == static_cast<DWORD>(0xDEADBEEF);
        ::CloseHandle(process_);
        process_ = nullptr;
        return terminated;
    }

private:
    std::string executable_;
    HANDLE process_ = nullptr;
};

[[noreturn]] void runReceiverCrashChild() {
    const auto required = [](const char* name) {
        const char* value = std::getenv(name);
        if (!value || value[0] == '\0') {
            throw std::runtime_error(
                std::string("receiver crash child is missing ") + name);
        }
        return std::string(value);
    };

    const auto db_path = required(kReceiverCrashDb);
    const auto certificate = required(kReceiverCrashCertificate);
    const auto private_key = required(kReceiverCrashKey);
    const auto ready_marker =
        std::filesystem::path(required(kReceiverCrashReady));
    const auto committed_marker =
        std::filesystem::path(required(kReceiverCrashCommitted));

    RocksDBWrapper::Config db_config;
    db_config.db_path = db_path;
    db_config.enable_wal = true;
    db_config.enable_blobdb = false;
    db_config.enable_statistics = false;
    auto db = std::make_shared<RocksDBWrapper>(db_config);
    if (!db->open()) {
        throw std::runtime_error("receiver crash child could not open RocksDB");
    }
    auto indexes = std::make_shared<SecondaryIndexManager>(*db);
    auto graph = std::make_shared<themis::GraphIndexManager>(*db);
    if (!indexes->createIndex(
            "receiver_crash_users", "email").ok) {
        throw std::runtime_error(
            "receiver crash child could not create secondary index");
    }
    WALApplierConfig applier_config;
    applier_config.replica_id = "receiver-crash-child";
    applier_config.expected_source_id =
        required(kReceiverCrashPrimary);
    applier_config.expected_source_epoch = 1;
    applier_config.max_apply_retries = 1;
    auto applier = std::make_shared<WALApplier>(applier_config);
    applier->setSourceAwareApplyHandler(
        makeProductionReplicaApplyHandler(db, indexes, graph));
    applier->setSourceAwareBatchApplyHandler(
        makeProductionReplicaBatchApplyHandler(db, indexes, graph));
    auto handler = std::make_unique<WALApiHandler>(
        db, applier, nullptr, nullptr, nullptr, "", "",
        required(kReceiverCrashReplica),
        required(kReceiverCrashPrimary),
        1);

    LocalMtlsWalServer server(
        certificate,
        private_key,
        *handler,
        1,
        [committed_marker](
            size_t,
            const http::request<http::string_body>&,
            const http::response<http::string_body>& response) {
            writeTextFile(
                committed_marker,
                std::to_string(static_cast<unsigned>(response.result_int())));
            ::Sleep(INFINITE);
        });
    if (!server.error().empty()) {
        throw std::runtime_error(server.error());
    }
    writeTextFile(ready_marker, server.endpoint());
    for (;;) {
        ::Sleep(INFINITE);
    }
}

[[noreturn]] void runSenderAckCrashChild() {
    const auto required = [](const char* name) {
        const char* value = std::getenv(name);
        if (!value || value[0] == '\0') {
            throw std::runtime_error(
                std::string("sender ACK crash child is missing ") + name);
        }
        return std::string(value);
    };

    WALManagerConfig wal_config;
    wal_config.wal_directory = required(kSenderAckCrashWal);
    wal_config.sync_on_write = true;
    auto wal = std::make_shared<WALManager>(wal_config);

    WALShipperConfig shipper_config;
    shipper_config.primary_id = required(kSenderAckCrashPrimary);
    shipper_config.batch_size = 10;
    shipper_config.ship_interval_ms = 20;
    shipper_config.cert_path = required(kSenderAckCrashCertificate);
    shipper_config.key_path = required(kSenderAckCrashKey);
    shipper_config.ca_cert_path = shipper_config.cert_path;
    shipper_config.verify_hostname = true;
    shipper_config.compression =
        WALShipperConfig::CompressionType::None;
    auto shipper = std::make_shared<WALShipper>(wal, shipper_config);
    shipper->addReplica(
        required(kSenderAckCrashReplica),
        required(kSenderAckCrashEndpoint));
    std::string readiness_error;
    if (!shipper->verifyReplicaReadiness(readiness_error)) {
        throw std::runtime_error(
            "sender crash child replica is not ready: " + readiness_error);
    }
    shipper->start();

    for (;;) {
        ::Sleep(INFINITE);
    }
}
#endif

class WalHttpTransportTest : public ::testing::Test {
protected:
    void SetUp() override {
        const auto unique = std::chrono::high_resolution_clock::now()
                                .time_since_epoch().count();
        const auto base = std::filesystem::temp_directory_path();
        for (int attempt = 0; attempt < 100; ++attempt) {
            db_path_ = base / ("themis_wal_http_transport_" +
                               std::to_string(unique) + "_" +
                               std::to_string(attempt));
            std::error_code error;
            if (std::filesystem::create_directory(db_path_, error)) {
                break;
            }
            db_path_.clear();
        }
        ASSERT_FALSE(db_path_.empty());

        RocksDBWrapper::Config config;
        config.db_path = db_path_.string();
        config.enable_wal = true;
        config.enable_blobdb = false;
        config.enable_statistics = false;
        db_ = std::make_shared<RocksDBWrapper>(config);
        ASSERT_TRUE(db_->open());

        WALApplierConfig applier_config;
        applier_config.replica_id = "http-test-replica";
        applier_config.max_apply_retries = 1;
        applier_ = std::make_shared<WALApplier>(applier_config);
        applier_->setSourceAwareApplyHandler(
            [this](
                const WALEntry& entry,
                std::string_view source_id,
                uint64_t source_epoch) {
                return applyReplicaEntryToRocksDB(
                    *db_, entry, source_id, source_epoch);
            });
        handler_ = std::make_unique<WALApiHandler>(
            db_, applier_, nullptr, nullptr, nullptr, "", "",
            "http-test-replica");
    }

    void configureReplicaId(
        std::string_view replica_id,
        std::string_view source_id,
        uint64_t source_epoch = 1) {
        handler_ = std::make_unique<WALApiHandler>(
            db_, applier_, nullptr, nullptr, nullptr, "", "",
            std::string(replica_id),
            std::string(source_id),
            source_epoch);
    }

    void TearDown() override {
        handler_.reset();
        applier_.reset();
        db_.reset();
        std::error_code error;
        if (!db_path_.empty()) {
            std::filesystem::remove_all(db_path_, error);
        }
    }

    http::response<http::string_body> post(const nlohmann::json& body) {
        http::request<http::string_body> request{
            http::verb::post, "/api/v1/wal/apply", 11};
        request.set(http::field::content_type, "application/json");
        request.body() = body.dump();
        request.prepare_payload();
        return handler_->handleApply(request);
    }

    std::filesystem::path db_path_;
    std::shared_ptr<RocksDBWrapper> db_;
    std::shared_ptr<WALApplier> applier_;
    std::unique_ptr<WALApiHandler> handler_;
};

TEST_F(WalHttpTransportTest, CompressedShipperRequestReachesRocksDB) {
    WALEntry entry;
    entry.lsn = LSN(1, 1);
    entry.type = WALEntryType::INSERT;
    entry.data = {
        {"representation", "raw-kv-v1"},
        {"key", "http:replica:key"},
        {"value", std::string(2048, 'z')},
    };

    nlohmann::json request;
    std::string error;
    ASSERT_TRUE(themis::sharding::detail::buildTransportRequest(
        {entry}, "primary-http", 1,
        WALShipperConfig::CompressionType::Zstd, 3,
        request, error)) << error;
    request["replica_id"] = "http-test-replica";
    ASSERT_EQ(request["compression"], "zstd");

    const auto response = post(request);
    EXPECT_EQ(response.result(), http::status::ok) << response.body();
    const auto acknowledgement = nlohmann::json::parse(response.body());
    EXPECT_EQ(acknowledgement["success"], true);
    EXPECT_EQ(acknowledgement["entries_applied"], 1u);
    EXPECT_EQ(acknowledgement["last_applied_lsn"], "1/1");
    EXPECT_EQ(handler_->getApplySuccessCount(), 1u);
    EXPECT_EQ(handler_->getApplyFailCount(), 0u);
    EXPECT_EQ(applier_->getCurrentLSN(), LSN(1, 1));

    std::string value;
    std::string marker;
    ASSERT_TRUE(readStored(db_, "http:replica:key", value));
    EXPECT_EQ(nlohmann::json::parse(value), entry.data["value"]);
    ASSERT_TRUE(readStored(db_, 
        walReplicaMarkerKey("primary-http", entry.lsn), marker));
    std::string cursor;
    ASSERT_TRUE(readStored(db_, std::string(kWalReplicaCursorKey), cursor));
    EXPECT_EQ(nlohmann::json::parse(cursor)["source_id"], "primary-http");
    EXPECT_EQ(nlohmann::json::parse(cursor)["lsn"], "1/1");
}

TEST_F(WalHttpTransportTest, HttpApplyAcceptsGraphV1AndAdvertisesCapability) {
    auto indexes =
        std::make_shared<SecondaryIndexManager>(*db_);
    auto graph =
        std::make_shared<themis::GraphIndexManager>(*db_);
    applier_->setSourceAwareApplyHandler(
        makeProductionReplicaApplyHandler(db_, indexes, graph));
    applier_->setSourceAwareBatchApplyHandler(
        makeProductionReplicaBatchApplyHandler(
            db_, indexes, graph));

    WALEntry entry;
    entry.lsn = LSN(1, 1);
    entry.type = WALEntryType::INSERT;
    entry.transaction_id = "http-graph";
    entry.data = {
        {"representation", "graph-v1"},
        {"graph_id", "default"},
        {"object_type", "edge"},
        {"object_id", "http-edge"},
        {"entity", {
            {"id", "http-edge"},
            {"_from", "http-a"},
            {"_to", "http-b"}
        }},
    };
    nlohmann::json request;
    std::string error;
    ASSERT_TRUE(themis::sharding::detail::buildTransportRequest(
        {entry}, "primary-http-graph", 1,
        WALShipperConfig::CompressionType::None, 3,
        request, error)) << error;
    request["replica_id"] = "http-test-replica";
    const auto response = post(request);
    ASSERT_EQ(response.result(), http::status::ok) << response.body();
    EXPECT_TRUE(readStored(db_, "edge:http-edge"));
    EXPECT_TRUE(readStored(db_, "graph:out:http-a:http-edge"));
    EXPECT_TRUE(readStored(db_, "graph:in:http-b:http-edge"));

    http::request<http::string_body> capabilities_request{
        http::verb::get, "/api/v1/wal/capabilities", 11};
    const auto capabilities =
        handler_->handleCapabilities(capabilities_request);
    ASSERT_EQ(capabilities.result(), http::status::ok);
    const auto body = nlohmann::json::parse(capabilities.body());
    EXPECT_NE(
        std::find(
            body.at("representations").begin(),
            body.at("representations").end(),
            "graph-v1"),
        body.at("representations").end());
}

TEST_F(WalHttpTransportTest, ReplicaReadinessRequiresPositiveMtlsHealth) {
    TestPki pki;
    configureReplicaId(
        "readiness-replica", "primary-readiness");
    LocalMtlsWalServer server(
        pki,
        *handler_,
        1,
        [](size_t request_number,
           const http::request<http::string_body>& request,
           const http::response<http::string_body>&) {
            EXPECT_EQ(request_number, 1u);
            EXPECT_EQ(request.method(), http::verb::get);
            EXPECT_EQ(
                request.target(),
                "/api/v1/wal/capabilities");
        });
    ASSERT_TRUE(server.error().empty()) << server.error();

    WALManagerConfig wal_config;
    wal_config.wal_directory =
        (db_path_ / "readiness-wal").string();
    auto wal = std::make_shared<WALManager>(wal_config);
    WALShipperConfig shipper_config;
    shipper_config.primary_id = "primary-readiness";
    shipper_config.cert_path = pki.certificate;
    shipper_config.key_path = pki.private_key;
    shipper_config.ca_cert_path = pki.certificate;
    shipper_config.verify_hostname = true;
    auto shipper = std::make_shared<WALShipper>(wal, shipper_config);
    shipper->addReplica("readiness-replica", server.endpoint());

    std::string error;
    ASSERT_TRUE(shipper->verifyReplicaReadiness(error)) << error;
    const auto replicas = shipper->getReplicaInfo();
    ASSERT_EQ(replicas.size(), 1u);
    EXPECT_TRUE(replicas.front().is_healthy);
    EXPECT_TRUE(replicas.front().last_error.empty());
    EXPECT_EQ(server.healthRequestCount(), 1u);
    EXPECT_EQ(server.requestCount(), 0u);
}

TEST_F(WalHttpTransportTest, MtlsInitializationFailureNeverReportsReady) {
    themis::sharding::MTLSClient::Config config;
    config.cert_path = "missing-client-cert.pem";
    config.key_path = "missing-client-key.pem";
    config.ca_cert_path = "missing-ca.pem";
    config.use_connection_pool = false;
    themis::sharding::MTLSClient client(config);
    EXPECT_FALSE(client.isReady());
}

TEST_F(WalHttpTransportTest, ReadinessRejectsDifferentSourceAuthority) {
    TestPki pki;
    configureReplicaId(
        "readiness-mismatch-replica",
        "different-primary");
    LocalMtlsWalServer server(
        pki,
        *handler_,
        1,
        [](size_t,
           const http::request<http::string_body>&,
           const http::response<http::string_body>&) {});
    ASSERT_TRUE(server.error().empty()) << server.error();

    WALManagerConfig wal_config;
    wal_config.wal_directory =
        (db_path_ / "readiness-mismatch-wal").string();
    auto wal = std::make_shared<WALManager>(wal_config);
    WALShipperConfig shipper_config;
    shipper_config.primary_id = "primary-readiness";
    shipper_config.cert_path = pki.certificate;
    shipper_config.key_path = pki.private_key;
    shipper_config.ca_cert_path = pki.certificate;
    auto shipper = std::make_shared<WALShipper>(wal, shipper_config);
    shipper->addReplica(
        "readiness-mismatch-replica", server.endpoint());

    std::string error;
    EXPECT_FALSE(shipper->verifyReplicaReadiness(error));
    EXPECT_NE(error.find("did not confirm"), std::string::npos);
}

TEST_F(WalHttpTransportTest, AmbiguousWireFailsBeforeStorageMutation) {
    WALEntry entry;
    entry.lsn = LSN(1, 1);
    entry.type = WALEntryType::INSERT;
    entry.data = {
        {"representation", "raw-kv-v1"},
        {"key", "http:must-not-exist"},
        {"value", std::string(2048, 'q')},
    };

    nlohmann::json request;
    std::string error;
    ASSERT_TRUE(themis::sharding::detail::buildTransportRequest(
        {entry}, "primary-http", 1,
        WALShipperConfig::CompressionType::Zstd, 3,
        request, error)) << error;
    request["replica_id"] = "http-test-replica";
    request["entries"] = nlohmann::json::array();

    const auto response = post(request);
    EXPECT_EQ(response.result(), http::status::bad_request);
    EXPECT_EQ(handler_->getApplySuccessCount(), 0u);
    EXPECT_EQ(handler_->getApplyFailCount(), 0u);
    EXPECT_EQ(applier_->getCurrentLSN(), LSN(0, 0));

    std::string value;
    EXPECT_FALSE(readStored(db_, "http:must-not-exist", value));
    EXPECT_FALSE(readStored(db_, 
        walReplicaMarkerKey("primary-http", entry.lsn), value));
    EXPECT_FALSE(readStored(db_, std::string(kWalReplicaCursorKey), value));
    EXPECT_TRUE(applier_->getSourceId().empty());
}

TEST_F(WalHttpTransportTest, MissingOrInvalidPrimaryIdFailsBeforeMutation) {
    WALEntry entry;
    entry.lsn = LSN(1, 1);
    entry.type = WALEntryType::INSERT;
    entry.data = {
        {"representation", "raw-kv-v1"},
        {"key", "http:invalid-source"},
        {"value", "must-not-exist"},
    };

    nlohmann::json request = {
        {"primary_id", "primary-http"},
        {"source_epoch", 1u},
        {"entries", {
            {
                {"lsn", entry.lsn.toString()},
                {"type", static_cast<uint64_t>(entry.type)},
                {"timestamp", entry.timestamp},
                {"transaction_id", entry.transaction_id},
                {"data", entry.data},
            }
        }},
    };

    for (const auto& invalid_source :
         std::vector<nlohmann::json>{nullptr, 17, std::string{}}) {
        nlohmann::json invalid_request = request;
        if (invalid_source.is_null()) {
            invalid_request.erase("primary_id");
        } else {
            invalid_request["primary_id"] = invalid_source;
        }
        const auto response = post(invalid_request);
        EXPECT_EQ(response.result(), http::status::bad_request)
            << response.body();
    }

    EXPECT_EQ(handler_->getApplySuccessCount(), 0u);
    EXPECT_EQ(handler_->getApplyFailCount(), 0u);
    EXPECT_EQ(applier_->getCurrentLSN(), LSN(0, 0));
    EXPECT_TRUE(applier_->getSourceId().empty());
    std::string value;
    EXPECT_FALSE(readStored(db_, "http:invalid-source", value));
    EXPECT_FALSE(readStored(db_, 
        walReplicaMarkerKey("17", entry.lsn), value));
    EXPECT_FALSE(readStored(db_, std::string(kWalReplicaCursorKey), value));
}

TEST_F(WalHttpTransportTest, MissingOrInvalidSourceEpochFailsBeforeMutation) {
    const nlohmann::json request = {
        {"primary_id", "primary-http"},
        {"source_epoch", 1u},
        {"entries", {{
            {"lsn", "1/1"},
            {"type", static_cast<uint64_t>(WALEntryType::INSERT)},
            {"data", {
                {"representation", "raw-kv-v1"},
                {"key", "http:invalid-epoch"},
                {"value", "must-not-exist"}
            }}
        }}}
    };

    for (const auto& invalid_epoch :
         std::vector<nlohmann::json>{nullptr, 0, -1, "1"}) {
        auto invalid_request = request;
        if (invalid_epoch.is_null()) {
            invalid_request.erase("source_epoch");
        } else {
            invalid_request["source_epoch"] = invalid_epoch;
        }
        const auto response = post(invalid_request);
        EXPECT_EQ(response.result(), http::status::bad_request)
            << response.body();
    }

    EXPECT_EQ(applier_->getCurrentLSN(), LSN(0, 0));
    EXPECT_TRUE(applier_->getSourceId().empty());
    std::string value;
    EXPECT_FALSE(readStored(db_, "http:invalid-epoch", value));
    EXPECT_FALSE(readStored(db_, std::string(kWalReplicaCursorKey), value));
}

TEST_F(WalHttpTransportTest, RejectsMissingMalformedAndNoncanonicalLsn) {
    const nlohmann::json valid_entry = {
        {"lsn", "1/1"},
        {"type", static_cast<uint64_t>(WALEntryType::INSERT)},
        {"timestamp", 1},
        {"transaction_id", ""},
        {"data", {
            {"representation", "raw-kv-v1"},
            {"key", "http:invalid-lsn"},
            {"value", "must-not-exist"},
        }},
    };
    nlohmann::json missing = valid_entry;
    missing.erase("lsn");
    std::vector<nlohmann::json> cases = {
        nullptr,
        "",
        "not-an-lsn",
        "1",
        "1/",
        "/1",
        "1/1/2",
        "01/1",
        "1/01",
        "+1/1",
        "1/-1",
        "0/0",
        "1/0",
        "18446744073709551615/1",
    };
    for (const auto& invalid_lsn : cases) {
        nlohmann::json entry = valid_entry;
        entry["lsn"] = invalid_lsn;
        const nlohmann::json request = {
            {"primary_id", "primary-http"},
            {"source_epoch", 1u},
            {"compression", "none"},
            {"entries", nlohmann::json::array({entry})},
        };
        EXPECT_EQ(
            post(request).result(), http::status::bad_request)
            << invalid_lsn.dump();
    }
    nlohmann::json missing_request = {
        {"primary_id", "primary-http"},
        {"source_epoch", 1u},
        {"compression", "none"},
        {"entries", nlohmann::json::array({missing})},
    };
    EXPECT_EQ(
        post(missing_request).result(), http::status::bad_request);

    EXPECT_EQ(applier_->getCurrentLSN(), LSN(0, 0));
    EXPECT_TRUE(applier_->getSourceId().empty());
    std::string stored;
    EXPECT_FALSE(readStored(db_, "http:invalid-lsn", stored));
    EXPECT_FALSE(readStored(db_, 
        walReplicaMarkerKey("primary-http", LSN(1, 1)), stored));
    EXPECT_FALSE(readStored(db_, std::string(kWalReplicaCursorKey), stored));
}

TEST_F(WalHttpTransportTest, RejectsUnknownAndUnsupportedTypes) {
    const std::vector<nlohmann::json> invalid_types = {
        nullptr,
        "1",
        1.5,
        -1,
        0,
        4,
        9,
        10,
    };
    for (const auto& type : invalid_types) {
        const nlohmann::json request = {
            {"primary_id", "primary-http"},
            {"source_epoch", 1u},
            {"compression", "none"},
            {"entries", nlohmann::json::array({{
                {"lsn", "1/1"},
                {"type", type},
                {"timestamp", 1},
                {"transaction_id", ""},
                {"data", {
                    {"representation", "raw-kv-v1"},
                    {"key", "http:invalid-type"},
                    {"value", "must-not-exist"},
                }},
            }})},
        };
        EXPECT_EQ(
            post(request).result(), http::status::bad_request)
            << type.dump();
    }

    std::string stored;
    EXPECT_FALSE(readStored(db_, "http:invalid-type", stored));
    EXPECT_FALSE(readStored(db_, 
        walReplicaMarkerKey("primary-http", LSN(1, 1)), stored));
    EXPECT_FALSE(readStored(db_, std::string(kWalReplicaCursorKey), stored));
}

TEST_F(
    WalHttpTransportTest,
    RejectsMissingUnsupportedAndMalformedRepresentations) {
    const std::vector<nlohmann::json> invalid_data = {
        {{"key", "http:unrepresented"},
         {"value", "must-not-exist"}},
        {{"representation", "graph-v1"},
         {"key", "http:graph"},
         {"value", "must-not-exist"}},
        {{"representation", "raw-kv-v1"},
         {"key", ""},
         {"value", "must-not-exist"}},
        {{"representation", "raw-kv-v1"},
         {"key", "http:unknown-field"},
         {"value", "must-not-exist"},
         {"extra", true}},
        {{"representation", "entity-v1"},
         {"collection", ""},
         {"primary_key", "missing-collection"},
         {"entity_version", 1u},
         {"entity", {{"field", "value"}}}},
        {{"representation", "entity-v1"},
         {"collection", "http_users"},
         {"primary_key", "missing-version"},
         {"entity", {{"field", "value"}}}},
    };
    for (const auto& data : invalid_data) {
        const nlohmann::json request = {
            {"primary_id", "primary-http"},
            {"source_epoch", 1u},
            {"compression", "none"},
            {"entries", nlohmann::json::array({{
                {"lsn", "1/1"},
                {"type", 1},
                {"data", data},
            }})},
        };
        EXPECT_EQ(
            post(request).result(), http::status::bad_request)
            << data.dump();
    }

    std::string stored;
    for (const std::string key : {
             "http:unrepresented",
             "http:graph",
             "http:unknown-field"}) {
        EXPECT_FALSE(readStored(db_, key, stored));
    }
    EXPECT_FALSE(readStored(db_, 
        walReplicaMarkerKey("primary-http", LSN(1, 1)), stored));
    EXPECT_FALSE(readStored(db_, std::string(kWalReplicaCursorKey), stored));
}

TEST_F(
    WalHttpTransportTest,
    EntityBatchFailureLeavesNoReceiverPrefix) {
    auto indexes = std::make_shared<SecondaryIndexManager>(*db_);
    ASSERT_TRUE(indexes->createIndex("http_users", "email", true).ok);
    ASSERT_TRUE(indexes->put(
        "http_users",
        themis::BaseEntity::fromFields(
            "existing", {{"email", "taken@example.test"}})).ok);
    applier_->setSourceAwareBatchApplyHandler(
        makeProductionReplicaBatchApplyHandler(
            db_, indexes,
            std::make_shared<themis::GraphIndexManager>(*db_)));

    WALEntry first;
    first.lsn = LSN(1, 1);
    first.type = WALEntryType::INSERT;
    first.data = {
        {"representation", "entity-v1"},
        {"collection", "http_users"},
        {"primary_key", "first"},
        {"entity_version", 1u},
        {"entity", {
            {"primary_key", "first"},
            {"email", "free@example.test"}
        }},
        {"batch_id", "transaction-http-1"},
        {"batch_index", 0u},
        {"batch_size", 2u},
    };
    WALEntry second = first;
    second.lsn = LSN(1, 2);
    second.data["primary_key"] = "second";
    second.data["entity"]["primary_key"] = "second";
    second.data["entity"]["email"] = "taken@example.test";
    second.data["batch_index"] = 1u;

    nlohmann::json request;
    std::string error;
    ASSERT_TRUE(themis::sharding::detail::buildTransportRequest(
        {first}, "primary-http-atomic", 1,
        WALShipperConfig::CompressionType::None, 3,
        request, error)) << error;
    request["replica_id"] = "http-test-replica";
    EXPECT_EQ(
        post(request).result(),
        http::status::internal_server_error);
    EXPECT_EQ(applier_->getCurrentLSN(), LSN(0, 0));

    request.clear();
    ASSERT_TRUE(themis::sharding::detail::buildTransportRequest(
        {first, second}, "primary-http-atomic", 1,
        WALShipperConfig::CompressionType::None, 3,
        request, error)) << error;
    request["replica_id"] = "http-test-replica";

    const auto response = post(request);
    EXPECT_EQ(
        response.result(),
        http::status::internal_server_error);
    EXPECT_EQ(applier_->getCurrentLSN(), LSN(0, 0));
    std::string value;
    EXPECT_FALSE(readStored(db_, 
        themis::KeySchema::makeRelationalKey(
            "http_users", "first"),
        value));
    EXPECT_FALSE(readStored(db_, 
        themis::KeySchema::makeRelationalKey(
            "http_users", "second"),
        value));
    EXPECT_TRUE(indexes->scanKeysEqual(
        "http_users", "email", "free@example.test").second.empty());
    EXPECT_FALSE(readStored(db_, 
        walReplicaMarkerKey("primary-http-atomic", first.lsn), value));
    EXPECT_FALSE(readStored(db_, 
        walReplicaMarkerKey("primary-http-atomic", second.lsn), value));
    EXPECT_FALSE(readStored(db_, 
        std::string(kWalReplicaCursorKey), value));
}

TEST_F(WalHttpTransportTest, PartialBatchRetryAppliesOnlyMissingSuffix) {
    WALEntry first;
    first.lsn = LSN(1, 1);
    first.type = WALEntryType::INSERT;
    first.data = {
        {"representation", "raw-kv-v1"},
        {"key", "http:partial:first"},
        {"value", "first"},
    };
    WALEntry second;
    second.lsn = LSN(1, 2);
    second.type = WALEntryType::INSERT;
    second.data = {
        {"representation", "raw-kv-v1"},
        {"key", "http:partial:second"},
        {"value", "second"},
    };

    bool fail_second_once = true;
    unsigned first_apply_attempts = 0;
    unsigned second_apply_attempts = 0;
    applier_->setSourceAwareApplyHandler(
        [this, &fail_second_once, &first_apply_attempts,
         &second_apply_attempts](
            const WALEntry& entry,
            std::string_view source_id,
            uint64_t source_epoch) {
            if (entry.lsn == LSN(1, 1)) {
                ++first_apply_attempts;
            } else if (entry.lsn == LSN(1, 2)) {
                ++second_apply_attempts;
                if (fail_second_once) {
                    fail_second_once = false;
                    return false;
                }
            }
            return applyReplicaEntryToRocksDB(
                *db_, entry, source_id, source_epoch);
        });

    nlohmann::json request;
    std::string error;
    ASSERT_TRUE(themis::sharding::detail::buildTransportRequest(
        {first, second}, "primary-partial", 1,
        WALShipperConfig::CompressionType::None, 3,
        request, error)) << error;
    request["replica_id"] = "http-test-replica";

    const auto failed = post(request);
    EXPECT_EQ(failed.result(), http::status::internal_server_error);
    EXPECT_EQ(handler_->getApplyFailCount(), 1u);
    EXPECT_EQ(applier_->getCurrentLSN(), LSN(1, 1));
    EXPECT_EQ(first_apply_attempts, 1u);
    EXPECT_EQ(second_apply_attempts, 1u);

    std::string value;
    ASSERT_TRUE(readStored(db_, "http:partial:first", value));
    EXPECT_EQ(nlohmann::json::parse(value), first.data["value"]);
    EXPECT_FALSE(readStored(db_, "http:partial:second", value));
    ASSERT_TRUE(readStored(db_, 
        walReplicaMarkerKey("primary-partial", first.lsn), value));
    EXPECT_FALSE(readStored(db_, 
        walReplicaMarkerKey("primary-partial", second.lsn), value));

    const auto retried = post(request);
    EXPECT_EQ(retried.result(), http::status::ok) << retried.body();
    const auto acknowledgement = nlohmann::json::parse(retried.body());
    EXPECT_EQ(acknowledgement["entries_applied"], 2u);
    EXPECT_EQ(acknowledgement["last_applied_lsn"], "1/2");
    EXPECT_EQ(handler_->getApplySuccessCount(), 1u);
    EXPECT_EQ(applier_->getCurrentLSN(), LSN(1, 2));
    EXPECT_EQ(first_apply_attempts, 2u);
    EXPECT_EQ(second_apply_attempts, 2u);

    ASSERT_TRUE(readStored(db_, "http:partial:first", value));
    EXPECT_EQ(nlohmann::json::parse(value), first.data["value"]);
    ASSERT_TRUE(readStored(db_, "http:partial:second", value));
    EXPECT_EQ(nlohmann::json::parse(value), second.data["value"]);
    ASSERT_TRUE(readStored(db_, 
        walReplicaMarkerKey("primary-partial", second.lsn), value));
    std::string cursor;
    ASSERT_TRUE(readStored(db_, std::string(kWalReplicaCursorKey), cursor));
    EXPECT_EQ(nlohmann::json::parse(cursor)["lsn"], "1/2");
}

TEST_F(
    WalHttpTransportTest,
    WalShipperKeepsEntityTransactionGroupInOneMutualTlsRequest) {
    TestPki pki;
    ASSERT_TRUE(pki.ok) << "failed to generate the test mTLS identity";

    WALManagerConfig wal_config;
    wal_config.wal_directory =
        (pki.directory / "sender-wal").string();
    wal_config.sync_on_write = true;
    auto wal = std::make_shared<WALManager>(wal_config);

    WALEntry prefix;
    prefix.type = WALEntryType::INSERT;
    prefix.data = {
        {"representation", "raw-kv-v1"},
        {"key", "https:group:prefix"},
        {"value", "prefix"},
    };
    prefix.lsn = wal->append(prefix);

    WALEntry first;
    first.type = WALEntryType::INSERT;
    first.data = {
        {"representation", "entity-v1"},
        {"collection", "http_users"},
        {"primary_key", "group-first"},
        {"entity_version", 1u},
        {"entity", {
            {"primary_key", "group-first"},
            {"email", "group-first@example.test"}
        }},
        {"batch_id", "transaction-https-group"},
        {"batch_index", 0u},
        {"batch_size", 2u},
    };
    WALEntry second = first;
    first.lsn = wal->append(first);
    second.data["primary_key"] = "group-second";
    second.data["entity"]["primary_key"] = "group-second";
    second.data["entity"]["email"] = "group-second@example.test";
    second.data["batch_index"] = 1u;
    second.lsn = wal->append(second);

    auto indexes = std::make_shared<SecondaryIndexManager>(*db_);
    ASSERT_TRUE(indexes->createIndex("http_users", "email").ok);
    applier_->setSourceAwareBatchApplyHandler(
        makeProductionReplicaBatchApplyHandler(
            db_, indexes,
            std::make_shared<themis::GraphIndexManager>(*db_)));

    bool saw_one_complete_group = false;
    configureReplicaId(
        "group-replica", "primary-https-group");
    LocalMtlsWalServer server(
        pki,
        *handler_,
        2,
        [&saw_one_complete_group](
            size_t request_number,
            const http::request<http::string_body>& request,
            const http::response<http::string_body>&) {
            if (request_number != 2) {
                return;
            }
            EXPECT_EQ(
                request[http::field::authorization],
                "Bearer canonical-replication-test");
            nlohmann::json entries;
            std::string error;
            const auto body = nlohmann::json::parse(request.body());
            saw_one_complete_group =
                themis::sharding::detail::decodeTransportEntries(
                    body, 1024 * 1024, entries, error) &&
                entries.is_array() && entries.size() == 2u &&
                entries.at(0).at("data").at("batch_id") ==
                    "transaction-https-group" &&
                entries.at(1).at("data").at("batch_id") ==
                    "transaction-https-group";
        });
    ASSERT_TRUE(server.error().empty()) << server.error();

    WALShipperConfig shipper_config;
    shipper_config.primary_id = "primary-https-group";
    shipper_config.batch_size = 2;
    shipper_config.max_batch_bytes = 1024 * 1024;
    shipper_config.ship_interval_ms = 20;
    shipper_config.cert_path = pki.certificate;
    shipper_config.key_path = pki.private_key;
    shipper_config.ca_cert_path = pki.certificate;
    shipper_config.verify_hostname = true;
    shipper_config.authorization_header =
        "Bearer canonical-replication-test";
    shipper_config.compression =
        WALShipperConfig::CompressionType::None;
    auto shipper =
        std::make_shared<WALShipper>(wal, shipper_config);
    shipper->addReplica("group-replica", server.endpoint());
    std::string readiness_error;
    ASSERT_TRUE(shipper->verifyReplicaReadiness(readiness_error))
        << readiness_error;
    shipper->start();
    ASSERT_TRUE(server.waitForRequestCount(
        2, std::chrono::seconds(10))) << server.error();
    for (int attempt = 0; attempt < 500; ++attempt) {
        const auto replicas = shipper->getReplicaInfo();
        if (replicas.size() == 1 &&
            replicas.front().last_confirmed_lsn == second.lsn) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    shipper->stop();

    EXPECT_TRUE(saw_one_complete_group);
    EXPECT_EQ(server.requestCount(), 2u);
    const auto replicas = shipper->getReplicaInfo();
    ASSERT_EQ(replicas.size(), 1u);
    EXPECT_EQ(replicas.front().last_confirmed_lsn, second.lsn);
    std::string value;
    EXPECT_TRUE(readStored(db_, 
        themis::KeySchema::makeRelationalKey(
            "http_users", "group-first"),
        value));
    EXPECT_TRUE(readStored(db_, 
        themis::KeySchema::makeRelationalKey(
            "http_users", "group-second"),
        value));
}

TEST_F(
    WalHttpTransportTest,
    WalShipperStallsOversizedEntityTransactionGroupWithoutAckPrefix) {
    TestPki pki;
    ASSERT_TRUE(pki.ok) << "failed to generate the test mTLS identity";

    WALManagerConfig wal_config;
    wal_config.wal_directory =
        (pki.directory / "sender-wal").string();
    auto wal = std::make_shared<WALManager>(wal_config);
    for (size_t index = 0; index < 2; ++index) {
        WALEntry entry;
        entry.type = WALEntryType::INSERT;
        entry.data = {
            {"representation", "entity-v1"},
            {"collection", "http_users"},
            {"primary_key", "oversized-" + std::to_string(index)},
            {"entity_version", 1u},
            {"entity", {
                {"primary_key",
                 "oversized-" + std::to_string(index)},
                {"email", "oversized@example.test"}
            }},
            {"batch_id", "transaction-too-large"},
            {"batch_index", index},
            {"batch_size", 2u},
        };
        entry.lsn = wal->append(entry);
    }

    configureReplicaId(
        "oversized-replica", "primary-oversized");
    LocalMtlsWalServer server(
        pki,
        *handler_,
        1,
        [](size_t,
           const http::request<http::string_body>&,
           const http::response<http::string_body>&) {});
    ASSERT_TRUE(server.error().empty()) << server.error();

    WALShipperConfig shipper_config;
    shipper_config.primary_id = "primary-oversized";
    shipper_config.batch_size = 1;
    shipper_config.ship_interval_ms = 20;
    shipper_config.cert_path = pki.certificate;
    shipper_config.key_path = pki.private_key;
    shipper_config.ca_cert_path = pki.certificate;
    shipper_config.verify_hostname = true;
    auto shipper =
        std::make_shared<WALShipper>(wal, shipper_config);
    shipper->addReplica("oversized-replica", server.endpoint());
    std::string readiness_error;
    ASSERT_TRUE(shipper->verifyReplicaReadiness(readiness_error))
        << readiness_error;
    shipper->start();
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    shipper->stop();

    EXPECT_EQ(server.requestCount(), 0u);
    const auto replicas = shipper->getReplicaInfo();
    ASSERT_EQ(replicas.size(), 1u);
    EXPECT_EQ(replicas.front().last_confirmed_lsn, LSN(0, 0));
    EXPECT_NE(
        replicas.front().last_error.find(
            "exceeds configured entry limit"),
        std::string::npos);
}

TEST_F(
    WalHttpTransportTest,
    WalShipperKeepsGraphTransactionGroupAfterUnrelatedPrefix) {
    TestPki pki;
    ASSERT_TRUE(pki.ok) << "failed to generate the test mTLS identity";

    WALManagerConfig wal_config;
    wal_config.wal_directory =
        (pki.directory / "sender-wal-graph-group").string();
    wal_config.sync_on_write = true;
    auto wal = std::make_shared<WALManager>(wal_config);

    WALEntry prefix;
    prefix.type = WALEntryType::INSERT;
    prefix.data = {
        {"representation", "raw-kv-v1"},
        {"key", "https:graph-group:prefix"},
        {"value", "prefix"},
    };
    prefix.lsn = wal->append(prefix);

    std::vector<WALEntry> graph_entries;
    for (size_t index = 0; index < 2; ++index) {
        const auto edge_id =
            "graph-group-edge-" + std::to_string(index);
        WALEntry entry;
        entry.type = WALEntryType::INSERT;
        entry.data = {
            {"representation", "graph-v1"},
            {"graph_id", "default"},
            {"object_type", "edge"},
            {"object_id", edge_id},
            {"entity", {
                {"id", edge_id},
                {"_from", "node-a-" + std::to_string(index)},
                {"_to", "node-b-" + std::to_string(index)}
            }},
            {"batch_id", "transaction-https-graph-group"},
            {"batch_index", index},
            {"batch_size", 2u},
        };
        entry.lsn = wal->append(entry);
        graph_entries.push_back(std::move(entry));
    }

    applier_->setSourceAwareBatchApplyHandler(
        makeProductionReplicaBatchApplyHandler(
            db_,
            std::make_shared<SecondaryIndexManager>(*db_),
            std::make_shared<themis::GraphIndexManager>(*db_)));

    bool saw_complete_graph_group = false;
    configureReplicaId(
        "graph-group-replica", "primary-https-graph-group");
    LocalMtlsWalServer server(
        pki,
        *handler_,
        2,
        [&saw_complete_graph_group](
            size_t request_number,
            const http::request<http::string_body>& request,
            const http::response<http::string_body>&) {
            if (request_number != 2) {
                return;
            }
            nlohmann::json entries;
            std::string error;
            const auto body = nlohmann::json::parse(request.body());
            saw_complete_graph_group =
                themis::sharding::detail::decodeTransportEntries(
                    body, 1024 * 1024, entries, error) &&
                entries.is_array() && entries.size() == 2u &&
                entries.at(0).at("data").at("batch_id") ==
                    "transaction-https-graph-group" &&
                entries.at(1).at("data").at("batch_id") ==
                    "transaction-https-graph-group";
        });
    ASSERT_TRUE(server.error().empty()) << server.error();

    WALShipperConfig shipper_config;
    shipper_config.primary_id = "primary-https-graph-group";
    shipper_config.batch_size = 2;
    shipper_config.max_batch_bytes = 1024 * 1024;
    shipper_config.ship_interval_ms = 20;
    shipper_config.cert_path = pki.certificate;
    shipper_config.key_path = pki.private_key;
    shipper_config.ca_cert_path = pki.certificate;
    shipper_config.verify_hostname = true;
    shipper_config.compression =
        WALShipperConfig::CompressionType::None;
    auto shipper =
        std::make_shared<WALShipper>(wal, shipper_config);
    shipper->addReplica(
        "graph-group-replica", server.endpoint());
    std::string readiness_error;
    ASSERT_TRUE(shipper->verifyReplicaReadiness(readiness_error))
        << readiness_error;
    shipper->start();
    ASSERT_TRUE(server.waitForRequestCount(
        2, std::chrono::seconds(10))) << server.error();
    for (int attempt = 0; attempt < 500; ++attempt) {
        const auto replicas = shipper->getReplicaInfo();
        if (replicas.size() == 1 &&
            replicas.front().last_confirmed_lsn ==
                graph_entries.back().lsn) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    shipper->stop();

    EXPECT_TRUE(saw_complete_graph_group);
    const auto replicas = shipper->getReplicaInfo();
    ASSERT_EQ(replicas.size(), 1u);
    EXPECT_EQ(
        replicas.front().last_confirmed_lsn,
        graph_entries.back().lsn);
    std::string value;
    for (const auto& entry : graph_entries) {
        EXPECT_TRUE(readStored(
            db_,
            themis::KeySchema::makeGraphEdgeKey(
                entry.data.at("object_id").get<std::string>()),
            value));
    }
}

TEST_F(
    WalHttpTransportTest,
    WalShipperAutomaticallyRetriesPartialBatchOverLocalMutualTls) {
    TestPki pki;
    ASSERT_TRUE(pki.ok) << "failed to generate the test mTLS identity";

    WALManagerConfig wal_config;
    wal_config.wal_directory = (pki.directory / "sender-wal").string();
    wal_config.sync_on_write = true;
    auto wal = std::make_shared<WALManager>(wal_config);

    WALEntry first;
    first.type = WALEntryType::INSERT;
    first.data = {
        {"representation", "raw-kv-v1"},
        {"key", "https:partial:first"},
        {"value", "first"},
    };
    WALEntry second;
    second.type = WALEntryType::INSERT;
    second.data = {
        {"representation", "raw-kv-v1"},
        {"key", "https:partial:second"},
        {"value", "second"},
    };
    first.lsn = wal->append(first);
    second.lsn = wal->append(second);

    bool fail_second_once = true;
    unsigned first_apply_attempts = 0;
    unsigned second_apply_attempts = 0;
    unsigned durable_user_mutations = 0;
    applier_->setSourceAwareApplyHandler(
        [this, &fail_second_once, &first_apply_attempts,
         &second_apply_attempts, &durable_user_mutations](
            const WALEntry& entry,
            std::string_view source_id,
            uint64_t source_epoch) {
            if (entry.lsn == LSN(1, 1)) {
                ++first_apply_attempts;
            } else if (entry.lsn == LSN(1, 2)) {
                ++second_apply_attempts;
                if (fail_second_once) {
                    fail_second_once = false;
                    return false;
                }
            }

            std::string previous_value;
            const bool user_value_existed = readStored(db_, 
                entry.data.at("key").get<std::string>(), previous_value);
            const bool applied =
                applyReplicaEntryToRocksDB(
                    *db_, entry, source_id, source_epoch);
            if (applied && !user_value_existed) {
                ++durable_user_mutations;
            }
            return applied;
        });

    struct FirstRequestSnapshot {
        bool observed = false;
        http::status status = http::status::unknown;
        bool correct_target = false;
        bool first_value_present = false;
        bool second_value_absent = false;
        bool first_marker_present = false;
        bool second_marker_absent = false;
        std::string cursor;
    };
    FirstRequestSnapshot first_request;

    configureReplicaId(
        "local-mtls-replica", "primary-https");
    LocalMtlsWalServer server(
        pki,
        *handler_,
        2,
        [this, &first_request, &first, &second](
            size_t request_number,
            const http::request<http::string_body>& request,
            const http::response<http::string_body>& response) {
            if (request_number != 1) {
                return;
            }
            first_request.observed = true;
            first_request.status = response.result();
            first_request.correct_target =
                request.method() == http::verb::post &&
                request.target() == "/api/v1/wal/apply";

            std::string value;
            first_request.first_value_present =
                readStored(db_, "https:partial:first", value);
            first_request.second_value_absent =
                !readStored(db_, "https:partial:second", value);
            first_request.first_marker_present = readStored(db_, 
                walReplicaMarkerKey("primary-https", first.lsn), value);
            first_request.second_marker_absent = !readStored(db_, 
                walReplicaMarkerKey("primary-https", second.lsn), value);
            readStored(db_, std::string(kWalReplicaCursorKey),
                     first_request.cursor);
        });
    ASSERT_TRUE(server.error().empty()) << server.error();

    WALShipperConfig shipper_config;
    shipper_config.primary_id = "primary-https";
    shipper_config.batch_size = 100;
    shipper_config.ship_interval_ms = 20;
    shipper_config.cert_path = pki.certificate;
    shipper_config.key_path = pki.private_key;
    shipper_config.ca_cert_path = pki.certificate;
    shipper_config.verify_hostname = true;
    shipper_config.compression = WALShipperConfig::CompressionType::None;
    auto shipper = std::make_shared<WALShipper>(wal, shipper_config);
    shipper->addReplica("local-mtls-replica", server.endpoint());
    std::string readiness_error;
    ASSERT_TRUE(shipper->verifyReplicaReadiness(readiness_error))
        << readiness_error;
    ReplicationCoordinator coordinator(shipper);

    WriteConcernConfig concern;
    concern.level = WriteConcern::MAJORITY;
    concern.timeout = std::chrono::seconds(10);
    auto first_write_concern = std::async(std::launch::async, [&] {
        return coordinator.waitForReplication(first.lsn, concern);
    });
    auto second_write_concern = std::async(std::launch::async, [&] {
        return coordinator.waitForReplication(second.lsn, concern);
    });
    // The shipper is deliberately started after the waits begin. The real
    // retry/ACK path must wake both LSN 1/1 and 1/2 through the exact tail.
    std::this_thread::sleep_for(std::chrono::milliseconds(20));

    shipper->start();
    ASSERT_TRUE(server.waitForRequestCount(
        2, std::chrono::seconds(10)))
        << server.error();

    for (int attempt = 0; attempt < 500; ++attempt) {
        const auto replicas = shipper->getReplicaInfo();
        if (replicas.size() == 1 &&
            replicas.front().last_confirmed_lsn == second.lsn) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    const auto first_concern_result = first_write_concern.get();
    const auto second_concern_result = second_write_concern.get();
    shipper->stop();

    EXPECT_TRUE(first_concern_result.success)
        << first_concern_result.error_message;
    EXPECT_EQ(first_concern_result.replicas_acknowledged, 2u);
    EXPECT_EQ(first_concern_result.replicas_required, 2u);
    EXPECT_TRUE(second_concern_result.success)
        << second_concern_result.error_message;
    EXPECT_EQ(second_concern_result.replicas_acknowledged, 2u);
    EXPECT_EQ(second_concern_result.replicas_required, 2u);

    EXPECT_TRUE(server.error().empty()) << server.error();
    EXPECT_EQ(server.requestCount(), 2u);
    EXPECT_EQ(server.peerCertificateCount(), 2u);
    EXPECT_TRUE(first_request.observed);
    EXPECT_EQ(first_request.status, http::status::internal_server_error);
    EXPECT_TRUE(first_request.correct_target);
    EXPECT_TRUE(first_request.first_value_present);
    EXPECT_TRUE(first_request.second_value_absent);
    EXPECT_TRUE(first_request.first_marker_present);
    EXPECT_TRUE(first_request.second_marker_absent);
    EXPECT_EQ(nlohmann::json::parse(first_request.cursor).at("lsn"), "1/1");

    std::string value;
    ASSERT_TRUE(readStored(db_, "https:partial:first", value));
    EXPECT_EQ(nlohmann::json::parse(value), first.data["value"]);
    ASSERT_TRUE(readStored(db_, "https:partial:second", value));
    EXPECT_EQ(nlohmann::json::parse(value), second.data["value"]);
    ASSERT_TRUE(readStored(db_, 
        walReplicaMarkerKey("primary-https", first.lsn), value));
    ASSERT_TRUE(readStored(db_, 
        walReplicaMarkerKey("primary-https", second.lsn), value));
    ASSERT_TRUE(readStored(db_, std::string(kWalReplicaCursorKey), value));
    const auto receiver_cursor = nlohmann::json::parse(value);
    EXPECT_EQ(receiver_cursor.at("source_id"), "primary-https");
    EXPECT_EQ(receiver_cursor.at("lsn"), "1/2");

    const auto replicas = shipper->getReplicaInfo();
    ASSERT_EQ(replicas.size(), 1u);
    EXPECT_TRUE(replicas.front().is_healthy);
    EXPECT_EQ(replicas.front().last_confirmed_lsn, second.lsn);

    themis::sharding::detail::WALShippingStateStore state_store(
        wal->getWalDirectory(), "primary-https", 1);
    std::ifstream state_file(
        state_store.stateFilePath("local-mtls-replica"));
    ASSERT_TRUE(state_file.is_open());
    const auto sender_state = nlohmann::json::parse(state_file);
    EXPECT_EQ(sender_state.at("primary_id"), "primary-https");
    EXPECT_EQ(sender_state.at("source_epoch"), 1u);
    EXPECT_EQ(sender_state.at("replica_id"), "local-mtls-replica");
    EXPECT_EQ(sender_state.at("endpoint"), server.endpoint());
    EXPECT_EQ(sender_state.at("lsn").at("segment"), second.lsn.segment);
    EXPECT_EQ(sender_state.at("lsn").at("offset"), second.lsn.offset);

    const auto statistics = shipper->getStatistics();
    EXPECT_EQ(statistics.total_batches, 1u);
    EXPECT_EQ(statistics.total_entries_shipped, 2u);
    EXPECT_EQ(statistics.failed_ships, 1u);
    EXPECT_EQ(handler_->getApplyFailCount(), 1u);
    EXPECT_EQ(handler_->getApplySuccessCount(), 1u);
    EXPECT_EQ(applier_->getCurrentLSN(), second.lsn);
    EXPECT_EQ(first_apply_attempts, 2u);
    EXPECT_EQ(second_apply_attempts, 2u);
    EXPECT_EQ(durable_user_mutations, 2u);
}

TEST_F(
    WalHttpTransportTest,
    CanonicalEntityOutboxSurvivesPrimaryAndSenderReopenOverMutualTls) {
    TestPki pki;
    ASSERT_TRUE(pki.ok) << "failed to generate the test mTLS identity";

    constexpr const char* collection = "http_users";
    constexpr const char* primary_key = "canonical-reopen";
    constexpr const char* email = "canonical-reopen@example.test";
    constexpr const char* primary_id = "primary-canonical-reopen";
    constexpr const char* replica_id = "canonical-reopen-replica";

    auto receiver_indexes =
        std::make_shared<SecondaryIndexManager>(*db_);
    ASSERT_TRUE(receiver_indexes->createIndex(collection, "email").ok);
    applier_->setSourceAwareApplyHandler(
        makeProductionReplicaApplyHandler(
            db_, receiver_indexes,
            std::make_shared<themis::GraphIndexManager>(*db_)));
    applier_->setSourceAwareBatchApplyHandler(
        makeProductionReplicaBatchApplyHandler(
            db_, receiver_indexes,
            std::make_shared<themis::GraphIndexManager>(*db_)));

    configureReplicaId(
        replica_id, primary_id);
    LocalMtlsWalServer server(
        pki,
        *handler_,
        2,
        [](size_t,
           const http::request<http::string_body>&,
           const http::response<http::string_body>&) {});
    ASSERT_TRUE(server.error().empty()) << server.error();

    const auto primary_db_path = pki.directory / "primary-rocksdb";
    const auto logical_wal_path = pki.directory / "primary-logical-wal";
    RocksDBWrapper::Config primary_config;
    primary_config.db_path = primary_db_path.string();
    primary_config.enable_wal = true;
    primary_config.enable_blobdb = false;
    primary_config.enable_statistics = false;

    auto primary_db = std::make_shared<RocksDBWrapper>(primary_config);
    ASSERT_TRUE(primary_db->open());
    auto primary_indexes =
        std::make_shared<SecondaryIndexManager>(*primary_db);
    ASSERT_TRUE(primary_indexes->createIndex(collection, "email").ok);
    auto graph_indexes =
        std::make_shared<themis::GraphIndexManager>(*primary_db);
    auto vector_indexes =
        std::make_shared<themis::VectorIndexManager>(*primary_db);
    auto transactions = std::make_shared<themis::TransactionManager>(
        *primary_db, *primary_indexes, *graph_indexes, *vector_indexes);

    themis::BaseEntity entity;
    entity.setPrimaryKey(primary_key);
    entity.setField("email", email);
    const auto transaction_id = transactions->beginTransaction();
    auto transaction = transactions->getTransaction(transaction_id);
    ASSERT_NE(transaction, nullptr);
    ASSERT_TRUE(transaction->putEntity(collection, entity).ok);

    uint64_t operation_id = 0;
    const nlohmann::json payload = {
        {"representation", "entity-v1"},
        {"collection", collection},
        {"primary_key", primary_key},
        {"entity", nlohmann::json::parse(entity.toJson())},
    };
    ASSERT_TRUE(transaction->stageEntityWALOutbox(
        "INSERT", payload.dump(), operation_id).ok);
    ASSERT_TRUE(transactions->commitTransaction(transaction_id).ok);

    const auto pending_key =
        themis::storage::entityWALOutboxPendingKey(operation_id);
    std::string pending_bytes;
    ASSERT_TRUE(readStored(primary_db, pending_key, pending_bytes));
    const auto pending = nlohmann::json::parse(pending_bytes);
    ASSERT_EQ(pending.at("state"), "pending");
    ASSERT_EQ(
        pending.at("wal_entry").at("transaction_id"),
        themis::storage::entityWALOutboxTransactionId(operation_id));

    WALManagerConfig wal_config;
    wal_config.wal_directory = logical_wal_path.string();
    wal_config.sync_on_write = true;
    auto wal = std::make_shared<WALManager>(wal_config);
    WALEntry durable_before_mark;
    durable_before_mark.type = WALEntryType::INSERT;
    durable_before_mark.timestamp =
        pending.at("created_at_ms").get<uint64_t>();
    durable_before_mark.transaction_id =
        pending.at("wal_entry").at("transaction_id").get<std::string>();
    durable_before_mark.data = pending.at("wal_entry").at("data");
    const LSN stable_lsn = wal->appendIdempotent(durable_before_mark);
    ASSERT_TRUE(wal->flushDurable());
    wal.reset();

    transactions.reset();
    vector_indexes.reset();
    graph_indexes.reset();
    primary_indexes.reset();
    primary_db.reset();

    primary_db = std::make_shared<RocksDBWrapper>(primary_config);
    ASSERT_TRUE(primary_db->open());
    primary_indexes =
        std::make_shared<SecondaryIndexManager>(*primary_db);
    wal = std::make_shared<WALManager>(wal_config);

    std::string primary_entity;
    ASSERT_TRUE(readStored(primary_db, 
        themis::KeySchema::makeRelationalKey(collection, primary_key),
        primary_entity));
    EXPECT_EQ(
        nlohmann::json::parse(
            themis::BaseEntity::deserialize(
                primary_key,
                std::vector<uint8_t>(
                    primary_entity.begin(), primary_entity.end()))
                .toJson())
            .at("email"),
        email);
    const auto [primary_status, primary_keys] =
        primary_indexes->scanKeysEqual(collection, "email", email);
    ASSERT_TRUE(primary_status.ok);
    EXPECT_EQ(primary_keys, (std::vector<std::string>{primary_key}));
    std::string primary_occ;
    ASSERT_TRUE(readStored(primary_db, 
        themis::storage::makeEntityOCCVersionKey(
            collection, primary_key),
        primary_occ));
    EXPECT_EQ(
        themis::storage::decodeEntityOCCVersion(
            std::vector<uint8_t>(
                primary_occ.begin(), primary_occ.end())),
        std::optional<uint64_t>(1u));
    ASSERT_TRUE(readStored(primary_db, pending_key, pending_bytes));

    const auto recovered_entries =
        wal->readRange(wal->getOldestLSN());
    ASSERT_EQ(recovered_entries.size(), 1u);
    EXPECT_EQ(recovered_entries.front().lsn, stable_lsn);
    EXPECT_EQ(
        recovered_entries.front().transaction_id,
        themis::storage::entityWALOutboxTransactionId(operation_id));

    auto relay =
        std::make_shared<themis::sharding::EntityWALOutboxRelay>(
            primary_db, wal);
    const auto publication = relay->publishPending();
    ASSERT_EQ(publication.records_published, 1u);
    ASSERT_TRUE(publication.tail_lsn.has_value());
    EXPECT_EQ(*publication.tail_lsn, stable_lsn);
    EXPECT_FALSE(readStored(primary_db, pending_key, pending_bytes));
    std::string published_bytes;
    ASSERT_TRUE(readStored(primary_db, 
        themis::storage::entityWALOutboxPublishedKey(operation_id),
        published_bytes));
    EXPECT_EQ(
        nlohmann::json::parse(published_bytes).at("wal_lsn"),
        stable_lsn.toString());

    WALShipperConfig shipper_config;
    shipper_config.primary_id = primary_id;
    shipper_config.batch_size = 10;
    shipper_config.ship_interval_ms = 20;
    shipper_config.cert_path = pki.certificate;
    shipper_config.key_path = pki.private_key;
    shipper_config.ca_cert_path = pki.certificate;
    shipper_config.verify_hostname = true;
    shipper_config.compression =
        WALShipperConfig::CompressionType::None;
    auto shipper = std::make_shared<WALShipper>(
        wal, shipper_config);
    shipper->addReplica(replica_id, server.endpoint());
    std::string readiness_error;
    ASSERT_TRUE(shipper->verifyReplicaReadiness(readiness_error))
        << readiness_error;
    auto coordinator =
        std::make_shared<ReplicationCoordinator>(shipper);
    WriteConcernConfig concern;
    concern.level = WriteConcern::MAJORITY;
    concern.timeout = std::chrono::seconds(10);
    auto write_concern = std::async(std::launch::async, [&] {
        return coordinator->waitForReplication(stable_lsn, concern);
    });
    shipper->start();

    ASSERT_TRUE(server.waitForRequestCount(
        1, std::chrono::seconds(10))) << server.error();
    const auto concern_result = write_concern.get();
    shipper->stop();
    ASSERT_TRUE(concern_result.success)
        << concern_result.error_message;
    EXPECT_EQ(concern_result.replicas_acknowledged, 2u);
    EXPECT_EQ(concern_result.replicas_required, 2u);
    EXPECT_EQ(server.peerCertificateCount(), 1u);
    EXPECT_TRUE(server.error().empty()) << server.error();

    std::string receiver_entity;
    ASSERT_TRUE(readStored(db_, 
        themis::KeySchema::makeRelationalKey(collection, primary_key),
        receiver_entity));
    EXPECT_EQ(nlohmann::json::parse(receiver_entity).at("email"), email);
    const auto [receiver_status, receiver_keys] =
        receiver_indexes->scanKeysEqual(collection, "email", email);
    ASSERT_TRUE(receiver_status.ok);
    EXPECT_EQ(receiver_keys, (std::vector<std::string>{primary_key}));
    std::string receiver_occ;
    ASSERT_TRUE(readStored(db_, 
        themis::storage::makeEntityOCCVersionKey(
            collection, primary_key),
        receiver_occ));
    EXPECT_EQ(
        themis::storage::decodeEntityOCCVersion(
            std::vector<uint8_t>(
                receiver_occ.begin(), receiver_occ.end())),
        std::optional<uint64_t>(1u));
    std::string marker;
    ASSERT_TRUE(readStored(db_, 
        walReplicaMarkerKey(primary_id, stable_lsn), marker));
    const auto marker_json = nlohmann::json::parse(marker);
    EXPECT_EQ(marker_json.at("source_id"), primary_id);
    EXPECT_EQ(marker_json.at("lsn"), stable_lsn.toString());
    std::string receiver_cursor;
    ASSERT_TRUE(readStored(db_, 
        std::string(kWalReplicaCursorKey), receiver_cursor));
    const auto receiver_cursor_json =
        nlohmann::json::parse(receiver_cursor);
    EXPECT_EQ(receiver_cursor_json.at("source_id"), primary_id);
    EXPECT_EQ(receiver_cursor_json.at("lsn"), stable_lsn.toString());

    relay.reset();
    coordinator.reset();
    shipper.reset();
    wal.reset();
    wal = std::make_shared<WALManager>(wal_config);
    shipper = std::make_shared<WALShipper>(wal, shipper_config);
    shipper->addReplica(replica_id, server.endpoint());
    ASSERT_TRUE(shipper->verifyReplicaReadiness(readiness_error))
        << readiness_error;
    const auto reopened_replicas = shipper->getReplicaInfo();
    ASSERT_EQ(reopened_replicas.size(), 1u);
    EXPECT_EQ(
        reopened_replicas.front().last_confirmed_lsn,
        stable_lsn);
    EXPECT_TRUE(reopened_replicas.front().is_healthy);
    EXPECT_EQ(reopened_replicas.front().last_error, "");

    themis::sharding::detail::WALShippingStateStore state_store(
        wal->getWalDirectory(), primary_id, 1);
    std::ifstream state_file(state_store.stateFilePath(replica_id));
    ASSERT_TRUE(state_file.is_open());
    const auto sender_state = nlohmann::json::parse(state_file);
    EXPECT_EQ(sender_state.at("primary_id"), primary_id);
    EXPECT_EQ(sender_state.at("source_epoch"), 1u);
    EXPECT_EQ(sender_state.at("replica_id"), replica_id);
    EXPECT_EQ(sender_state.at("lsn").at("segment"), stable_lsn.segment);
    EXPECT_EQ(sender_state.at("lsn").at("offset"), stable_lsn.offset);

    shipper.reset();
    relay.reset();
    primary_indexes.reset();
    primary_db.reset();
}

#if defined(_WIN32)
TEST_F(
    WalHttpTransportTest,
    ReceiverCommitBeforeAckSurvivesProcessTermination) {
    if (std::getenv(kReceiverCrashChild)) {
        runReceiverCrashChild();
        return;
    }

    TestPki pki;
    ASSERT_TRUE(pki.ok) << "failed to generate the test mTLS identity";

    constexpr const char* collection = "receiver_crash_users";
    constexpr const char* primary_key = "receiver-crash-user";
    constexpr const char* email = "receiver-crash@example.test";
    constexpr const char* primary_id = "primary-receiver-crash";
    constexpr const char* replica_id = "receiver-crash-replica";

    const auto receiver_db_path = pki.directory / "receiver-rocksdb";
    const auto ready_marker = pki.directory / "receiver-ready";
    const auto committed_marker = pki.directory / "receiver-committed";
    std::unique_ptr<ReceiverCrashChild> child;
    {
        ScopedEnvVar child_mode(kReceiverCrashChild, "1");
        ScopedEnvVar child_db(kReceiverCrashDb, receiver_db_path.string());
        ScopedEnvVar child_certificate(
            kReceiverCrashCertificate, pki.certificate);
        ScopedEnvVar child_key(kReceiverCrashKey, pki.private_key);
        ScopedEnvVar child_ready(
            kReceiverCrashReady, ready_marker.string());
        ScopedEnvVar child_committed(
            kReceiverCrashCommitted, committed_marker.string());
        ScopedEnvVar child_replica(
            kReceiverCrashReplica, replica_id);
        ScopedEnvVar child_primary(
            kReceiverCrashPrimary, primary_id);
        child = std::make_unique<ReceiverCrashChild>();
    }
    ASSERT_TRUE(child->waitFor(ready_marker))
        << "receiver child did not publish its endpoint";
    const auto endpoint = readTextFile(ready_marker);
    ASSERT_FALSE(endpoint.empty());
    const auto colon = endpoint.rfind(':');
    ASSERT_NE(colon, std::string::npos);
    const auto receiver_port =
        static_cast<unsigned short>(std::stoul(endpoint.substr(colon + 1)));

    WALManagerConfig wal_config;
    wal_config.wal_directory =
        (pki.directory / "sender-wal").string();
    wal_config.sync_on_write = true;
    auto wal = std::make_shared<WALManager>(wal_config);

    WALEntry entry;
    entry.type = WALEntryType::INSERT;
    entry.data = {
        {"representation", "entity-v1"},
        {"collection", collection},
        {"primary_key", primary_key},
        {"entity_version", 1u},
        {"entity", {
            {"primary_key", primary_key},
            {"email", email}
        }},
    };
    entry.lsn = wal->append(entry);
    ASSERT_TRUE(wal->flushDurable());

    WALShipperConfig shipper_config;
    shipper_config.primary_id = primary_id;
    shipper_config.batch_size = 10;
    shipper_config.ship_interval_ms = 20;
    shipper_config.cert_path = pki.certificate;
    shipper_config.key_path = pki.private_key;
    shipper_config.ca_cert_path = pki.certificate;
    shipper_config.verify_hostname = true;
    shipper_config.compression =
        WALShipperConfig::CompressionType::None;

    auto first_shipper =
        std::make_shared<WALShipper>(wal, shipper_config);
    first_shipper->addReplica(replica_id, endpoint);
    std::string first_readiness_error;
    ASSERT_TRUE(first_shipper->verifyReplicaReadiness(
        first_readiness_error)) << first_readiness_error;
    first_shipper->start();
    ASSERT_TRUE(child->waitFor(committed_marker))
        << "receiver did not reach commit-before-ACK boundary";
    EXPECT_EQ(readTextFile(committed_marker), "200");
    ASSERT_TRUE(child->terminateAndReap());
    first_shipper->stop();
    const auto unacknowledged = first_shipper->getReplicaInfo();
    ASSERT_EQ(unacknowledged.size(), 1u);
    EXPECT_EQ(unacknowledged.front().last_confirmed_lsn, LSN(0, 0));
    first_shipper.reset();

    RocksDBWrapper::Config receiver_config;
    receiver_config.db_path = receiver_db_path.string();
    receiver_config.enable_wal = true;
    receiver_config.enable_blobdb = false;
    receiver_config.enable_statistics = false;
    auto receiver_db =
        std::make_shared<RocksDBWrapper>(receiver_config);
    ASSERT_TRUE(receiver_db->open());
    auto receiver_indexes =
        std::make_shared<SecondaryIndexManager>(*receiver_db);

    themis::sharding::WALReplicaRecoveryState recovered;
    std::string recovery_error;
    ASSERT_TRUE(themis::sharding::recoverWALReplicaStateFromRocksDB(
        *receiver_db, recovered, recovery_error))
        << recovery_error;
    ASSERT_TRUE(recovered.has_progress);
    EXPECT_EQ(recovered.source_id, primary_id);
    EXPECT_EQ(recovered.current_lsn, entry.lsn);

    std::string entity_before;
    ASSERT_TRUE(readStored(receiver_db, 
        themis::KeySchema::makeRelationalKey(collection, primary_key),
        entity_before));
    const auto [index_status_before, index_keys_before] =
        receiver_indexes->scanKeysEqual(collection, "email", email);
    ASSERT_TRUE(index_status_before.ok);
    EXPECT_EQ(index_keys_before, (std::vector<std::string>{primary_key}));
    std::string occ_before;
    ASSERT_TRUE(readStored(receiver_db, 
        themis::storage::makeEntityOCCVersionKey(
            collection, primary_key),
        occ_before));
    std::string marker_before;
    ASSERT_TRUE(readStored(receiver_db, 
        walReplicaMarkerKey(primary_id, entry.lsn), marker_before));
    std::string cursor_before;
    ASSERT_TRUE(readStored(receiver_db, 
        std::string(kWalReplicaCursorKey), cursor_before));

    WALApplierConfig receiver_applier_config;
    receiver_applier_config.replica_id = "receiver-crash-reopened";
    receiver_applier_config.max_apply_retries = 1;
    auto receiver_applier =
        std::make_shared<WALApplier>(receiver_applier_config);
    ASSERT_TRUE(receiver_applier->initializeState(
        recovered.source_id,
        recovered.source_epoch,
        recovered.current_lsn));
    receiver_applier->setSourceAwareApplyHandler(
        makeProductionReplicaApplyHandler(
            receiver_db, receiver_indexes,
            std::make_shared<themis::GraphIndexManager>(*receiver_db)));
    receiver_applier->setSourceAwareBatchApplyHandler(
        makeProductionReplicaBatchApplyHandler(
            receiver_db, receiver_indexes,
            std::make_shared<themis::GraphIndexManager>(*receiver_db)));
    auto replacement_handler =
        std::make_unique<WALApiHandler>(
            receiver_db, receiver_applier, nullptr, nullptr, nullptr,
            "", "", replica_id, primary_id, 1);
    LocalMtlsWalServer replacement_server(
        pki,
        *replacement_handler,
        1,
        [](size_t,
           const http::request<http::string_body>&,
           const http::response<http::string_body>&) {},
        receiver_port);
    ASSERT_TRUE(replacement_server.error().empty())
        << replacement_server.error();
    ASSERT_EQ(replacement_server.endpoint(), endpoint);

    auto retry_shipper =
        std::make_shared<WALShipper>(wal, shipper_config);
    retry_shipper->addReplica(replica_id, endpoint);
    std::string retry_readiness_error;
    ASSERT_TRUE(retry_shipper->verifyReplicaReadiness(
        retry_readiness_error)) << retry_readiness_error;
    auto coordinator =
        std::make_shared<ReplicationCoordinator>(retry_shipper);
    WriteConcernConfig concern;
    concern.level = WriteConcern::MAJORITY;
    concern.timeout = std::chrono::seconds(10);
    auto concern_result = std::async(std::launch::async, [&] {
        return coordinator->waitForReplication(entry.lsn, concern);
    });
    retry_shipper->start();
    ASSERT_TRUE(replacement_server.waitForRequestCount(
        1, std::chrono::seconds(10)))
        << replacement_server.error();
    const auto acknowledgement = concern_result.get();
    retry_shipper->stop();

    ASSERT_TRUE(acknowledgement.success)
        << acknowledgement.error_message;
    EXPECT_EQ(acknowledgement.replicas_acknowledged, 2u);
    EXPECT_EQ(acknowledgement.replicas_required, 2u);
    EXPECT_EQ(replacement_handler->getApplySuccessCount(), 1u);
    EXPECT_EQ(replacement_handler->getApplyFailCount(), 0u);
    EXPECT_EQ(receiver_applier->getCurrentLSN(), entry.lsn);

    std::string entity_after;
    ASSERT_TRUE(readStored(receiver_db, 
        themis::KeySchema::makeRelationalKey(collection, primary_key),
        entity_after));
    EXPECT_EQ(entity_after, entity_before);
    const auto [index_status_after, index_keys_after] =
        receiver_indexes->scanKeysEqual(collection, "email", email);
    ASSERT_TRUE(index_status_after.ok);
    EXPECT_EQ(index_keys_after, index_keys_before);
    std::string occ_after;
    ASSERT_TRUE(readStored(receiver_db, 
        themis::storage::makeEntityOCCVersionKey(
            collection, primary_key),
        occ_after));
    EXPECT_EQ(occ_after, occ_before);
    EXPECT_EQ(
        themis::storage::decodeEntityOCCVersion(
            std::vector<uint8_t>(occ_after.begin(), occ_after.end())),
        std::optional<uint64_t>(1u));
    std::string marker_after;
    ASSERT_TRUE(readStored(receiver_db, 
        walReplicaMarkerKey(primary_id, entry.lsn), marker_after));
    EXPECT_EQ(marker_after, marker_before);
    std::string cursor_after;
    ASSERT_TRUE(readStored(receiver_db, 
        std::string(kWalReplicaCursorKey), cursor_after));
    EXPECT_EQ(cursor_after, cursor_before);

    const auto confirmed = retry_shipper->getReplicaInfo();
    ASSERT_EQ(confirmed.size(), 1u);
    EXPECT_TRUE(confirmed.front().is_healthy);
    EXPECT_EQ(confirmed.front().last_confirmed_lsn, entry.lsn);

    themis::sharding::detail::WALShippingStateStore state_store(
        wal->getWalDirectory(), primary_id, 1);
    std::ifstream state_file(state_store.stateFilePath(replica_id));
    ASSERT_TRUE(state_file.is_open());
    const auto sender_state = nlohmann::json::parse(state_file);
    EXPECT_EQ(sender_state.at("primary_id"), primary_id);
    EXPECT_EQ(sender_state.at("source_epoch"), 1u);
    EXPECT_EQ(sender_state.at("replica_id"), replica_id);
    EXPECT_EQ(sender_state.at("endpoint"), endpoint);
    EXPECT_EQ(sender_state.at("lsn").at("segment"), entry.lsn.segment);
    EXPECT_EQ(sender_state.at("lsn").at("offset"), entry.lsn.offset);
}

TEST_F(
    WalHttpTransportTest,
    SenderAckBeforeCursorPersistenceSurvivesProcessTermination) {
    if (std::getenv(kSenderAckCrashChild)) {
        runSenderAckCrashChild();
        return;
    }

    TestPki pki;
    ASSERT_TRUE(pki.ok) << "failed to generate the test mTLS identity";

    constexpr const char* collection = "sender_ack_crash_users";
    constexpr const char* primary_key = "sender-ack-crash-user";
    constexpr const char* email = "sender-ack-crash@example.test";
    constexpr const char* primary_id = "primary-sender-ack-crash";
    constexpr const char* replica_id = "sender-ack-crash-replica";

    auto receiver_indexes =
        std::make_shared<SecondaryIndexManager>(*db_);
    ASSERT_TRUE(receiver_indexes->createIndex(collection, "email").ok);
    applier_->setSourceAwareApplyHandler(
        makeProductionReplicaApplyHandler(
            db_, receiver_indexes,
            std::make_shared<themis::GraphIndexManager>(*db_)));
    applier_->setSourceAwareBatchApplyHandler(
        makeProductionReplicaBatchApplyHandler(
            db_, receiver_indexes,
            std::make_shared<themis::GraphIndexManager>(*db_)));

    configureReplicaId(
        replica_id, primary_id);
    LocalMtlsWalServer server(
        pki,
        *handler_,
        2,
        [](size_t,
           const http::request<http::string_body>&,
           const http::response<http::string_body>&) {});
    ASSERT_TRUE(server.error().empty()) << server.error();

    WALManagerConfig wal_config;
    wal_config.wal_directory =
        (pki.directory / "sender-wal").string();
    wal_config.sync_on_write = true;
    auto wal = std::make_shared<WALManager>(wal_config);

    WALEntry entry;
    entry.type = WALEntryType::INSERT;
    entry.data = {
        {"representation", "entity-v1"},
        {"collection", collection},
        {"primary_key", primary_key},
        {"entity_version", 1u},
        {"entity", {
            {"primary_key", primary_key},
            {"email", email}
        }},
    };
    entry.lsn = wal->append(entry);
    ASSERT_TRUE(wal->flushDurable());
    wal.reset();

    const auto marker = pki.directory / "sender-ack-validated";
    std::unique_ptr<ReceiverCrashChild> child;
    {
        ScopedEnvVar child_mode(kSenderAckCrashChild, "1");
        ScopedEnvVar child_wal(
            kSenderAckCrashWal, wal_config.wal_directory);
        ScopedEnvVar child_endpoint(
            kSenderAckCrashEndpoint, server.endpoint());
        ScopedEnvVar child_certificate(
            kSenderAckCrashCertificate, pki.certificate);
        ScopedEnvVar child_key(
            kSenderAckCrashKey, pki.private_key);
        ScopedEnvVar child_primary(
            kSenderAckCrashPrimary, primary_id);
        ScopedEnvVar child_replica(
            kSenderAckCrashReplica, replica_id);
        ScopedEnvVar child_marker(
            kSenderAckCrashMarker, marker.string());
        child = std::make_unique<ReceiverCrashChild>(
            "WalHttpTransportTest."
            "SenderAckBeforeCursorPersistenceSurvivesProcessTermination");
    }

    ASSERT_TRUE(child->waitFor(marker))
        << "sender child did not reach ACK-before-persistence boundary";
    ASSERT_TRUE(child->terminateAndReap());
    ASSERT_TRUE(server.waitForRequestCount(
        1, std::chrono::seconds(10)))
        << server.error();

    themis::sharding::detail::WALShippingStateStore state_store(
        wal_config.wal_directory, primary_id, 1);
    {
        std::ifstream initial_state_file(
            state_store.stateFilePath(replica_id));
        ASSERT_TRUE(initial_state_file.is_open());
        const auto initial_sender_state =
            nlohmann::json::parse(initial_state_file);
        EXPECT_EQ(initial_sender_state.at("lsn").at("segment"), 0u);
        EXPECT_EQ(initial_sender_state.at("lsn").at("offset"), 0u);
    }

    std::string entity_before_retry;
    ASSERT_TRUE(readStored(db_, 
        themis::KeySchema::makeRelationalKey(collection, primary_key),
        entity_before_retry));
    std::string occ_before_retry;
    ASSERT_TRUE(readStored(db_, 
        themis::storage::makeEntityOCCVersionKey(
            collection, primary_key),
        occ_before_retry));
    std::string marker_before_retry;
    ASSERT_TRUE(readStored(db_, 
        walReplicaMarkerKey(primary_id, entry.lsn),
        marker_before_retry));
    std::string cursor_before_retry;
    ASSERT_TRUE(readStored(db_, 
        std::string(kWalReplicaCursorKey), cursor_before_retry));

    wal = std::make_shared<WALManager>(wal_config);
    WALShipperConfig shipper_config;
    shipper_config.primary_id = primary_id;
    shipper_config.batch_size = 10;
    shipper_config.ship_interval_ms = 20;
    shipper_config.cert_path = pki.certificate;
    shipper_config.key_path = pki.private_key;
    shipper_config.ca_cert_path = pki.certificate;
    shipper_config.verify_hostname = true;
    shipper_config.compression =
        WALShipperConfig::CompressionType::None;
    auto retry_shipper =
        std::make_shared<WALShipper>(wal, shipper_config);
    retry_shipper->addReplica(replica_id, server.endpoint());
    std::string retry_readiness_error;
    ASSERT_TRUE(retry_shipper->verifyReplicaReadiness(
        retry_readiness_error)) << retry_readiness_error;
    auto coordinator =
        std::make_shared<ReplicationCoordinator>(retry_shipper);
    WriteConcernConfig concern;
    concern.level = WriteConcern::MAJORITY;
    concern.timeout = std::chrono::seconds(10);
    auto concern_result = std::async(std::launch::async, [&] {
        return coordinator->waitForReplication(entry.lsn, concern);
    });
    retry_shipper->start();

    ASSERT_TRUE(server.waitForRequestCount(
        2, std::chrono::seconds(10)))
        << server.error();
    const auto acknowledgement = concern_result.get();
    retry_shipper->stop();
    ASSERT_TRUE(acknowledgement.success)
        << acknowledgement.error_message;
    EXPECT_EQ(acknowledgement.replicas_acknowledged, 2u);
    EXPECT_EQ(acknowledgement.replicas_required, 2u);
    EXPECT_EQ(server.requestCount(), 2u);
    EXPECT_EQ(handler_->getApplySuccessCount(), 2u);
    EXPECT_EQ(handler_->getApplyFailCount(), 0u);

    std::string entity_after_retry;
    ASSERT_TRUE(readStored(db_, 
        themis::KeySchema::makeRelationalKey(collection, primary_key),
        entity_after_retry));
    EXPECT_EQ(entity_after_retry, entity_before_retry);
    const auto [index_status, index_keys] =
        receiver_indexes->scanKeysEqual(collection, "email", email);
    ASSERT_TRUE(index_status.ok);
    EXPECT_EQ(index_keys, (std::vector<std::string>{primary_key}));
    std::string occ_after_retry;
    ASSERT_TRUE(readStored(db_, 
        themis::storage::makeEntityOCCVersionKey(
            collection, primary_key),
        occ_after_retry));
    EXPECT_EQ(occ_after_retry, occ_before_retry);
    std::string marker_after_retry;
    ASSERT_TRUE(readStored(db_, 
        walReplicaMarkerKey(primary_id, entry.lsn),
        marker_after_retry));
    EXPECT_EQ(marker_after_retry, marker_before_retry);
    std::string cursor_after_retry;
    ASSERT_TRUE(readStored(db_, 
        std::string(kWalReplicaCursorKey), cursor_after_retry));
    EXPECT_EQ(cursor_after_retry, cursor_before_retry);

    const auto replicas = retry_shipper->getReplicaInfo();
    ASSERT_EQ(replicas.size(), 1u);
    EXPECT_TRUE(replicas.front().is_healthy);
    EXPECT_EQ(replicas.front().last_confirmed_lsn, entry.lsn);

    std::ifstream state_file(state_store.stateFilePath(replica_id));
    ASSERT_TRUE(state_file.is_open());
    const auto sender_state = nlohmann::json::parse(state_file);
    EXPECT_EQ(sender_state.at("primary_id"), primary_id);
    EXPECT_EQ(sender_state.at("source_epoch"), 1u);
    EXPECT_EQ(sender_state.at("replica_id"), replica_id);
    EXPECT_EQ(sender_state.at("lsn").at("segment"), entry.lsn.segment);
    EXPECT_EQ(sender_state.at("lsn").at("offset"), entry.lsn.offset);
}
#endif

}  // namespace
