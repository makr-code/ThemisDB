/// @file bench_cdc_pipeline.cpp
/// @brief Performance benchmarks for the CDC pipeline beyond raw changefeed
///        event recording (which is covered by bench_changefeed_throughput).
///
/// Covers:
///   - ConsumerGroupManager::createGroup / deleteGroup latency
///   - ConsumerGroupManager::fetchEventsAtLeastOnce throughput
///   - ConsumerGroupManager::acknowledgeEvents throughput
///   - Partition-fan-out: N consumers fetching in parallel
///
/// Performance targets (src/cdc/ROADMAP.md):
///   - createGroup:                   < 1 ms
///   - fetchEventsAtLeastOnce (100 events, 1 consumer): < 5 ms
///   - acknowledgeEvents (100 events): < 2 ms

#include <benchmark/benchmark.h>
#include "cdc/consumer_group.h"
#include "cdc/changefeed.h"
#include "cdc/icdc_transport.h"
#include "cdc/outbox.h"
#include "storage/rocksdb_wrapper.h"
#include "../benchmark_cleanup.h"
#include "real_benchmark_support.h"
#include <filesystem>
#include <string>
#include <vector>
#include <atomic>
#include <chrono>

using namespace themis;
using namespace themis::cdc;

// ============================================================================
// Fixture
// ============================================================================

class CdcPipelineBenchFixture : public benchmark::Fixture {
public:
    void SetUp(const ::benchmark::State& /*state*/) override {
        directory_ = std::make_unique<themis::bench::ScopedBenchmarkDirectory>(
            "data", "bench_cdc_pipeline");

        RocksDBWrapper::Config cfg;
        cfg.db_path             = directory_->path().string();
        cfg.memtable_size_mb    = 64;
        cfg.block_cache_size_mb = 128;
        db_ = std::make_unique<RocksDBWrapper>(cfg);
        if (!db_->open()) {
            throw std::runtime_error("Failed to open CDC pipeline benchmark DB");
        }

        auto* raw_db = db_->getDB();

        Changefeed::RetentionPolicy ret;
        ret.enabled = false;
        changefeed_ = std::make_unique<Changefeed>(raw_db, nullptr, ret);
        manager_    = std::make_unique<ConsumerGroupManager>(raw_db, nullptr);
    }

    void TearDown(const ::benchmark::State& /*state*/) override {
        manager_.reset();
        changefeed_.reset();
        db_->close();
        db_.reset();
        directory_.reset();
    }

    void seedEvents(int n) {
        for (int i = 0; i < n; ++i) {
            Changefeed::ChangeEvent ev;
            ev.type         = Changefeed::ChangeEventType::EVENT_PUT;
            ev.key          = "key:" + std::to_string(i);
            ev.value        = R"({"v":)" + std::to_string(i) + "}";
            ev.timestamp_ms = 1700000000000LL + i;
            changefeed_->recordEvent(ev);
        }
    }

protected:
    std::unique_ptr<themis::bench::ScopedBenchmarkDirectory> directory_;
    std::unique_ptr<RocksDBWrapper>      db_;
    std::unique_ptr<Changefeed>          changefeed_;
    std::unique_ptr<ConsumerGroupManager> manager_;
};

// ============================================================================
// createGroup / deleteGroup latency
// ============================================================================

BENCHMARK_DEFINE_F(CdcPipelineBenchFixture, CreateDeleteGroup)(benchmark::State& state) {
    std::atomic<int> counter{0};
    for (auto _ : state) {
        int id = counter.fetch_add(1, std::memory_order_relaxed);
        std::string gid = "bench_grp_" + std::to_string(id);

        ConsumerGroupConfig cfg;
        cfg.group_id       = gid;
        cfg.consumer_count = 2;
        manager_->createGroup(cfg);
        manager_->deleteGroup(gid);
        benchmark::DoNotOptimize(id);
    }
    state.SetItemsProcessed(state.iterations());
}

BENCHMARK_REGISTER_F(CdcPipelineBenchFixture, CreateDeleteGroup)
    ->Unit(benchmark::kMicrosecond)
    ->Iterations(2000);

// ============================================================================
// fetchEventsAtLeastOnce – throughput vs. batch size
// ============================================================================

BENCHMARK_DEFINE_F(CdcPipelineBenchFixture, FetchEventsAtLeastOnce)(benchmark::State& state) {
    const int batch = static_cast<int>(state.range(0));

    seedEvents(batch);

    ConsumerGroupConfig cfg;
    cfg.group_id       = "bench_fetch_grp";
    cfg.consumer_count = 1;
    manager_->createGroup(cfg);

    for (auto _ : state) {
        auto events = manager_->fetchEventsAtLeastOnce(
            "bench_fetch_grp", "consumer_0", *changefeed_, batch);
        benchmark::DoNotOptimize(events);
    }

#if !defined(_WIN32)  // The generated rate divides by cpu_time, zero in this Windows smoke result.
    state.SetItemsProcessed(state.iterations() * batch);
#endif
}

BENCHMARK_REGISTER_F(CdcPipelineBenchFixture, FetchEventsAtLeastOnce)
    ->Arg(10)
    ->Arg(50)
    ->Arg(100)
    ->Unit(benchmark::kMillisecond)
    ->Iterations(200);

// ============================================================================
// acknowledgeEvents throughput
// ============================================================================

BENCHMARK_DEFINE_F(CdcPipelineBenchFixture, AcknowledgeEvents)(benchmark::State& state) {
    const int batch = static_cast<int>(state.range(0));

    seedEvents(batch);

    ConsumerGroupConfig cfg;
    cfg.group_id       = "bench_ack_grp";
    cfg.consumer_count = 1;
    manager_->createGroup(cfg);

    auto events = manager_->fetchEventsAtLeastOnce(
        "bench_ack_grp", "consumer_0", *changefeed_, batch);

    uint64_t max_seq = 0;
    for (const auto& e : events) {
        if (e.sequence > max_seq) {
          max_seq = e.sequence;
        }
    }

    for (auto _ : state) {
        manager_->acknowledgeEvents("bench_ack_grp", "consumer_0", max_seq);
        benchmark::DoNotOptimize(max_seq);
    }

#if !defined(_WIN32)
    state.SetItemsProcessed(state.iterations() * static_cast<int64_t>(events.size()));
#endif
}

BENCHMARK_REGISTER_F(CdcPipelineBenchFixture, AcknowledgeEvents)
    ->Arg(10)
    ->Arg(50)
    ->Arg(100)
    ->Unit(benchmark::kMicrosecond)
    ->Iterations(500);

// ============================================================================
// Concurrent fetch – N consumers in parallel (fan-out)
// ============================================================================

BENCHMARK_DEFINE_F(CdcPipelineBenchFixture, ConcurrentFetch)(benchmark::State& state) {
    const int consumers = static_cast<int>(state.range(0));
    const int batch     = 50;

    seedEvents(batch * consumers);

    ConsumerGroupConfig cfg;
    cfg.group_id       = "bench_concurrent_grp";
    cfg.consumer_count = static_cast<uint32_t>(consumers);
    manager_->createGroup(cfg);

    for (auto _ : state) {
        int total = 0;
        for (int c = 0; c < consumers; ++c) {
            auto events = manager_->fetchEventsAtLeastOnce(
                "bench_concurrent_grp",
                "consumer_" + std::to_string(c),
                *changefeed_,
                batch);
            total += static_cast<int>(events.size());
        }
        benchmark::DoNotOptimize(total);
    }

#if !defined(_WIN32)
    state.SetItemsProcessed(state.iterations() * consumers * batch);
#endif
}

BENCHMARK_REGISTER_F(CdcPipelineBenchFixture, ConcurrentFetch)
    ->Arg(1)
    ->Arg(2)
    ->Arg(4)
    ->Unit(benchmark::kMillisecond)
    ->Threads(1)
    ->Iterations(100);

namespace {

class InlineCountingTransport final : public ICDCTransport {
public:
    bool start() override {
        ready_.store(true, std::memory_order_relaxed);
        return true;
    }
    void stop() override {
        ready_.store(false, std::memory_order_relaxed);
    }
    bool publish(const Changefeed::ChangeEvent& event) override {
        if (!ready_.load(std::memory_order_relaxed)) {
            return false;
        }
        published_.fetch_add(1, std::memory_order_relaxed);
        payload_bytes_.fetch_add(
            event.key.size() + event.value.value_or("").size(),
            std::memory_order_relaxed);
        return true;
    }
    bool deliveryCapable() const noexcept override { return true; }
    bool isReady() const noexcept override {
        return ready_.load(std::memory_order_relaxed);
    }
    uint64_t published() const noexcept {
        return published_.load(std::memory_order_relaxed);
    }
    uint64_t payloadBytes() const noexcept {
        return payload_bytes_.load(std::memory_order_relaxed);
    }

private:
    std::atomic<bool> ready_{false};
    std::atomic<uint64_t> published_{0};
    std::atomic<uint64_t> payload_bytes_{0};
};

}  // namespace

// Real RocksDB OutboxRelay::relayOnce() latency. Staging is completed outside
// the measured interval; the parameter is the number of pending writers in
// the bounded batch.
BENCHMARK_DEFINE_F(CdcPipelineBenchFixture, RealRocksDB_OutboxRelay)(
        benchmark::State& state) {
    const int batch_writers = static_cast<int>(state.range(0));
    OutboxRelayConfig relay_config;
    relay_config.batch_size = static_cast<std::size_t>(batch_writers);
    relay_config.poll_interval = std::chrono::milliseconds(1);
    relay_config.instance_id = "bench-real-outbox-relay";
    OutboxWriter writer(db_->getRawDB());
    OutboxRelay relay(db_->getRawDB(), nullptr, *changefeed_, relay_config);

    std::vector<double> samples_us;
    uint64_t staged = 0;
    uint64_t relayed = 0;
    double elapsed_seconds = 0.0;
    for (auto _ : state) {
        for (int writer_id = 0; writer_id < batch_writers; ++writer_id) {
            auto transaction = db_->beginTransaction();
            if (!transaction) {
                state.SkipWithError("Outbox transaction creation failed");
                return;
            }
            OutboxRecord record;
            record.collection = "bench";
            record.key =
                "outbox:" + std::to_string(state.iterations()) + ":" +
                std::to_string(writer_id);
            record.value = R"({"workload":"outbox-relay"})";
            record.event_type = Changefeed::ChangeEventType::EVENT_PUT;
            writer.writeToOutbox(*transaction, record);
            if (!transaction->commit()) {
                state.SkipWithError("Outbox transaction commit failed");
                return;
            }
            ++staged;
        }

        const auto start = std::chrono::steady_clock::now();
        const auto batch_relayed = relay.relayOnce();
        const auto end = std::chrono::steady_clock::now();
        benchmark::DoNotOptimize(batch_relayed);
        // relayOnce is bounded by the configured batch and can legitimately
        // publish fewer records when a lease or record-specific retry
        // intervenes. Count the actual successful publications below rather
        // than turning that production behavior into a benchmark failure.
        const double seconds =
            std::chrono::duration<double>(end - start).count();
        elapsed_seconds += seconds;
        samples_us.push_back(seconds * 1e6);
        state.SetIterationTime(seconds);
        relayed += batch_relayed;
    }

    state.counters["writers_in_batch"] = static_cast<double>(batch_writers);
    state.counters["outbox_staged"] = static_cast<double>(staged);
    state.counters["outbox_relayed"] = static_cast<double>(relayed);
    themis::bench::cdc_real::publishLatencyCounters(
        state, samples_us, relayed, elapsed_seconds);
    themis::bench::cdc_real::publishRocksDbMemoryCounters(state, *db_);
}

BENCHMARK_REGISTER_F(CdcPipelineBenchFixture, RealRocksDB_OutboxRelay)
    ->Arg(1)
    ->Arg(8)
    ->Arg(32)
    ->Unit(benchmark::kMicrosecond)
    ->UseManualTime()
    ->Repetitions(5);

// Bounded transport hand-off after an actual RocksDB listEvents scan. The
// inline transport deliberately reports only in-process hand-off cost; it is
// not a claim about Kafka, WebSocket, or network delivery latency.
BENCHMARK_DEFINE_F(CdcPipelineBenchFixture,
                   RealRocksDB_ConsumerTransportFanout)(
        benchmark::State& state) {
    const int consumers = static_cast<int>(state.range(0));
    constexpr int kEvents = 256;
    seedEvents(kEvents);

    std::vector<std::unique_ptr<InlineCountingTransport>> transports;
    transports.reserve(static_cast<std::size_t>(consumers));
    for (int consumer = 0; consumer < consumers; ++consumer) {
        auto transport = std::make_unique<InlineCountingTransport>();
        if (!transport->start()) {
            state.SkipWithError("Inline benchmark transport failed to start");
            return;
        }
        transports.push_back(std::move(transport));
    }

    std::vector<double> samples_us;
    uint64_t list_work = 0;
    uint64_t deliveries = 0;
    uint64_t payload_bytes = 0;
    double elapsed_seconds = 0.0;
    for (auto _ : state) {
        Changefeed::ListOptions options;
        options.from_sequence = 0;
        options.limit = kEvents;
        options.long_poll_ms = 0;

        const auto start = std::chrono::steady_clock::now();
        const auto events = changefeed_->listEvents(options);
        list_work += events.size();
        for (const auto& transport : transports) {
            for (const auto& event : events) {
                if (!transport->publish(event)) {
                    state.SkipWithError("Inline transport rejected a delivery");
                    return;
                }
                ++deliveries;
                payload_bytes +=
                    event.key.size() + event.value.value_or("").size();
            }
        }
        const auto end = std::chrono::steady_clock::now();
        benchmark::DoNotOptimize(events);
        const double seconds =
            std::chrono::duration<double>(end - start).count();
        elapsed_seconds += seconds;
        samples_us.push_back(seconds * 1e6);
        state.SetIterationTime(seconds);
    }

    state.counters["consumers"] = static_cast<double>(consumers);
    state.counters["fanout_deliveries"] =
        static_cast<double>(deliveries);
    state.counters["scan_work_events_returned"] =
        static_cast<double>(list_work);
    state.counters["transport_payload_bytes"] =
        static_cast<double>(payload_bytes);
    themis::bench::cdc_real::publishLatencyCounters(
        state, samples_us, deliveries, elapsed_seconds);
    themis::bench::cdc_real::publishRocksDbMemoryCounters(state, *db_);
}

BENCHMARK_REGISTER_F(CdcPipelineBenchFixture,
                     RealRocksDB_ConsumerTransportFanout)
    ->Arg(1)
    ->Arg(8)
    ->Arg(32)
    ->Unit(benchmark::kMicrosecond)
    ->UseManualTime()
    ->Repetitions(5);

BENCHMARK_MAIN();
