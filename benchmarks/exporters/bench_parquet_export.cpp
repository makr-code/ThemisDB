#include <benchmark/benchmark.h>

#include "analytics/analytics_export.h"
#include "analytics/arrow_export.h"
#include "benchmark_cleanup.h"

#include <array>
#include <exception>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <system_error>
#include <variant>
#include <vector>

using themis::analytics::ArrowRecordBatch;
using themis::analytics::ExportFormat;
using themis::analytics::ExportOptions;
using themis::analytics::ExportStatus;
using themis::analytics::ExporterFactory;

namespace {

constexpr std::size_t kRows = 1'000'000;

const ArrowRecordBatch& syntheticDataset1M() {
    static const ArrowRecordBatch batch = [] {
        ArrowRecordBatch b;
        b.addColumn({"id", ArrowRecordBatch::DataType::INT64, false});
        b.addColumn({"value", ArrowRecordBatch::DataType::DOUBLE, false});
        b.addColumn({"category", ArrowRecordBatch::DataType::STRING, false});
        b.addColumn({"active", ArrowRecordBatch::DataType::BOOLEAN, false});

        std::vector<std::variant<std::nullptr_t, int64_t, double, std::string, bool>> row(4);
        static constexpr std::array<const char*, 8> categories{
            "alpha", "beta", "gamma", "delta", "epsilon", "zeta", "eta", "theta"};

        for (std::size_t i = 0; i < kRows; ++i) {
            row[0] = static_cast<int64_t>(i);
            row[1] = static_cast<double>(i % 10'000) * 0.01;
            row[2] = std::string(categories[i % categories.size()]);
            row[3] = (i % 2) == 0;
            b.appendRow(row);
        }
        return b;
    }();
    return batch;
}

} // namespace

static void BM_ParquetExport_1M(benchmark::State& state) {
#ifdef THEMIS_HAS_ARROW
    const auto& batch = syntheticDataset1M();
    std::unique_ptr<themis::bench::ScopedBenchmarkDirectory> directory;
    try {
        directory = std::make_unique<themis::bench::ScopedBenchmarkDirectory>(
            std::filesystem::temp_directory_path(), "bench_parquet_export");
    } catch (const std::exception& error) {
        state.SkipWithError(error.what());
        return;
    }
    const std::string output_path =
        (directory->path() / "bench_parquet_export_1m.parquet").string();

    auto exporter = ExporterFactory::createExporter(ExportFormat::FMT_ARROW_PARQUET);
    if (!exporter) {
        state.SkipWithError("Parquet exporter unavailable");
        return;
    }

    ExportOptions options;
    options.format = ExportFormat::FMT_ARROW_PARQUET;
    options.compress = true;
    options.compression_codec = "zstd";
    options.compression_level = 3;
    options.batch_size = 10'000;

    for (auto _ : state) {
        const auto result = exporter->exportToFile(batch, output_path, options);
        if (result.status != ExportStatus::SUCCESS || result.rows_exported != kRows) {
            const std::string error = result.status != ExportStatus::SUCCESS
                ? result.message
                : "Parquet exporter did not report all rows as exported";
            state.SkipWithError(error.c_str());
            break;
        }
        benchmark::DoNotOptimize(result.bytes_written);
        std::error_code cleanup_error;
        const bool removed = std::filesystem::remove(output_path, cleanup_error);
        if (cleanup_error || !removed) {
            const std::string error = "Failed to remove benchmark Parquet output" +
                (cleanup_error ? ": " + cleanup_error.message() : ": file was not present");
            state.SkipWithError(error.c_str());
            break;
        }
    }

    state.SetItemsProcessed(static_cast<int64_t>(state.iterations() * kRows));
    state.SetLabel("Parquet/1M rows");
#else
    state.SkipWithError("THEMIS_HAS_ARROW is required for Parquet export benchmark");
#endif
}

BENCHMARK(BM_ParquetExport_1M)->Unit(benchmark::kMillisecond);

BENCHMARK_MAIN();
