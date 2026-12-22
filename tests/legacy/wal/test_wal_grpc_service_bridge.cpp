/**
 * @file test_wal_grpc_service_bridge.cpp
 * @brief Legacy mirror of the canonical generated-service assertion.
 */

#include <gtest/gtest.h>

#include "server/wal_grpc_service.h"

TEST(WalGrpcServiceLegacyBridgeTest, GeneratedServiceIsAlwaysPresent) {
    themis::server::WalGrpcService service(nullptr);
    EXPECT_NE(service.service(), nullptr);
}
