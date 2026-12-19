#include <gtest/gtest.h>

#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <nlohmann/json.hpp>
#include <openssl/bn.h>
#include <openssl/evp.h>
#include <openssl/rsa.h>

#include "auth/jwt_validator.h"
#include "server/llm_api_handler.h"

#include <chrono>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

namespace beast = boost::beast;
namespace http = beast::http;
using boost::asio::ip::tcp;

std::string base64Url(const std::vector<std::uint8_t>& bytes) {
    static constexpr const char* alphabet =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string encoded;
    encoded.reserve(((bytes.size() + 2) / 3) * 4);
    for (std::size_t index = 0; index + 3 <= bytes.size(); index += 3) {
        const std::uint32_t value =
            (static_cast<std::uint32_t>(bytes[index]) << 16) |
            (static_cast<std::uint32_t>(bytes[index + 1]) << 8) |
            bytes[index + 2];
        encoded.push_back(alphabet[(value >> 18) & 63]);
        encoded.push_back(alphabet[(value >> 12) & 63]);
        encoded.push_back(alphabet[(value >> 6) & 63]);
        encoded.push_back(alphabet[value & 63]);
    }
    const std::size_t remainder = bytes.size() % 3;
    if (remainder == 1) {
        const std::uint32_t value =
            static_cast<std::uint32_t>(bytes.back()) << 16;
        encoded.push_back(alphabet[(value >> 18) & 63]);
        encoded.push_back(alphabet[(value >> 12) & 63]);
    } else if (remainder == 2) {
        const std::uint32_t value =
            (static_cast<std::uint32_t>(bytes[bytes.size() - 2]) << 16) |
            (static_cast<std::uint32_t>(bytes.back()) << 8);
        encoded.push_back(alphabet[(value >> 18) & 63]);
        encoded.push_back(alphabet[(value >> 12) & 63]);
        encoded.push_back(alphabet[(value >> 6) & 63]);
    }
    for (char& character : encoded) {
        if (character == '+') {
            character = '-';
        } else if (character == '/') {
            character = '_';
        }
    }
    return encoded;
}

class RSAFixture {
public:
    RSAFixture() {
        exponent_ = BN_new();
        rsa_ = RSA_new();
        key_ = EVP_PKEY_new();
        if (!exponent_ || !rsa_ || !key_ ||
            BN_set_word(exponent_, RSA_F4) != 1 ||
            RSA_generate_key_ex(rsa_, 2048, exponent_, nullptr) != 1 ||
            EVP_PKEY_assign_RSA(key_, rsa_) != 1) {
            throw std::runtime_error("failed to create JWT signing fixture");
        }
    }

    ~RSAFixture() {
        EVP_PKEY_free(key_);
        BN_free(exponent_);
    }

    RSA* rsa() const { return rsa_; }
    EVP_PKEY* key() const { return key_; }

private:
    BIGNUM* exponent_ = nullptr;
    RSA* rsa_ = nullptr;
    EVP_PKEY* key_ = nullptr;
};

std::string sign(EVP_PKEY* key, const std::string& input) {
    EVP_MD_CTX* context = EVP_MD_CTX_new();
    if (!context ||
        EVP_DigestSignInit(context, nullptr, EVP_sha256(), nullptr, key) <= 0 ||
        EVP_DigestSignUpdate(context, input.data(), input.size()) <= 0) {
        EVP_MD_CTX_free(context);
        throw std::runtime_error("failed to initialize JWT signature");
    }
    std::size_t signature_size = 0;
    if (EVP_DigestSignFinal(context, nullptr, &signature_size) <= 0) {
        EVP_MD_CTX_free(context);
        throw std::runtime_error("failed to size JWT signature");
    }
    std::vector<std::uint8_t> signature(signature_size);
    if (EVP_DigestSignFinal(context, signature.data(), &signature_size) <= 0) {
        EVP_MD_CTX_free(context);
        throw std::runtime_error("failed to create JWT signature");
    }
    signature.resize(signature_size);
    EVP_MD_CTX_free(context);
    return base64Url(signature);
}

nlohmann::json makeJwks(RSA* rsa) {
    const BIGNUM* modulus = nullptr;
    const BIGNUM* exponent = nullptr;
    RSA_get0_key(rsa, &modulus, &exponent, nullptr);
    std::vector<std::uint8_t> modulus_bytes(BN_num_bytes(modulus));
    std::vector<std::uint8_t> exponent_bytes(BN_num_bytes(exponent));
    BN_bn2bin(modulus, modulus_bytes.data());
    BN_bn2bin(exponent, exponent_bytes.data());
    return {
        {"keys", nlohmann::json::array({
            {{"kty", "RSA"},
             {"kid", "rag-key"},
             {"alg", "RS256"},
             {"use", "sig"},
             {"n", base64Url(modulus_bytes)},
             {"e", base64Url(exponent_bytes)}}})}};
}

class OneShotJwksServer {
public:
    explicit OneShotJwksServer(const std::string& body)
        : acceptor_(io_context_) {
        acceptor_.open(tcp::v4());
        acceptor_.set_option(boost::asio::socket_base::reuse_address(true));
        acceptor_.bind({tcp::v4(), 0});
        acceptor_.listen();
        port_ = acceptor_.local_endpoint().port();
        thread_ = std::thread([this, body] {
            try {
                tcp::socket socket(io_context_);
                acceptor_.accept(socket);
                boost::asio::streambuf request;
                boost::asio::read_until(socket, request, "\r\n\r\n");
                std::ostringstream response;
                response << "HTTP/1.1 200 OK\r\n"
                         << "Content-Type: application/json\r\n"
                         << "Content-Length: " << body.size()
                         << "\r\nConnection: close\r\n\r\n"
                         << body;
                boost::asio::write(socket, boost::asio::buffer(response.str()));
            } catch (...) {
            }
        });
    }

    ~OneShotJwksServer() {
        acceptor_.close();
        if (thread_.joinable()) {
            thread_.join();
        }
    }

    std::string url() const {
        return "http://127.0.0.1:" + std::to_string(port_) + "/jwks";
    }

private:
    boost::asio::io_context io_context_;
    tcp::acceptor acceptor_;
    std::thread thread_;
    std::uint16_t port_ = 0;
};

struct VerifiedHandlerFixture {
    RSAFixture signing_key;
    OneShotJwksServer jwks{makeJwks(signing_key.rsa()).dump()};
    std::string token;
    std::unique_ptr<themis::server::LLMApiHandler> handler;

    VerifiedHandlerFixture() {
        const auto now = std::chrono::duration_cast<std::chrono::seconds>(
                             std::chrono::system_clock::now()
                                 .time_since_epoch())
                             .count();
        token = makeToken({
            {"sub", "verified-rag-user"},
            {"tenant_id", "tenant-a"},
            {"iss", "rag-test-issuer"},
            {"aud", "rag-test-audience"},
            {"exp", now + 300}});

        themis::auth::JWTValidatorConfig config;
        config.jwks_url = jwks.url();
        config.expected_issuer = "rag-test-issuer";
        config.expected_audience = "rag-test-audience";
        handler =
            std::make_unique<themis::server::LLMApiHandler>(nullptr, config);
    }

    std::string makeToken(nlohmann::json payload) const {
        const nlohmann::json header{{"alg", "RS256"}, {"kid", "rag-key"}};
        const std::string header_json = header.dump();
        const std::string payload_json = payload.dump();
        const std::string unsigned_token =
            base64Url(std::vector<std::uint8_t>(
                header_json.begin(), header_json.end())) +
            "." +
            base64Url(std::vector<std::uint8_t>(
                payload_json.begin(), payload_json.end()));
        return unsigned_token + "." + sign(signing_key.key(), unsigned_token);
    }

    http::response<http::string_body> post(
        std::optional<std::string> bearer_token = std::nullopt,
        std::string body =
            R"({"query":"question","collection":"docs","top_k":1})") {
        http::request<http::string_body> request{
            http::verb::post, "/api/v1/llm/rag", 11};
        request.set(
            http::field::authorization,
            std::string("Bearer ") + bearer_token.value_or(token));
        request.set(http::field::content_type, "application/json");
        request.body() = std::move(body);
        request.prepare_payload();
        return handler->handleRequest(request);
    }
};

TEST(LLMApiHandlerRAGTrustedContext, DeniesWithoutExplicitCollectionPolicy) {
    VerifiedHandlerFixture fixture;

    const auto response = fixture.post();

    EXPECT_EQ(response.result(), http::status::forbidden);
    EXPECT_NE(response.body().find("RAG collection policy unavailable"),
              std::string::npos);
}

TEST(LLMApiHandlerRAGTrustedContext,
     SuppliesVerifiedIdentityTenantAndExactCollectionToPolicy) {
    VerifiedHandlerFixture fixture;
    std::size_t calls = 0;
    fixture.handler->setRAGCollectionAuthorizer(
        [&](const themis::auth::JWTClaims& claims,
            const std::string& collection) {
            ++calls;
            EXPECT_EQ(claims.sub, "verified-rag-user");
            EXPECT_EQ(claims.tenant_id, "tenant-a");
            EXPECT_EQ(collection, "docs");
            return false;
        });

    const auto response = fixture.post(
        std::nullopt,
        R"({"query":"question","collection":"docs","top_k":1,"tenant_id":"tenant-b"})");

    EXPECT_EQ(response.result(), http::status::forbidden);
    EXPECT_EQ(calls, 1);
    EXPECT_NE(response.body().find("RAG collection access denied"),
              std::string::npos);
}


TEST(LLMApiHandlerRAGTrustedContext, DeniesSignedTokenWithoutVerifiedSubject) {
    VerifiedHandlerFixture fixture;
    std::size_t calls = 0;
    fixture.handler->setRAGCollectionAuthorizer(
        [&](const themis::auth::JWTClaims&, const std::string&) {
            ++calls;
            return true;
        });
    const auto now = std::chrono::duration_cast<std::chrono::seconds>(
                         std::chrono::system_clock::now().time_since_epoch())
                         .count();
    auto token = fixture.makeToken({
        {"tenant_id", "tenant-a"},
        {"iss", "rag-test-issuer"},
        {"aud", "rag-test-audience"},
        {"exp", now + 300}});

    const auto response = fixture.post(token);

    EXPECT_EQ(response.result(), http::status::forbidden);
    EXPECT_EQ(calls, 0);
    EXPECT_NE(response.body().find("RAG trusted identity unavailable"),
              std::string::npos);
}

TEST(LLMApiHandlerRAGTrustedContext, DeniesInvalidSignatureBeforePolicy) {
    VerifiedHandlerFixture fixture;
    std::size_t calls = 0;
    fixture.handler->setRAGCollectionAuthorizer(
        [&](const themis::auth::JWTClaims&, const std::string&) {
            ++calls;
            return true;
        });
    auto invalid_token = fixture.token;
    const auto signature_start = invalid_token.rfind('.') + 1;
    ASSERT_LT(signature_start, invalid_token.size());
    invalid_token[signature_start] =
        invalid_token[signature_start] == 'A' ? 'B' : 'A';

    const auto response = fixture.post(invalid_token);

    EXPECT_EQ(response.result(), http::status::unauthorized);
    EXPECT_EQ(calls, 0);
}

TEST(LLMApiHandlerRAGTrustedContext, ExplicitAllowDoesNotInventRetrievalWiring) {
    VerifiedHandlerFixture fixture;
    std::size_t calls = 0;
    fixture.handler->setRAGCollectionAuthorizer(
        [&](const themis::auth::JWTClaims& claims, const std::string& collection) {
            ++calls;
            return claims.sub == "verified-rag-user" &&
                   claims.tenant_id == "tenant-a" && collection == "docs";
        });

    const auto response = fixture.post();

    EXPECT_EQ(response.result(), http::status::service_unavailable);
    EXPECT_EQ(calls, 1);
    EXPECT_NE(response.body().find("RAG retrieval engine not configured"),
              std::string::npos);
}

TEST(LLMApiHandlerRAGTrustedContext, TreatsPolicyExceptionAsDeny) {
    VerifiedHandlerFixture fixture;
    fixture.handler->setRAGCollectionAuthorizer(
        [](const themis::auth::JWTClaims&, const std::string&) -> bool {
            throw std::runtime_error("policy unavailable");
        });

    EXPECT_EQ(fixture.post().result(), http::status::forbidden);
}

}  // namespace
