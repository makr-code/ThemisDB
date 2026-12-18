#include <gtest/gtest.h>

#include "server/host_readiness.h"

using themis::server::HostReadiness;

TEST(HostReadinessTest, RequiresEveryEnabledComponent) {
    HostReadiness readiness;
    readiness.declare("transport.http", true);
    readiness.declare("transport.grpc", true);
    readiness.reportReady("transport.http", "listening");

    EXPECT_FALSE(readiness.isReady());
    EXPECT_EQ(
        readiness.snapshot()["components"]["transport.grpc"]["state"],
        "pending");
}

TEST(HostReadinessTest, ReportsReadyOnlyAfterAllEnabledOutcomes) {
    HostReadiness readiness;
    readiness.declare("transport.http", true);
    readiness.declare("transport.grpc", true);
    readiness.declare("transport.http3", false, "not configured");

    readiness.reportReady("transport.http", "listening");
    readiness.reportReady("transport.grpc", "listening");

    EXPECT_TRUE(readiness.isReady());
    EXPECT_EQ(readiness.snapshot()["status"], "ready");
    EXPECT_EQ(
        readiness.snapshot()["components"]["transport.http3"]["state"],
        "disabled");
}

TEST(HostReadinessTest, SupportsHttpOnlyAndGrpcOnlyHosts) {
    HostReadiness http_only;
    http_only.declare("transport.http", true);
    http_only.declare("transport.grpc", false, "no service stubs");
    http_only.reportReady("transport.http");
    EXPECT_TRUE(http_only.isReady());

    HostReadiness grpc_only;
    grpc_only.declare("transport.http", false, "build disabled");
    grpc_only.declare("transport.grpc", true);
    grpc_only.reportReady("transport.grpc");
    EXPECT_TRUE(grpc_only.isReady());
}

TEST(HostReadinessTest, FailedEnabledComponentIsNeverPositive) {
    HostReadiness readiness;
    readiness.declare("transport.http", true);
    readiness.declare("provider.health_error", true);
    readiness.reportReady("transport.http");
    readiness.reportFailed("provider.health_error", "bind failed");

    const auto snapshot = readiness.snapshot();
    EXPECT_FALSE(readiness.isReady());
    EXPECT_FALSE(snapshot["ready"].get<bool>());
    EXPECT_EQ(snapshot["status"], "not_ready");
    EXPECT_EQ(
        snapshot["components"]["provider.health_error"]["detail"],
        "bind failed");
}

TEST(HostReadinessTest, EmptyOrUnknownInventoryIsNotReady) {
    HostReadiness readiness;
    EXPECT_FALSE(readiness.isReady());
    EXPECT_EQ(readiness.snapshot()["status"], "not_ready");

    readiness.declare("transport.http", true);
    EXPECT_FALSE(readiness.isReady());
}

TEST(HostReadinessTest, OutcomeWithoutDeclarationIsExplicitlyEnabledAndFailed) {
    HostReadiness readiness;
    readiness.reportFailed("transport.grpc", "TLS credential failure");

    const auto snapshot = readiness.snapshot();
    EXPECT_FALSE(snapshot["ready"].get<bool>());
    EXPECT_TRUE(
        snapshot["components"]["transport.grpc"]["enabled"].get<bool>());
    EXPECT_EQ(
        snapshot["components"]["transport.grpc"]["state"], "failed");
}
