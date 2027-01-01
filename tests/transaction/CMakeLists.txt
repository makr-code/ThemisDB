# Transaction module test registration (pilot extraction from root tests/CMakeLists.txt)

if(TARGET themis_sharding)
    set(_transaction_wal_library themis_sharding)
else()
    set(_transaction_wal_library themis_core)
endif()

# The nonmodular registration remains in tests/CMakeLists.txt. In modular
# builds, GlobalTransactionManager, TrueTime and WALManager belong to sharding.
if(THEMIS_BUILD_MODULAR AND TARGET themis_transaction AND TARGET themis_storage)
    add_executable(test_cross_domain_commit_vector_focused
        test_cross_domain_commit_vector.cpp
    )
    target_include_directories(test_cross_domain_commit_vector_focused PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )
    target_link_libraries(test_cross_domain_commit_vector_focused PRIVATE
        GTest::gtest
        GTest::gtest_main
        themis_transaction
        themis_storage
        themis_security
        themis_base
        RocksDB::rocksdb
        spdlog::spdlog
        Threads::Threads
    )
    target_compile_definitions(test_cross_domain_commit_vector_focused PRIVATE
        THEMIS_TEST_BUILD=1
    )
    themis_register_module_test(
        MODULE transaction
        NAME CrossDomainCommitVectorFocusedTests
        TARGET test_cross_domain_commit_vector_focused
        TIER integration
        KIND focused
        TIMEOUT 120
        LABELS transaction vector graph relational rocksdb commit-publication
    )

    add_executable(test_savepoints_focused
        ${THEMIS_ROOT_DIR}/tests/test_savepoints.cpp
    )

    target_include_directories(test_savepoints_focused PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )

    target_link_libraries(test_savepoints_focused PRIVATE
        GTest::gtest
        GTest::gtest_main
        themis_transaction
        themis_storage
        themis_base
        RocksDB::rocksdb
        spdlog::spdlog
        Threads::Threads
    )

    target_compile_definitions(test_savepoints_focused PRIVATE
        THEMIS_TEST_BUILD=1
    )

    themis_register_module_test(
        MODULE transaction
        NAME TransactionSavepointTests
        TARGET test_savepoints_focused
        TIER unit
        KIND focused
        TIMEOUT 120
        LABELS transaction savepoint acid
    )
endif()

if(THEMIS_BUILD_MODULAR AND TARGET themis_sharding AND NOT TARGET test_global_transaction_manager)
    add_executable(test_global_transaction_manager
        ${THEMIS_ROOT_DIR}/tests/test_global_transaction_manager.cpp
        ${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp
    )

    set(_global_txn_test_libs ${TEST_LIBS})
    list(REMOVE_ITEM _global_txn_test_libs GTest::gtest_main)
    target_include_directories(test_global_transaction_manager PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )

    target_link_libraries(test_global_transaction_manager PRIVATE
        ${_global_txn_test_libs}
        themis_sharding
        spdlog::spdlog
        nlohmann_json::nlohmann_json
        Threads::Threads
    )

    target_compile_definitions(test_global_transaction_manager PRIVATE
        THEMIS_TEST_BUILD=1
    )

    themis_register_module_test(
        MODULE transaction
        NAME GlobalTransactionManagerTests
        TARGET test_global_transaction_manager
        TIER unit
        KIND focused
        TIMEOUT 120
        LABELS transaction distributed multi-region acid
    )
endif()

# Transaction Auditor Focused Tests (v1.8.0)
# AC-1..25: enableAuditing, record, queryAuditLog (filters, limit, sort),
#           size, clear, exportToKafka/S3, concurrent record()
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/test_transaction_auditor.cpp")
    message(STATUS "Adding Transaction Auditor focused tests (transaction, v1.8.0)")

    add_executable(test_transaction_auditor_focused
        test_transaction_auditor.cpp
        ${THEMIS_ROOT_DIR}/src/transaction/transaction_auditor.cpp
    )

    target_include_directories(test_transaction_auditor_focused PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )

    target_link_libraries(test_transaction_auditor_focused PRIVATE
        ${TEST_LIBS}
        spdlog::spdlog
        Threads::Threads
    )

    target_compile_definitions(test_transaction_auditor_focused PRIVATE
        THEMIS_TEST_BUILD=1
    )

    themis_register_module_test(
        MODULE transaction
        NAME TransactionAuditorFocusedTests
        TARGET test_transaction_auditor_focused
        TIER unit
        KIND focused
        TIMEOUT 60
        LABELS audit audit-trail v1.8.0
    )

    message(STATUS "  TransactionAuditor: enableAuditing, record, queryAuditLog, size, clear, exportToKafka/S3, concurrent")
else()
    message(STATUS "Transaction Auditor focused tests not found at ${CMAKE_CURRENT_LIST_DIR}/test_transaction_auditor.cpp")
endif()

# Transaction Batcher Focused Tests (v1.8.0)
# AC-1..26: BatchConfig, window clamping, submitAsync, flush, per-table policies,
#           adaptive sizing, fair FIFO scheduling, stats, concurrent submitters
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/test_transaction_batcher.cpp")
    message(STATUS "Adding Transaction Batcher focused tests (transaction, v1.8.0)")

    add_executable(test_transaction_batcher_focused
        test_transaction_batcher.cpp
        ${THEMIS_ROOT_DIR}/src/transaction/transaction_batcher.cpp
    )

    target_include_directories(test_transaction_batcher_focused PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )

    target_link_libraries(test_transaction_batcher_focused PRIVATE
        ${TEST_LIBS}
        spdlog::spdlog
        Threads::Threads
    )

    target_compile_definitions(test_transaction_batcher_focused PRIVATE
        THEMIS_TEST_BUILD=1
    )

    themis_register_module_test(
        MODULE transaction
        NAME TransactionBatcherFocusedTests
        TARGET test_transaction_batcher_focused
        TIER unit
        KIND focused
        TIMEOUT 120
        LABELS batching coalescing write-batching adaptive v1.8.0
        ARGS "--gtest_filter=-TransactionBatcherHighThroughputTest.HighThroughput_AllResolve"
    )

    message(STATUS "  TransactionBatcher: BatchConfig, submitAsync, flush, per-table policies, adaptive sizing, FIFO scheduling, stats, concurrent submitters")
else()
    message(STATUS "Transaction Batcher focused tests not found at ${CMAKE_CURRENT_LIST_DIR}/test_transaction_batcher.cpp")
endif()

# These suites do not use Google Mock; including it caused zero tests to be
# registered in the Windows Debug build.
set(_transaction_namespace_test_libs ${TEST_LIBS})
if(TEST_GMOCK_LIB)
    list(REMOVE_ITEM _transaction_namespace_test_libs ${TEST_GMOCK_LIB})
endif()

# Transaction Manager Focused Tests
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/test_transaction_manager.cpp")
    message(STATUS "Adding Transaction Manager focused tests")

    add_executable(test_transaction_manager_focused
        test_transaction_manager.cpp
    )

    target_include_directories(test_transaction_manager_focused PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )

    target_link_libraries(test_transaction_manager_focused PRIVATE
        ${_transaction_namespace_test_libs}
        GTest::gtest
        GTest::gtest_main
        themis_core
        RocksDB::rocksdb
        spdlog::spdlog
        Threads::Threads
    )

    target_compile_definitions(test_transaction_manager_focused PRIVATE
        THEMIS_TEST_BUILD=1
    )

    themis_register_module_test(
        MODULE transaction
        NAME TransactionManagerFocusedTests
        TARGET test_transaction_manager_focused
        TIER unit
        KIND focused
        TIMEOUT 120
        LABELS mvcc acid occ explain
    )
    themis_register_module_test(
        MODULE transaction
        NAME TransactionReadFailureContract
        TARGET test_transaction_manager_focused
        TIER unit
        KIND focused
        TIMEOUT 120
        LABELS mvcc read-failure typed-errors rocksdb
        ARGS --gtest_filter=TransactionManagerTest.CheckedReadDistinguishesAbsenceAndFailure:TransactionManagerTest.CheckedReadReportsCorruptEntityAndIsolatesTenants:TransactionManagerTest.EntityVersionRejectsMalformedOCCMarkers:TransactionManagerTest.ReadEntityJsonUsesCheckedErrorsAcrossCloseReopen:TransactionManagerReadFault.BackendFailureIsNotAbsence
    )
    themis_register_module_test(
        MODULE transaction
        NAME TransactionIndexMalformedBackfill
        TARGET test_transaction_manager_focused
        TIER unit
        KIND focused
        TIMEOUT 120
        LABELS index
        ARGS --gtest_filter=TransactionManagerTest.IndexBackfillRejectsMalformedEntities*
    )
    themis_register_module_test(
        MODULE transaction
        NAME TransactionMalformedPreimagePut
        TARGET test_transaction_manager_focused
        TIER unit
        KIND focused
        TIMEOUT 120
        LABELS index
        ARGS --gtest_filter=TransactionManagerTest.SecondaryIndexPutRejectsMalformedPreimageWithoutStaging:TransactionManagerTest.FailedPutPreservesEarlierWritesOnMalformedPreimage
    )

    message(STATUS "  TransactionManager: ACID commit/rollback, graph/vector ops, isolation, statistics, explain")
else()
    message(STATUS "Transaction Manager focused tests not found at ${CMAKE_CURRENT_LIST_DIR}/test_transaction_manager.cpp")
endif()

if(THEMIS_BUILD_MODULAR AND EXISTS "${THEMIS_ROOT_DIR}/tests/test_tenant_transaction_namespace.cpp")
    add_executable(test_tenant_transaction_namespace_focused
        ${THEMIS_ROOT_DIR}/tests/test_tenant_transaction_namespace.cpp
    )

    target_include_directories(test_tenant_transaction_namespace_focused PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )

    target_link_libraries(test_tenant_transaction_namespace_focused PRIVATE
        ${_transaction_namespace_test_libs}
        GTest::gtest
        GTest::gtest_main
        themis_core
        RocksDB::rocksdb
        spdlog::spdlog
        Threads::Threads
    )

    target_compile_definitions(test_tenant_transaction_namespace_focused PRIVATE
        THEMIS_TEST_BUILD=1
    )

    themis_register_module_test(
        MODULE transaction
        NAME TenantTransactionNamespaceFocusedTests
        TARGET test_tenant_transaction_namespace_focused
        TIER unit
        KIND focused
        TIMEOUT 60
        LABELS transaction tenant namespace
    )
endif()

add_executable(test_transaction_finalization_focused
    test_transaction_finalization.cpp
)

set(_transaction_finalization_test_libs ${TEST_LIBS})
if(TEST_GMOCK_LIB)
    list(REMOVE_ITEM _transaction_finalization_test_libs ${TEST_GMOCK_LIB})
endif()

target_include_directories(test_transaction_finalization_focused PRIVATE
    ${THEMIS_ROOT_DIR}/include
    ${THEMIS_ROOT_DIR}/src
)

target_link_libraries(test_transaction_finalization_focused PRIVATE
    ${_transaction_finalization_test_libs}
    GTest::gtest
    GTest::gtest_main
    themis_core
    RocksDB::rocksdb
    spdlog::spdlog
    Threads::Threads
)

target_compile_definitions(test_transaction_finalization_focused PRIVATE
    THEMIS_TEST_BUILD=1
)

themis_register_module_test(
    MODULE transaction
    NAME TransactionFinalizationFocusedTests
    TARGET test_transaction_finalization_focused
    TIER unit
    KIND focused
    TIMEOUT 120
    LABELS transaction finalization rollback concurrency timeout http
)

themis_register_module_test(
    MODULE transaction
    NAME TransactionSavepointFaultTests
    TARGET test_transaction_finalization_focused
    TIER unit
    KIND focused
    TIMEOUT 120
    LABELS transaction savepoint rocksdb fault
    ARGS --gtest_filter=TransactionFinalizationTest.SavepointPopFailureKeepsRetryStackDeterministic:TransactionFinalizationTest.SavepointRollbackFailureRetainsExactOperationForRetry:TransactionFinalizationTest.SavepointRetryStateMayBeDiscardedByWholeTransactionRollback
)

themis_register_module_test(
    MODULE transaction
    NAME TransactionFinalizationFaultTests
    TARGET test_transaction_finalization_focused
    TIER unit
    KIND focused
    TIMEOUT 120
    LABELS transaction finalization rocksdb fault recovery
    ARGS --gtest_filter=TransactionFinalizationTest.RollbackOutcomeReportsNotFoundWithoutPopulatingAHandle:TransactionFinalizationTest.PrepareFaultPublishesOnlyTheCommitWinnersAbort:TransactionFinalizationTest.RollbackFaultIsRetriedWithoutDuplicatePublicationOrCounter:TransactionFinalizationTest.RetainedHandleReportsCleanupFailureAfterOwnerDestruction:TransactionFinalizationTest.CommitFaultRetainsHandleWithUnknownOutcomeUntilResolution
)

add_executable(test_transaction_cdc_fence_focused
    test_transaction_cdc_fence.cpp
)

target_include_directories(test_transaction_cdc_fence_focused PRIVATE
    ${THEMIS_ROOT_DIR}/include
    ${THEMIS_ROOT_DIR}/src
)

target_link_libraries(test_transaction_cdc_fence_focused PRIVATE
    GTest::gtest
    GTest::gtest_main
    themis_transaction
    themis_security
    themis_storage
    themis_base
    RocksDB::rocksdb
    spdlog::spdlog
    Threads::Threads
)

target_compile_definitions(test_transaction_cdc_fence_focused PRIVATE
    THEMIS_TEST_BUILD=1
)

themis_register_module_test(
    MODULE transaction
    NAME TransactionCDCOutboxFenceFocusedTests
    TARGET test_transaction_cdc_fence_focused
    TIER unit
    KIND focused
    TIMEOUT 120
    LABELS transaction cdc outbox rollback atomicity
)

# Adaptive Deadlock Prevention Focused Tests (v1.9.0)
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/test_adaptive_deadlock_prevention.cpp")
    message(STATUS "Adding Adaptive Deadlock Prevention focused tests")

    add_executable(test_adaptive_deadlock_prevention_focused
        test_adaptive_deadlock_prevention.cpp
    )

    target_include_directories(test_adaptive_deadlock_prevention_focused PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )

    target_link_libraries(test_adaptive_deadlock_prevention_focused PRIVATE
        ${TEST_LIBS}
        GTest::gtest
        GTest::gtest_main
        themis_core
        RocksDB::rocksdb
        spdlog::spdlog
        Threads::Threads
    )

    target_compile_definitions(test_adaptive_deadlock_prevention_focused PRIVATE
        THEMIS_TEST_BUILD=1
    )

    themis_register_module_test(
        MODULE transaction
        NAME AdaptiveDeadlockPreventionFocusedTests
        TARGET test_adaptive_deadlock_prevention_focused
        TIER unit
        KIND focused
        TIMEOUT 60
        LABELS deadlock adaptive predictor ml v1.9.0
    )

    message(STATUS "  AdaptiveDeadlockPrevention: DeadlockPredictor (record/predict/recommend/timeout), TransactionManager integration")
else()
    message(STATUS "Adaptive Deadlock Prevention tests not found at ${CMAKE_CURRENT_LIST_DIR}/test_adaptive_deadlock_prevention.cpp")
endif()

# Distributed Transaction Coordinator (2PC) Focused Tests (v1.9.0)
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/test_transaction_distributed_2pc.cpp")
    message(STATUS "Adding Distributed Transaction Coordinator (2PC) focused tests")

    add_executable(test_transaction_distributed_2pc_focused
        test_transaction_distributed_2pc.cpp
        ${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp
        ${THEMIS_ROOT_DIR}/src/transaction/distributed_transaction_manager.cpp
    )

    target_include_directories(test_transaction_distributed_2pc_focused PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )

    set(_distributed_txn_test_libs ${TEST_LIBS})
    list(REMOVE_ITEM _distributed_txn_test_libs GTest::gtest_main)
    target_link_libraries(test_transaction_distributed_2pc_focused PRIVATE
        ${_distributed_txn_test_libs}
        GTest::gtest
        ${_transaction_wal_library}
        themis_base
        RocksDB::rocksdb
        spdlog::spdlog
        Threads::Threads
    )
    if(THEMIS_BUILD_MODULAR AND TARGET themis_storage)
        target_link_libraries(test_transaction_distributed_2pc_focused PRIVATE
            themis_storage)
    endif()

    target_compile_definitions(test_transaction_distributed_2pc_focused PRIVATE
        THEMIS_TEST_BUILD=1
    )

    themis_register_module_test(
        MODULE transaction
        NAME TransactionDistributed2PCFocusedTests
        TARGET test_transaction_distributed_2pc_focused
        TIER unit
        KIND focused
        TIMEOUT 60
        LABELS distributed 2pc coordinator v1.9.0
        ARGS "--gtest_filter=-Distributed2PCPerfTests.P99LatencyFiveShards:Distributed2PCPerfTests.ThroughputAtLeast10kOpsPerSec"
    )

    message(STATUS "  Distributed2PC: 2PC coordinator, prepare/commit/abort, timeout, recovery, failure detection")
else()
    message(STATUS "Distributed Transaction Coordinator (2PC) tests not found at ${CMAKE_CURRENT_LIST_DIR}/test_transaction_distributed_2pc.cpp")
endif()

# Process-level coordinator crash/recovery evidence
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/test_transaction_process_crash_recovery.cpp")
    add_executable(test_transaction_process_crash_recovery
        test_transaction_process_crash_recovery.cpp
        ${THEMIS_ROOT_DIR}/src/transaction/distributed_transaction_manager.cpp
        ${THEMIS_ROOT_DIR}/src/transaction/lock_manager.cpp
    )
    if(NOT TARGET themis_sharding)
        target_sources(test_transaction_process_crash_recovery PRIVATE
            ${THEMIS_ROOT_DIR}/src/sharding/two_phase_commit_participant.cpp
            ${THEMIS_ROOT_DIR}/src/sharding/two_phase_commit_coordinator.cpp
        )
    endif()

    target_include_directories(test_transaction_process_crash_recovery PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )

    set(_process_crash_test_libs ${TEST_LIBS})
    list(REMOVE_ITEM _process_crash_test_libs
        GTest::gtest_main GTest::gmock gmock::gmock)
    target_link_libraries(test_transaction_process_crash_recovery PRIVATE
        ${_process_crash_test_libs}
        GTest::gtest
        RocksDB::rocksdb
        spdlog::spdlog
        Threads::Threads
    )
    if(TARGET themis_base)
        target_link_libraries(test_transaction_process_crash_recovery PRIVATE themis_base)
    endif()
    if(TARGET themis_sharding)
        target_link_libraries(test_transaction_process_crash_recovery PRIVATE themis_sharding)
    else()
        target_link_libraries(test_transaction_process_crash_recovery PRIVATE themis_core)
    endif()
    if(TARGET themis_transaction)
        target_link_libraries(test_transaction_process_crash_recovery PRIVATE themis_transaction)
    endif()

    target_compile_definitions(test_transaction_process_crash_recovery PRIVATE
        THEMIS_TEST_BUILD=1
    )

    themis_register_module_test(
        MODULE transaction
        NAME TransactionProcessCrashRecoveryTests
        TARGET test_transaction_process_crash_recovery
        TIER integration
        KIND focused
        TIMEOUT 300
        LABELS distributed recovery process-crash evidence canonical-2pc pipe-ipc DIS-10 DIS-06
    )
endif()

# HTTP distributed-transaction API and recovery/readiness contract
add_executable(test_distributed_txn_api_handler_focused
    ${THEMIS_ROOT_DIR}/tests/test_distributed_txn_api_handler.cpp
)

target_include_directories(test_distributed_txn_api_handler_focused PRIVATE
    ${THEMIS_ROOT_DIR}/include
    ${THEMIS_ROOT_DIR}/src
)

target_link_libraries(test_distributed_txn_api_handler_focused PRIVATE
    ${TEST_LIBS}
    GTest::gtest
    GTest::gtest_main
    themis_core
    RocksDB::rocksdb
    spdlog::spdlog
    Threads::Threads
)
if(TARGET themis_sharding)
    target_link_libraries(test_distributed_txn_api_handler_focused PRIVATE themis_sharding)
endif()

target_compile_definitions(test_distributed_txn_api_handler_focused PRIVATE
    THEMIS_TEST_BUILD=1
)

themis_register_module_test(
    MODULE transaction
    NAME DistributedTxnApiHandlerRecoveryTests
    TARGET test_distributed_txn_api_handler_focused
    TIER integration
    KIND focused
    TIMEOUT 120
    LABELS distributed recovery readiness 2pc
)

# Transaction Isolation Levels Focused Tests
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/test_transaction_isolation_levels.cpp")
    message(STATUS "Adding Transaction Isolation Levels focused tests")

    add_executable(test_transaction_isolation_levels_focused
        test_transaction_isolation_levels.cpp
    )

    target_include_directories(test_transaction_isolation_levels_focused PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )

    target_link_libraries(test_transaction_isolation_levels_focused PRIVATE
        ${TEST_LIBS}
        GTest::gtest
        GTest::gtest_main
        themis_core
        spdlog::spdlog
        Threads::Threads
    )

    target_compile_definitions(test_transaction_isolation_levels_focused PRIVATE
        THEMIS_TEST_BUILD=1
    )

    themis_register_module_test(
        MODULE transaction
        NAME TransactionIsolationLevelsFocusedTests
        TARGET test_transaction_isolation_levels_focused
        TIER unit
        KIND focused
        TIMEOUT 60
        LABELS isolation lock 2pl intent-lock
    )

    message(STATUS "  TransactionIsolationLevels: enum correctness, LockManager RC/RR/SZ compliance, 2PL, intent locks")
else()
    message(STATUS "Transaction Isolation Levels focused tests not found at ${CMAKE_CURRENT_LIST_DIR}/test_transaction_isolation_levels.cpp")
endif()

# ITransactionCoordinator Interface Contract Tests (Issue #5374)
# ITC-1..39: CommitProtocol enum, CoordinatorCapabilities, TxnCoordinatorResult,
#            TxnCoordinatorOptions, lifecycle (begin/prepare/commit/abort),
#            state queries, WAL recovery, mockability, non-copyability.
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/test_itransaction_coordinator.cpp")
    message(STATUS "Adding ITransactionCoordinator interface contract tests (Issue #5374)")

    add_executable(test_itransaction_coordinator_focused
        test_itransaction_coordinator.cpp
    )

    target_include_directories(test_itransaction_coordinator_focused PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )

    target_link_libraries(test_itransaction_coordinator_focused PRIVATE
        ${TEST_LIBS}
        spdlog::spdlog
        Threads::Threads
    )

    target_compile_definitions(test_itransaction_coordinator_focused PRIVATE
        THEMIS_TEST_BUILD=1
    )

    themis_register_module_test(
        MODULE transaction
        NAME ITransactionCoordinatorInterfaceTests
        TARGET test_itransaction_coordinator_focused
        TIER unit
        KIND focused
        TIMEOUT 60
        LABELS coordinator interface 2pc saga percolator calvin strategy-pattern
    )

    message(STATUS "  ITransactionCoordinator: CommitProtocol, capabilities, lifecycle, state, recovery, mockability")
else()
    message(STATUS "ITransactionCoordinator interface tests not found at ${CMAKE_CURRENT_LIST_DIR}/test_itransaction_coordinator.cpp")
endif()

# Cross-Coordinator WAL Recovery Contract Tests (Issue #5372)
# CWR-1..CWR-8: WALLoggingHelper null-safety, LSN round-trip, JSON payload
#               preservation, entry-type correctness, DistributedTransactionManager
#               recovery with no WAL and with an empty WAL.
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/test_cross_coordinator_wal_recovery.cpp")
    message(STATUS "Adding Cross-Coordinator WAL Recovery contract tests (Issue #5372)")

    add_executable(test_cross_coordinator_wal_recovery_focused
        test_cross_coordinator_wal_recovery.cpp
        ${THEMIS_ROOT_DIR}/src/transaction/distributed_transaction_manager.cpp
    )

    target_include_directories(test_cross_coordinator_wal_recovery_focused PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )

    target_link_libraries(test_cross_coordinator_wal_recovery_focused PRIVATE
        ${TEST_LIBS}
        ${_transaction_wal_library}
        spdlog::spdlog
        Threads::Threads
    )

    if(TARGET themis_base)
        target_link_libraries(test_cross_coordinator_wal_recovery_focused PRIVATE themis_base)
    endif()

    themis_register_module_test(
        MODULE transaction
        NAME CrossCoordinatorWALRecoveryTests
        TARGET test_cross_coordinator_wal_recovery_focused
        TIER unit
        KIND focused
        TIMEOUT 60
        LABELS coordinator wal recovery 2pc cross-coordinator cc-5
    )

    message(STATUS "  CrossCoordinatorWALRecovery: WALLoggingHelper null-safety, LSN, JSON payload, DTM recovery")
else()
    message(STATUS "Cross-Coordinator WAL Recovery tests not found at ${CMAKE_CURRENT_LIST_DIR}/test_cross_coordinator_wal_recovery.cpp")
endif()

# AUTOGEN PREFIX BLOCK: transaction
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/test_transaction_chaos.cpp")
    message(STATUS "Adding Transaction: Wave A Batch A-9 chaos tests")

    add_executable(module_transaction_test_transaction_chaos_focused
        test_transaction_chaos.cpp
        ${THEMIS_ROOT_DIR}/tests/utils/fault_injector.cpp
    )
    target_include_directories(module_transaction_test_transaction_chaos_focused PRIVATE
        ${THEMIS_ROOT_DIR}
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
        ${THEMIS_ROOT_DIR}/tests
    )
    target_link_libraries(module_transaction_test_transaction_chaos_focused PRIVATE
        GTest::gtest
        GTest::gtest_main
        Threads::Threads
    )
    target_compile_definitions(module_transaction_test_transaction_chaos_focused PRIVATE
        THEMIS_TEST_BUILD=1
    )
    themis_register_module_focused_test(
        MODULE transaction
        NAME TransactionChaosBatchA9FocusedTests
        TARGET module_transaction_test_transaction_chaos_focused
        TIER unit
        TIMEOUT 120
        LABELS transaction chaos batch-a9
    )
endif()

if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/test_transaction_stress.cpp")
    message(STATUS "Adding Transaction: Wave A Batch A-9 stress tests")

    add_executable(module_transaction_test_transaction_stress_focused
        test_transaction_stress.cpp
    )
    target_include_directories(module_transaction_test_transaction_stress_focused PRIVATE
        ${THEMIS_ROOT_DIR}
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
        ${THEMIS_ROOT_DIR}/tests
    )
    target_link_libraries(module_transaction_test_transaction_stress_focused PRIVATE
        GTest::gtest
        GTest::gtest_main
        Threads::Threads
    )
    target_compile_definitions(module_transaction_test_transaction_stress_focused PRIVATE
        THEMIS_TEST_BUILD=1
    )
    themis_register_module_focused_test(
        MODULE transaction
        NAME TransactionStressBatchA9FocusedTests
        TARGET module_transaction_test_transaction_stress_focused
        TIER unit
        TIMEOUT 120
        LABELS transaction stress batch-a9
    )
endif()

function(themis_register_transaction_autofocused_tests)
    file(GLOB _transaction_autogen_sources
        "${CMAKE_CURRENT_SOURCE_DIR}/test_transaction_*.cpp"
    )

    foreach(_src IN LISTS _transaction_autogen_sources)
        if(_src MATCHES ".*/test_transaction_(chaos|stress|timeout_determinism)\\.cpp$" OR
           _src MATCHES ".*\\\\test_transaction_(chaos|stress|timeout_determinism)\\.cpp$")
            continue()
        endif()
        if(_src MATCHES "test_transaction_isolation\\.cpp$")
            message(STATUS "Skipping disabled transaction isolation tests from auto-focused registration")
            continue()
        endif()

        get_filename_component(_src_real "${_src}" REALPATH)
        set(_registered_targets "")
        get_property(
            _tx_dir_targets
            DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
            PROPERTY BUILDSYSTEM_TARGETS
        )
        foreach(_tx_tgt IN LISTS _tx_dir_targets)
            if(_tx_tgt STREQUAL "themis_tests")
                continue()
            endif()
            get_target_property(_tx_tgt_type ${_tx_tgt} TYPE)
            if(NOT _tx_tgt_type STREQUAL "EXECUTABLE")
                continue()
            endif()
            get_target_property(_tx_tgt_sources ${_tx_tgt} SOURCES)
            foreach(_tx_tgt_source IN LISTS _tx_tgt_sources)
                if(_tx_tgt_source MATCHES "\\$<")
                    continue()
                endif()
                if(NOT IS_ABSOLUTE "${_tx_tgt_source}")
                    get_filename_component(
                        _tx_tgt_source
                        "${_tx_tgt_source}"
                        ABSOLUTE
                        BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}"
                    )
                endif()
                get_filename_component(_tx_tgt_source_real "${_tx_tgt_source}" REALPATH)
                if(_tx_tgt_source_real STREQUAL _src_real)
                    list(APPEND _registered_targets "${_tx_tgt}")
                    break()
                endif()
            endforeach()
        endforeach()

        list(LENGTH _registered_targets _registered_target_count)
        if(_registered_target_count GREATER 1)
            message(FATAL_ERROR
                "Transaction test source ${_src} is already compiled by multiple executable targets: "
                "${_registered_targets}"
            )
        endif()

        get_filename_component(_stem "${_src}" NAME_WE)
        set(_ctest "${_stem}_transaction_AutoFocusedTests")
        set(_autofocused_args "")
        if(_stem STREQUAL "test_transaction_batcher")
            list(APPEND _autofocused_args
                "--gtest_filter=-TransactionBatcherHighThroughputTest.HighThroughput_AllResolve")
        elseif(_stem STREQUAL "test_transaction_distributed_2pc")
            list(APPEND _autofocused_args
                "--gtest_filter=-Distributed2PCPerfTests.P99LatencyFiveShards:Distributed2PCPerfTests.ThroughputAtLeast10kOpsPerSec")
        endif()
        if(_registered_target_count EQUAL 1)
            list(GET _registered_targets 0 _registered_target)
            themis_register_module_focused_test(
                MODULE transaction
                NAME ${_ctest}
                TARGET ${_registered_target}
                TIER unit
                TIMEOUT 120
                LABELS transaction autogen
                ARGS ${_autofocused_args}
            )
            continue()
        endif()

        set(_target "module_transaction_${_stem}_autofocused")
        if(TARGET ${_target})
            continue()
        endif()

        set(_extra_sources)
        if(_stem STREQUAL "test_transaction_semantic_advisor")
            list(APPEND _extra_sources
                ${THEMIS_ROOT_DIR}/src/transaction/transaction_semantic_advisor.cpp
            )
        endif()

        add_executable(${_target} "${_src}" ${_extra_sources})
        if(WIN32)
            target_sources(${_target} PRIVATE
                "${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp"
            )
            set(_transaction_autofocused_gtest GTest::gtest)
            set(_transaction_autofocused_libs ${TEST_LIBS})
            list(REMOVE_ITEM
                _transaction_autofocused_libs
                GTest::gtest_main
                GTest::gmock)
        else()
            set(_transaction_autofocused_gtest
                GTest::gtest GTest::gtest_main)
            set(_transaction_autofocused_libs ${TEST_LIBS})
        endif()
        target_include_directories(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/include
            ${THEMIS_ROOT_DIR}/src
        )
        if(_stem STREQUAL "test_transaction_occ" AND
           TARGET themis_transaction AND TARGET themis_storage)
            target_link_libraries(${_target} PRIVATE
                ${_transaction_autofocused_gtest}
                themis_transaction
                themis_storage
                themis_base
                RocksDB::rocksdb
                spdlog::spdlog
                Threads::Threads
            )
        else()
            target_link_libraries(${_target} PRIVATE
                ${_transaction_autofocused_libs}
                themis_core
                spdlog::spdlog
                Threads::Threads
            )
        endif()
        target_compile_definitions(${_target} PRIVATE THEMIS_TEST_BUILD=1)
        if(_stem MATCHES "test_transaction_(manager_comprehensive|bulk|timeout|ssi)")
            target_link_libraries(${_target} PRIVATE RocksDB::rocksdb)
        endif()
        if(_stem STREQUAL "test_transaction_semantic_advisor")
            gtest_discover_tests(${_target}
                DISCOVERY_MODE POST_BUILD
                WORKING_DIRECTORY $<TARGET_FILE_DIR:${_target}>
                EXTRA_ARGS --gtest_color=yes
            )
        endif()

        themis_register_module_focused_test(
            MODULE transaction
            NAME ${_ctest}
            TARGET ${_target}
            TIER unit
            TIMEOUT 120
            LABELS transaction autogen
            ARGS ${_autofocused_args}
        )
    endforeach()
endfunction()

cmake_language(DEFER CALL themis_register_transaction_autofocused_tests)

# ===== PHASE 1 HARDENING TESTS (Q3-Q4 2026) =====

# Phase 1: Lifecycle and Isolation Safety Hardening
# AC-1..3: Lifecycle invariants, state machine, isolation levels
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/test_transaction_lifecycle_phase1.cpp")
    message(STATUS "Adding Phase 1: Lifecycle and Isolation Safety Hardening tests")

    add_executable(test_transaction_lifecycle_phase1_focused
        test_transaction_lifecycle_phase1.cpp
    )

    target_link_libraries(test_transaction_lifecycle_phase1_focused PRIVATE
        ${TEST_LIBS}
        themis_core
        RocksDB::rocksdb
        spdlog::spdlog
        Threads::Threads
    )

    target_compile_definitions(test_transaction_lifecycle_phase1_focused PRIVATE
        THEMIS_TEST_BUILD=1
    )

    themis_register_module_test(
        MODULE transaction
        NAME TransactionLifecyclePhase1Tests
        TARGET test_transaction_lifecycle_phase1_focused
        TIER unit
        KIND focused
        TIMEOUT 120
        LABELS transaction phase-1 lifecycle isolation-safety
    )

    message(STATUS "  Phase 1: Lifecycle Invariants: begin/prepare/commit/abort, state machine, isolation levels")
else()
    message(STATUS "Phase 1 Lifecycle tests not found at ${CMAKE_CURRENT_LIST_DIR}/test_transaction_lifecycle_phase1.cpp")
endif()

# Phase 1: Isolation Contention Hardening
# AC-3, AC-7: Isolation edge cases, lock contention, timeout determinism
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/test_transaction_isolation_contention_phase1.cpp")
    message(STATUS "Adding Phase 1: Isolation Contention Hardening tests")

    add_executable(test_transaction_isolation_contention_phase1_focused
        test_transaction_isolation_contention_phase1.cpp
    )

    target_link_libraries(test_transaction_isolation_contention_phase1_focused PRIVATE
        ${TEST_LIBS}
        themis_core
        RocksDB::rocksdb
        spdlog::spdlog
        Threads::Threads
    )

    target_compile_definitions(test_transaction_isolation_contention_phase1_focused PRIVATE
        THEMIS_TEST_BUILD=1
    )

    themis_register_module_test(
        MODULE transaction
        NAME TransactionIsolationContentionPhase1Tests
        TARGET test_transaction_isolation_contention_phase1_focused
        TIER unit
        KIND focused
        TIMEOUT 120
        LABELS transaction phase-1 isolation-contention lock-management timeout
    )

    message(STATUS "  Phase 1: Isolation Contention: dirty-read prevention, phantom-read prevention, lock contention")
else()
    message(STATUS "Phase 1 Isolation Contention tests not found at ${CMAKE_CURRENT_LIST_DIR}/test_transaction_isolation_contention_phase1.cpp")
endif()

# Phase 1: Error Path Determinism
# AC-2, AC-7: Timeout handling, rollback determinism, error propagation
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/test_transaction_error_path_determinism_phase1.cpp")
    message(STATUS "Adding Phase 1: Error Path Determinism tests")

    add_executable(test_transaction_error_path_determinism_phase1_focused
        test_transaction_error_path_determinism_phase1.cpp
    )

    target_link_libraries(test_transaction_error_path_determinism_phase1_focused PRIVATE
        ${TEST_LIBS}
        themis_core
        RocksDB::rocksdb
        spdlog::spdlog
        Threads::Threads
    )

    target_compile_definitions(test_transaction_error_path_determinism_phase1_focused PRIVATE
        THEMIS_TEST_BUILD=1
    )

    themis_register_module_test(
        MODULE transaction
        NAME TransactionErrorPathDeterminismPhase1Tests
        TARGET test_transaction_error_path_determinism_phase1_focused
        TIER unit
        KIND focused
        TIMEOUT 120
        LABELS transaction phase-1 error-handling rollback-determinism timeout-semantics
    )

    message(STATUS "  Phase 1: Error Path Determinism: timeout handling, rollback determinism, error recovery")
else()
    message(STATUS "Phase 1 Error Path Determinism tests not found at ${CMAKE_CURRENT_LIST_DIR}/test_transaction_error_path_determinism_phase1.cpp")
endif()

# ===== PHASE 2 HARDENING TESTS (Q4 2026) =====

# Phase 2: Distributed Coordination Hardening
# AC-4, AC-5, AC-6: 2PC/3PC protocol, timeout/retry, in-doubt recovery
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/test_transaction_distributed_phase2.cpp")
    message(STATUS "Adding Phase 2: Distributed Coordination Hardening tests")

    add_executable(test_transaction_distributed_phase2_focused
        test_transaction_distributed_phase2.cpp
        ${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp
    )

    set(_distributed_phase2_test_libs ${TEST_LIBS})
    list(REMOVE_ITEM _distributed_phase2_test_libs GTest::gtest_main)
    target_link_libraries(test_transaction_distributed_phase2_focused PRIVATE
        ${_distributed_phase2_test_libs}
        GTest::gtest
        themis_core
        RocksDB::rocksdb
        spdlog::spdlog
        Threads::Threads
    )

    target_compile_definitions(test_transaction_distributed_phase2_focused PRIVATE
        THEMIS_TEST_BUILD=1
    )

    themis_register_module_test(
        MODULE transaction
        NAME TransactionDistributedPhase2Tests
        TARGET test_transaction_distributed_phase2_focused
        TIER unit
        KIND focused
        TIMEOUT 120
        LABELS transaction phase-2 distributed-coordination 2pc 3pc timeout-retry in-doubt-recovery release_critical wave_a_flow_sharding_transaction
    )

    message(STATUS "  Phase 2: Distributed Coordination: 2PC/3PC protocol, timeout/retry, in-doubt recovery")
else()
    message(STATUS "Phase 2 Distributed Coordination tests not found at ${CMAKE_CURRENT_LIST_DIR}/test_transaction_distributed_phase2.cpp")
endif()

# Phase 2: SAGA Orchestration and Compensation Reliability
# AC-8, AC-9, AC-10: Compensation idempotency, SAGA failure handling, retry storms
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/test_transaction_saga_compensation_phase2.cpp")
    message(STATUS "Adding Phase 2: SAGA Orchestration and Compensation Reliability tests")

    add_executable(test_transaction_saga_compensation_phase2_focused
        test_transaction_saga_compensation_phase2.cpp
    )

    target_link_libraries(test_transaction_saga_compensation_phase2_focused PRIVATE
        ${TEST_LIBS}
        themis_core
        spdlog::spdlog
        Threads::Threads
    )

    target_compile_definitions(test_transaction_saga_compensation_phase2_focused PRIVATE
        THEMIS_TEST_BUILD=1
    )

    themis_register_module_test(
        MODULE transaction
        NAME TransactionSAGACompensationPhase2Tests
        TARGET test_transaction_saga_compensation_phase2_focused
        TIER unit
        KIND focused
        TIMEOUT 120
        LABELS transaction phase-2 saga-orchestration compensation idempotency failure-handling release_critical wave_a_flow_server_query_storage_transaction
    )

    message(STATUS "  Phase 2: SAGA/Compensation: idempotency, orchestration, retry storms, recovery")
else()
    message(STATUS "Phase 2 SAGA Compensation tests not found at ${CMAKE_CURRENT_LIST_DIR}/test_transaction_saga_compensation_phase2.cpp")
endif()

# ===== PHASE 3 HARDENING TESTS (Q4 2026 - Q1 2027) =====

# Phase 3: Fault Injection and Extended Reliability
# AC-11, AC-12, AC-13: Fault injection, chaos engineering, cascading failure recovery
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/test_transaction_fault_injection_phase3.cpp")
    message(STATUS "Adding Phase 3: Fault Injection and Extended Reliability tests")

    add_executable(test_transaction_fault_injection_phase3_focused
        test_transaction_fault_injection_phase3.cpp
    )

    target_link_libraries(test_transaction_fault_injection_phase3_focused PRIVATE
        ${TEST_LIBS}
        themis_core
        spdlog::spdlog
        Threads::Threads
    )

    target_compile_definitions(test_transaction_fault_injection_phase3_focused PRIVATE
        THEMIS_TEST_BUILD=1
    )

    themis_register_module_test(
        MODULE transaction
        NAME TransactionFaultInjectionPhase3Tests
        TARGET test_transaction_fault_injection_phase3_focused
        TIER unit
        KIND focused
        TIMEOUT 120
        LABELS transaction phase-3 fault-injection chaos-engineering cascading-failures release_critical wave_a_flow_server_query_storage_transaction wave_a_flow_sharding_transaction
    )

    message(STATUS "  Phase 3: Fault Injection: cross-shard, chaos, cascading recovery")
else()
    message(STATUS "Phase 3 Fault Injection tests not found at ${CMAKE_CURRENT_LIST_DIR}/test_transaction_fault_injection_phase3.cpp")
endif()

# ===== WAVE A CLOSURE EVIDENCE TESTS (Q3-Q4 2026) =====

# Wave A Closure: TXN-RECOVERY, TXN-SAGA-HARDENING, TXN-TIMEOUT, TXN-BYZANTINE, TXN-XSHARD
# AC-5/6/8/9/10/11/12: crash-recovery WAL replay, SAGA circuit-breaker, idempotent
# compensation, exponential-backoff jitter, Byzantine prepare-vote rollback, cross-shard faults
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/test_transaction_wave_a_closure.cpp")
    message(STATUS "Adding Wave A Closure evidence tests (transaction, Wave A 2026-08-19)")

    add_executable(test_transaction_wave_a_closure
        test_transaction_wave_a_closure.cpp
    )

    target_include_directories(test_transaction_wave_a_closure PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )

    target_link_libraries(test_transaction_wave_a_closure PRIVATE
        ${TEST_LIBS}
        Threads::Threads
    )

    target_compile_definitions(test_transaction_wave_a_closure PRIVATE
        THEMIS_TEST_BUILD=1
    )

    themis_register_module_test(
        MODULE transaction
        NAME TransactionWaveAClosureTests
        TARGET test_transaction_wave_a_closure
        TIER unit
        KIND focused
        TIMEOUT 120
        LABELS transaction wave_a release_critical wave_a_flow_server_query_storage_transaction wave_a_flow_sharding_transaction chaos recovery saga timeout byzantine cross-shard
    )

    message(STATUS "  Wave A Closure: TXN-RECOVERY-01..04, TXN-SAGA-HARDENING-01..04, TXN-TIMEOUT-01..03, TXN-BYZANTINE-01..02, TXN-XSHARD-01..02")
else()
    message(STATUS "Wave A Closure tests not found at ${CMAKE_CURRENT_LIST_DIR}/test_transaction_wave_a_closure.cpp")
endif()

# ===== WAVE 4-C HARDENING TESTS (2026-08-26) =====

# Wave 4-C T1–T4: RPC placeholder removal, lock upgrade, GTM Phase-2, predicate capacity
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/test_wave4c_t1t4_hardening.cpp")
    message(STATUS "Adding Wave 4-C T1-T4 hardening tests (transaction, 2026-08-26)")

    add_executable(test_wave4c_t1t4_hardening
        test_wave4c_t1t4_hardening.cpp
        ${THEMIS_ROOT_DIR}/src/transaction/lock_manager.cpp
    )

    if(TARGET themis_base)
        target_link_libraries(test_wave4c_t1t4_hardening PRIVATE themis_base)
    else()
        target_sources(test_wave4c_t1t4_hardening PRIVATE ${THEMIS_ROOT_DIR}/src/utils/logger.cpp)
    endif()

    target_include_directories(test_wave4c_t1t4_hardening PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )

    target_link_libraries(test_wave4c_t1t4_hardening PRIVATE
        ${TEST_LIBS}
        spdlog::spdlog
        Threads::Threads
    )

    target_compile_definitions(test_wave4c_t1t4_hardening PRIVATE
        THEMIS_TEST_BUILD=1
        THEMIS_ROOT_DIR="${THEMIS_ROOT_DIR}"
    )

    themis_register_module_test(
        MODULE transaction
        NAME Wave4CT1T4HardeningTests
        TARGET test_wave4c_t1t4_hardening
        TIER unit
        KIND focused
        TIMEOUT 60
        LABELS transaction wave_c release_critical rpc-preflight upgrade-deadlock gtm-phase2 predicate-lock
    )

    message(STATUS "  Wave 4-C: T1 RPC preflight, T2 mutual upgrade deadlock, T3 GTM Phase-2 unlock, T4 predicate capacity")
else()
    message(STATUS "Wave 4-C T1-T4 hardening tests not found at ${CMAKE_CURRENT_LIST_DIR}/test_wave4c_t1t4_hardening.cpp")
endif()

# ===== WAVE 9 BLOCK 2 — gRPC RPC BRIDGE ADAPTER TESTS (W9-7..W9-9) =====

# GrpcRpcPhase1Adapter / GrpcRpcPhase2Adapter unit tests (W9-7, W9-8)
# GRPC-P1/P2/DTM fail-closed contracts plus the existing integration checks
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/test_grpc_rpc_adapter.cpp")
    message(STATUS "Adding Wave 9 Block 2 gRPC RPC adapter tests (W9-7..W9-9)")

    add_executable(test_grpc_rpc_adapter
        test_grpc_rpc_adapter.cpp
        ${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp
        ${THEMIS_ROOT_DIR}/src/transaction/distributed_transaction_manager.cpp
        ${THEMIS_ROOT_DIR}/src/transaction/grpc_rpc_adapter.cpp
    )

    if(TARGET themis_base)
        target_link_libraries(test_grpc_rpc_adapter PRIVATE themis_base)
    else()
        target_sources(test_grpc_rpc_adapter PRIVATE ${THEMIS_ROOT_DIR}/src/utils/logger.cpp)
    endif()

    target_include_directories(test_grpc_rpc_adapter PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )

    set(_grpc_rpc_adapter_test_libs ${TEST_LIBS})
    list(REMOVE_ITEM _grpc_rpc_adapter_test_libs GTest::gtest_main)
    target_link_libraries(test_grpc_rpc_adapter PRIVATE
        ${_grpc_rpc_adapter_test_libs}
        GTest::gtest
        ${_transaction_wal_library}
        RocksDB::rocksdb
        spdlog::spdlog
        Threads::Threads
    )

    # The regular target validates fail-closed callbacks without a network claim.
    target_compile_definitions(test_grpc_rpc_adapter PRIVATE
        THEMIS_TEST_BUILD=1
    )

    themis_register_module_test(
        MODULE transaction
        NAME Wave9Block2GrpcRpcAdapterTests
        TARGET test_grpc_rpc_adapter
        TIER unit
        KIND focused
        TIMEOUT 120
        LABELS transaction wave9 grpc rpc 2pc 3pc distributed release_critical
    )

    message(STATUS "  Wave 9 Block 2: adapter contract, fail-closed PREPARE and Phase-2 rejection")

else()
    message(STATUS "Wave 9 Block 2 gRPC RPC adapter tests not found at ${CMAKE_CURRENT_LIST_DIR}/test_grpc_rpc_adapter.cpp")
endif()