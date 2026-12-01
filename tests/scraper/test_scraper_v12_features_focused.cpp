/**
 * @file test_scraper_v12_features_focused.cpp
 * @brief Focused contract tests for scraper plugin public API.
 */

#include <gtest/gtest.h>

#include "scraper/scraper_plugin.h"

#include <algorithm>
#include <memory>
#include <stdexcept>
#include <string>

using namespace themis::scraper;

TEST(ScraperV12Contract, PluginStartsUninitialized) {
    ScraperPlugin plugin;
    EXPECT_FALSE(plugin.isInitialized());
}

TEST(ScraperV12Contract, ResetKeepsPluginInSafeState) {
    ScraperPlugin plugin;
    plugin.reset();
    EXPECT_FALSE(plugin.isInitialized());
    EXPECT_TRUE(plugin.getResults().empty());
}

namespace {

class RejectingWriter final : public IScraperMetadataWriter {
public:
    WriteResult write(
        const ScraperRelationalRecord&,
        const ScraperGraphNode&,
        const std::vector<ScraperGraphEdge>&,
        const ScraperVectorRecord&) override {
        WriteResult result;
        result.error = "durable write rejected";
        return result;
    }

    bool flush() override { return false; }
};

class LegacyApiClient final : public IScraperApiClient {
public:
    std::vector<ApiResult> fetchAll(
        const ApiEndpointConfig&, const std::string&) override {
        ++calls;
        return {};
    }

    int calls = 0;
};

ScraperConfig makeDirectConfig() {
    ScraperConfig cfg;
    cfg.seed_urls = {"https://example.test/document"};
    cfg.gap_context.keywords = {"quality"};
    cfg.search_options.enabled = false;
    cfg.crawl_options.max_pages = 3;
    cfg.crawl_options.request_delay_ms = 0;
    return cfg;
}

} // namespace

TEST(ScraperV12Contract, InvalidQualityThresholdFailsInitialization) {
    ScraperPlugin plugin;
    ScraperConfig cfg = makeDirectConfig();
    cfg.llm_options.quality_threshold = 1.1;

    EXPECT_FALSE(plugin.initialize(cfg));
    EXPECT_FALSE(plugin.isInitialized());
}

TEST(ScraperV12Contract, MissingConfiguredCatalogFailsInitialization) {
    ScraperPlugin plugin;
    ScraperConfig cfg = makeDirectConfig();
    cfg.gov_sources.custom_catalog_path =
        "/definitely/missing/themis-scraper-catalog.yaml";

    EXPECT_FALSE(plugin.initialize(cfg));
    EXPECT_FALSE(plugin.isInitialized());
}

TEST(ScraperV12Contract, CatalogApiSourceRequiresApiCapability) {
    ScraperPlugin plugin(
        std::make_shared<InMemoryLLMEvaluator>(),
        std::make_shared<InMemoryScraperMetadataWriter>(),
        std::make_shared<InMemorySearchEngine>(),
        nullptr, nullptr);
    ScraperConfig cfg = makeDirectConfig();
    cfg.seed_urls.clear();
    cfg.gov_sources.source_ids = {"bundestag_dip"};

    EXPECT_FALSE(plugin.initialize(cfg));
    EXPECT_FALSE(plugin.isInitialized());
}

TEST(ScraperV12Contract, CrawlPageBudgetIsBoundedAndObservable) {
    ScraperPlugin plugin;
    ScraperConfig cfg = makeDirectConfig();
    cfg.seed_urls = {
        "https://example.test/one",
        "https://example.test/two",
        "https://example.test/three",
    };
    cfg.crawl_options.max_pages = 2;
    plugin.setHttpFetch([](const std::string&, const std::string&) {
        return "<html><body>quality evidence repeated sufficiently for a valid document "
               "quality evidence repeated sufficiently for a valid document</body></html>";
    });

    auto sink = std::make_shared<ListeningScraperDiagnosticSink>();
    plugin.setDiagnosticSink(sink);
    ASSERT_TRUE(plugin.initialize(cfg));
    const auto stats = plugin.scrape();

    EXPECT_EQ(stats.urls_visited, 2);
    EXPECT_GE(stats.urls_skipped, 0);
    const auto events = sink->snapshot();
    EXPECT_TRUE(std::any_of(
        events.begin(), events.end(),
        [](const ScraperDiagnosticEvent& event) {
            return event.error == ScraperError::kPaginationLimit;
        }));
}

TEST(ScraperV12Contract, InvalidEvaluatorScoresFailClosed) {
    auto evaluator = std::make_shared<InMemoryLLMEvaluator>();
    EvaluationResult invalid;
    invalid.quality_score = 2.0;
    invalid.gap_relevance = 0.5;
    evaluator->setDefaultResult(invalid);
    ScraperPlugin plugin(evaluator,
                         std::make_shared<InMemoryScraperMetadataWriter>(),
                         nullptr, nullptr, nullptr);
    ScraperConfig cfg = makeDirectConfig();
    plugin.setHttpFetch([](const std::string&, const std::string&) {
        return "<html><body>quality evidence repeated sufficiently for a valid document "
               "quality evidence repeated sufficiently for a valid document</body></html>";
    });

    ASSERT_TRUE(plugin.initialize(cfg));
    const auto stats = plugin.scrape();

    EXPECT_EQ(stats.docs_accepted, 0);
    EXPECT_EQ(stats.docs_discarded, 1);
    EXPECT_EQ(stats.evaluation_errors, 1);
    EXPECT_EQ(stats.docs_written, 0);
}

TEST(ScraperV12Contract, EvaluatorCannotDisableConfiguredQualityThreshold) {
    auto evaluator = std::make_shared<InMemoryLLMEvaluator>();
    EvaluationResult below_threshold_but_unmarked;
    below_threshold_but_unmarked.quality_score = 0.1;
    below_threshold_but_unmarked.gap_relevance = 0.9;
    evaluator->setDefaultResult(below_threshold_but_unmarked);
    auto writer = std::make_shared<InMemoryScraperMetadataWriter>();
    ScraperPlugin plugin(evaluator, writer, nullptr, nullptr, nullptr);
    ScraperConfig cfg = makeDirectConfig();
    cfg.llm_options.quality_threshold = 0.65;
    plugin.setHttpFetch([](const std::string&, const std::string&) {
        return "<html><body>quality evidence repeated sufficiently for a valid document "
               "quality evidence repeated sufficiently for a valid document</body></html>";
    });

    ASSERT_TRUE(plugin.initialize(cfg));
    const auto stats = plugin.scrape();

    EXPECT_EQ(stats.docs_accepted, 0);
    EXPECT_EQ(stats.docs_discarded, 1);
    EXPECT_EQ(stats.docs_written, 0);
    EXPECT_TRUE(writer->relationalRecords().empty());
}

TEST(ScraperV12Contract, DegradedEvaluationAndFlushFailureAreReported) {
    auto evaluator = std::make_shared<InMemoryLLMEvaluator>();
    EvaluationResult fallback;
    fallback.quality_score = 0.9;
    fallback.gap_relevance = 0.9;
    fallback.used_fallback = true;
    fallback.fallback_reason = "test fallback";
    evaluator->setDefaultResult(fallback);
    ScraperPlugin plugin(evaluator, std::make_shared<RejectingWriter>(),
                         nullptr, nullptr, nullptr);
    ScraperConfig cfg = makeDirectConfig();
    plugin.setHttpFetch([](const std::string&, const std::string&) {
        return "<html><body>quality evidence repeated sufficiently for a valid document "
               "quality evidence repeated sufficiently for a valid document</body></html>";
    });

    auto sink = std::make_shared<ListeningScraperDiagnosticSink>();
    plugin.setDiagnosticSink(sink);
    ASSERT_TRUE(plugin.initialize(cfg));
    const auto stats = plugin.scrape();

    EXPECT_EQ(stats.write_errors, 1);
    EXPECT_EQ(stats.flush_errors, 1);
    EXPECT_GE(stats.degraded_operations, 3);
    EXPECT_GE(sink->size(), 3u);
}

TEST(ScraperV12Contract, ScriptContentIsNotIncludedAfterClosingTag) {
    ScraperPlugin plugin;
    ScraperConfig cfg = makeDirectConfig();
    cfg.gap_context.keywords = {"visiblequality"};
    plugin.setHttpFetch([](const std::string&, const std::string&) {
        return "<html><body><script>hiddenquality hiddenquality</script>"
               "<br><p>visiblequality visiblequality visiblequality visiblequality "
               "visiblequality visiblequality visiblequality visiblequality</p>"
               "<p>Additional visible content for the extraction quality gate.</p>"
               "</body></html>";
    });

    ASSERT_TRUE(plugin.initialize(cfg));
    plugin.scrape();

    ASSERT_EQ(plugin.getResults().size(), 1u);
    EXPECT_EQ(plugin.getResults()[0].extracted_text.find("hiddenquality"),
              std::string::npos);
    EXPECT_NE(plugin.getResults()[0].extracted_text.find("visiblequality"),
              std::string::npos);
}

TEST(ScraperV12Contract, ApiClientRejectsNonObjectAndEmptyItems) {
    HttpScraperApiClient client(
        [](const std::string&, const std::string&,
           const std::map<std::string, std::string>&, const std::string&) {
            return R"({"results":[42,{},{"title":"valid"}]})";
        });
    ApiEndpointConfig cfg;
    cfg.url = "https://example.test/api";
    cfg.max_pages = 1;

    EXPECT_THROW(client.fetchAll(cfg, ""), std::runtime_error);
}

TEST(ScraperV12Contract, ApiCursorRepetitionFailsExplicitlyAtFiniteBound) {
    int calls = 0;
    HttpScraperApiClient client(
        [&](const std::string&, const std::string&,
            const std::map<std::string, std::string>&, const std::string&) {
            ++calls;
            return R"({"results":[{"title":"valid"}],"next":"same"})";
        });
    ApiEndpointConfig cfg;
    cfg.url = "https://example.test/api";
    cfg.pagination_mode = "cursor";
    cfg.page_param = "cursor";
    cfg.cursor_field = "next";
    cfg.max_pages = 50;

    EXPECT_THROW(client.fetchAll(cfg, ""), std::runtime_error);
    EXPECT_EQ(calls, 2);
}

TEST(ScraperV12Contract, ApiCrossOriginNextUrlIsRejected) {
    HttpScraperApiClient client(
        [](const std::string&, const std::string&,
           const std::map<std::string, std::string>&, const std::string&) {
            return R"({"results":[{"title":"valid"}],"next":"https://evil.test/api"})";
        });
    ApiEndpointConfig cfg;
    cfg.url = "https://example.test/api";
    cfg.pagination_mode = "cursor";
    cfg.next_url_field = "next";
    cfg.max_pages = 2;
    cfg.headers["Authorization"] = "******";

    EXPECT_THROW(client.fetchAll(cfg, ""), std::runtime_error);
}

TEST(ScraperV12Contract, ApiPostPaginationUsesBodyBoundedPages) {
    int calls = 0;
    HttpScraperApiClient client(
        [&](const std::string&, const std::string& method,
            const std::map<std::string, std::string>&, const std::string& body) {
            ++calls;
            EXPECT_EQ(method, "POST");
            EXPECT_NE(body.find("\"query\":\"quality\""), std::string::npos);
            if (calls == 2) {
                EXPECT_NE(body.find("\"page\":2"), std::string::npos);
            }
            return R"({"results":[{"title":"valid","body":"evidence"}]})";
        });
    ApiEndpointConfig cfg;
    cfg.url = "https://example.test/api";
    cfg.method = "POST";
    cfg.pagination_mode = "page";
    cfg.max_pages = 2;

    const auto results = client.fetchAll(cfg, "quality");
    EXPECT_EQ(results.size(), 2u);
    EXPECT_EQ(calls, 2);
}

TEST(ScraperV12Contract, ApiSeedsShareOneGlobalPageBudget) {
    auto api = std::make_shared<InMemoryScraperApiClient>();
    ScraperPlugin plugin(
        std::make_shared<InMemoryLLMEvaluator>(),
        std::make_shared<InMemoryScraperMetadataWriter>(),
        std::make_shared<InMemorySearchEngine>(),
        nullptr, api);
    ScraperConfig cfg = makeDirectConfig();
    cfg.seed_urls = {
        "https://example.test/api/one",
        "https://example.test/api/two",
    };
    cfg.crawl_options.render_mode = ScraperRenderMode::API_JSON;
    cfg.crawl_options.max_pages = 1;
    auto sink = std::make_shared<ListeningScraperDiagnosticSink>();
    plugin.setDiagnosticSink(sink);

    ASSERT_TRUE(plugin.initialize(cfg));
    plugin.scrape();

    EXPECT_EQ(api->callCount(), 1);
    const auto events = sink->snapshot();
    EXPECT_TRUE(std::any_of(
        events.begin(), events.end(),
        [](const ScraperDiagnosticEvent& event) {
            return event.error == ScraperError::kPaginationLimit;
        }));
}

TEST(ScraperV12Contract, EmptyApiSeedDoesNotConsumeItsUnusedAllowance) {
    auto api = std::make_shared<InMemoryScraperApiClient>();
    ScraperPlugin plugin(
        std::make_shared<InMemoryLLMEvaluator>(),
        std::make_shared<InMemoryScraperMetadataWriter>(),
        std::make_shared<InMemorySearchEngine>(),
        nullptr, api);
    ScraperConfig cfg = makeDirectConfig();
    cfg.seed_urls = {
        "https://example.test/api/one",
        "https://example.test/api/two",
    };
    cfg.crawl_options.render_mode = ScraperRenderMode::API_JSON;
    cfg.crawl_options.max_pages = 3;

    ASSERT_TRUE(plugin.initialize(cfg));
    plugin.scrape();

    EXPECT_EQ(api->callCount(), 2);
}

TEST(ScraperV12Contract, UnreportingApiClientIsChargedConservatively) {
    auto api = std::make_shared<LegacyApiClient>();
    ScraperPlugin plugin(
        std::make_shared<InMemoryLLMEvaluator>(),
        std::make_shared<InMemoryScraperMetadataWriter>(),
        std::make_shared<InMemorySearchEngine>(),
        nullptr, api);
    ScraperConfig cfg = makeDirectConfig();
    cfg.seed_urls = {
        "https://example.test/api/one",
        "https://example.test/api/two",
    };
    cfg.crawl_options.render_mode = ScraperRenderMode::API_JSON;
    cfg.crawl_options.max_pages = 3;

    ASSERT_TRUE(plugin.initialize(cfg));
    plugin.scrape();

    EXPECT_EQ(api->calls, 1);
}
