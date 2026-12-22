/**
 * @file test_wal_grpc_service_bridge.cpp
 * @brief Verifies that WAL gRPC uses the generated canonical service.
 */

#include <gtest/gtest.h>

#include "server/wal_grpc_service.h"

TEST(WalGrpcServiceBridgeTest, GeneratedServiceIsAlwaysPresent) {
    themis::server::WalGrpcService service(nullptr);
    EXPECT_NE(service.service(), nullptr);
}
