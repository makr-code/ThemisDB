#include <gtest/gtest.h>

#include "auth/detail/ldap_retry_jitter.h"

#include <cstddef>
#include <stdexcept>
#include <vector>

namespace {

std::vector<unsigned int> g_bytes;
std::size_t g_index = 0;
bool g_force_failure = false;

int sequenceRandomBytes(unsigned char *out, int num) {
    if (g_force_failure || out == nullptr || num != 1) {
        return 0;
    }
    if (g_index >= g_bytes.size()) {
        return 0;
    }
    out[0] = static_cast<unsigned char>(g_bytes[g_index++]);
    return 1;
}

} // namespace

TEST(LdapRetryJitterFocusedTest, ProducesExpectedBoundsForAllAcceptedBytes) {
    for (unsigned int byte = 0; byte < 240; ++byte) {
        g_bytes = {byte};
        g_index = 0;
        g_force_failure = false;

        const int jitter = themis::auth::detail::generateLdapRetryJitterMilliseconds(sequenceRandomBytes);
        EXPECT_GE(jitter, -20);
        EXPECT_LE(jitter, 19);
        EXPECT_EQ(static_cast<int>(byte % 40) - 20, jitter);
    }
}

TEST(LdapRetryJitterFocusedTest, UsesRejectionSamplingForUnbiasedMapping) {
    g_bytes = {255u, 240u, 250u, 239u};
    g_index = 0;
    g_force_failure = false;

    const int jitter = themis::auth::detail::generateLdapRetryJitterMilliseconds(sequenceRandomBytes);
    EXPECT_EQ(19, jitter);
    EXPECT_EQ(4u, g_index);
}

TEST(LdapRetryJitterFocusedTest, ThrowsWhenProviderMissing) {
    EXPECT_THROW(
        (void)themis::auth::detail::generateLdapRetryJitterMilliseconds(nullptr),
        std::invalid_argument);
}

TEST(LdapRetryJitterFocusedTest, ThrowsWhenRandomProviderFails) {
    g_bytes = {42u};
    g_index = 0;
    g_force_failure = true;

    EXPECT_THROW(
        (void)themis::auth::detail::generateLdapRetryJitterMilliseconds(sequenceRandomBytes),
        std::runtime_error);
}

TEST(LdapRetryJitterFocusedTest, ThrowsWhenProviderFailsAfterRejections) {
    g_bytes = {255u, 240u};
    g_index = 0;
    g_force_failure = false;

    EXPECT_THROW(
        (void)themis::auth::detail::generateLdapRetryJitterMilliseconds(sequenceRandomBytes),
        std::runtime_error);
}
