/**
 * @file test_peft_subprocess_backend.cpp
 * @brief Focused tests for PeftSubprocessTrainingBackend: request validation,
 *        JSONL/job export, protocol parsing, argv building, and real
 *        subprocess runs against a small protocol-emitting Python fixture
 *        (test fixture only; it does not train anything).
 */

// Copyright 2025 ThemisDB
// Licensed under MIT License

#include "llm/lora_framework/peft_subprocess_backend.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "../../src/llm/lora_framework/peft_windows_process_utils.h"
#endif

namespace fs = std::filesystem;
using json = nlohmann::json;
using themis::llm::lora::AdapterTrainingMethod;
using themis::llm::lora::PeftSubprocessBackendConfig;
using themis::llm::lora::PeftSubprocessTrainingBackend;
using themis::llm::lora::ProtocolMessage;
using themis::llm::lora::TrainingJobRequest;
using themis::llm::lora::TrainingProgress;
using Backend = PeftSubprocessTrainingBackend;

namespace {

class TempDir {
public:
    TempDir() {
        std::random_device rd;
        for (int attempt = 0; attempt < 8; ++attempt) {
            const auto candidate = fs::temp_directory_path() /
                ("themis_peft_backend_" + std::to_string(rd()) + std::to_string(rd()));
            std::error_code ec;
            if (fs::create_directory(candidate, ec)) {
                path_ = candidate;
                return;
            }
        }
        throw std::runtime_error("cannot create exclusive test directory");
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path_, ec);
    }
    const fs::path& path() const { return path_; }

private:
    fs::path path_;
};

void writeFile(const fs::path& p, const std::string& text) {
    std::ofstream out(p, std::ios::binary);
    out << text;
}

std::string readFile(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

std::vector<std::string> readLines(const fs::path& p) {
    std::ifstream in(p);
    std::vector<std::string> lines;
    for (std::string l; std::getline(in, l);) {
        lines.push_back(l);
    }
    return lines;
}

TrainingJobRequest makeRequest(const fs::path& work_root, std::size_t n = 10) {
    TrainingJobRequest r;
    r.job_id = "job-1";
    r.adapter_id = "legal_de.v1";
    for (std::size_t i = 0; i < n; ++i) {
        themis::llm::lora::TrainingDataSample s;
        s.input = "question " + std::to_string(i);
        s.output = "answer " + std::to_string(i);
        r.data.samples.push_back(s);
    }
    r.data.dataset_name = "ds-1";
    r.base_model = "org/base";
    r.base_model_gguf = "/models/base.gguf";
    r.output_dir = (work_root / "legal_de.v1" / "job-1").string();
    r.holdout_fraction = 0.2;
    r.seed = 7;
    return r;
}

/// Locate a python3 interpreter for the subprocess tests (no PATH lookup magic).
std::string findPython() {
    if (const char* configured = std::getenv("THEMIS_TEST_PYTHON")) {
        std::error_code ec;
        if (fs::is_regular_file(configured, ec)) return configured;
    }
    for (const char* p : {"/usr/bin/python3", "/usr/local/bin/python3", "/bin/python3"}) {
        std::error_code ec;
        if (fs::is_regular_file(p, ec)) {
            return p;
        }
    }
    return {};
}

// Protocol-emitting fixture. Modes are selected via job.json "adapter_id"
// (training) or the presence of "package_dir" (convert-only).
constexpr const char* kFakeTrainer = R"PY(
import json, os, sys, time
args = sys.argv[1:]
cfg = json.load(open(args[args.index("--config") + 1]))
out = sys.stdout
def emit(prefix, obj):
    out.write(prefix + json.dumps(obj) + "\n"); out.flush()
sys.stderr.write("fixture stderr line\n"); sys.stderr.flush()
if "--convert-only" in args:
    with open(cfg["output_gguf"], "wb") as fh: fh.write(b"GGUF")
    emit("THEMIS_RESULT ", {"success": True, "error": "", "gguf_adapter_path": cfg["output_gguf"],
                            "metadata": cfg["themis_metadata"]})
    sys.exit(0)
mode = cfg["adapter_id"]
if mode == "hang":
    emit("THEMIS_PROGRESS ", {"progress": 0.1, "step": 1, "total_steps": 10, "train_loss": 2.0,
                              "eval_loss": -1.0, "phase": "train"})
    time.sleep(600)
if mode == "crash":
    sys.stderr.write("Traceback: boom\n"); sys.exit(1)
if mode == "noimprove":
    emit("THEMIS_RESULT ", {"success": False, "error": "adapter did not improve", "eval_loss": 2.0,
                            "baseline_eval_loss": 1.9, "train_samples": 8, "eval_samples": 2})
    sys.exit(3)
if mode == "chatty":
    out.write("x" * (5 * 1024 * 1024) + "\n"); out.flush()
train = [json.loads(l) for l in open(cfg["train_file"]) if l.strip()]
evals = [json.loads(l) for l in open(cfg["eval_file"]) if l.strip()]
emit("THEMIS_PROGRESS ", {"progress": 0.5, "step": 1, "total_steps": 2, "train_loss": 1.5,
                          "eval_loss": -1.0, "phase": "train"})
print("stray stdout line")
d = cfg["output_dir"]
os.makedirs(os.path.join(d, "package"), exist_ok=True)
st = os.path.join(d, "package", "adapter_model.safetensors")
gg = os.path.join(d, "adapter.gguf")
open(st, "wb").write(b"x"); open(gg, "wb").write(b"GGUF")
config = os.path.join(d, "package", "adapter_config.json")
if mode == "sidecar_directory":
    os.makedirs(config, exist_ok=True)
elif mode != "missing_sidecar" and not os.path.lexists(config):
    open(config, "w").write('{"peft_type":"LORA"}')
emit("THEMIS_RESULT ", {"success": True, "error": "", "gguf_adapter_path": gg, "safetensors_path": st,
                        "manifest_path": os.path.join(d, "adapter.manifest.json"),
                        "peft_adapter_dir": os.path.join(d, "peft"), "train_loss": 1.25,
                        "eval_loss": 1.5, "eval_perplexity": 4.48, "baseline_eval_loss": None,
                        "train_samples": len(train), "eval_samples": len(evals),
                        "rank_pattern": {"m.q_proj": 4}, "echo_job": cfg})
)PY";

class BackendFixture : public ::testing::Test {
protected:
    void SetUp() override {
        work_root = tmp.path() / "work";
        fs::create_directories(work_root);
        script = tmp.path() / "fake_trainer.py";
        writeFile(script, kFakeTrainer);
        convert = tmp.path() / "convert_lora_to_gguf.py";
        writeFile(convert, "# placeholder path; fixture never runs it\n");
        cfg.python_executable = findPython();
        cfg.script_path = script.string();
        cfg.convert_script_path = convert.string();
        cfg.base_model = "org/base";
        cfg.work_root = work_root.string();
        cfg.kill_grace = std::chrono::seconds(1);
    }

    TempDir tmp;
    fs::path work_root;
    fs::path script;
    fs::path convert;
    PeftSubprocessBackendConfig cfg;
};

}  // namespace

// ── Validation ───────────────────────────────────────────────────────────────

TEST_F(BackendFixture, ValidRequestPasses) {
    EXPECT_EQ(Backend::validateRequest(makeRequest(work_root), cfg), "");
}

TEST_F(BackendFixture, ValidationErrors) {
    struct Case {
        const char* expect;
        std::function<void(TrainingJobRequest&, PeftSubprocessBackendConfig&)> mutate;
    };
    const std::vector<Case> cases = {
        {"adapter_id", [](auto& r, auto&) { r.adapter_id = "../evil"; }},
        {"adapter_id", [](auto& r, auto&) { r.adapter_id = std::string(129, 'a'); }},
        {"adapter_id", [](auto& r, auto&) { r.adapter_id = ""; }},
        {"at least 2", [](auto& r, auto&) { r.data.samples.resize(1); }},
        {"empty input", [](auto& r, auto&) { r.data.samples[3].output = "  "; }},
        {"holdout", [](auto& r, auto&) { r.holdout_fraction = 0.0; }},
        {"holdout", [](auto& r, auto&) { r.holdout_fraction = 0.51; }},
        {"rank", [](auto& r, auto&) { r.hyperparameters.rank = 0; }},
        {"alpha", [](auto& r, auto&) { r.hyperparameters.alpha = 0.0f; }},
        {"dropout", [](auto& r, auto&) { r.hyperparameters.dropout = 1.0f; }},
        {"learning_rate", [](auto& r, auto&) { r.hyperparameters.learning_rate = -1.0f; }},
        {"num_epochs", [](auto& r, auto&) { r.hyperparameters.num_epochs = 0; }},
        {"batch_size", [](auto& r, auto&) { r.hyperparameters.batch_size = 0; }},
        {"max_seq_length", [](auto& r, auto&) { r.hyperparameters.max_seq_length = 4; }},
        {"target_rank", [](auto& r, auto&) { r.adalora.target_rank = r.adalora.init_rank + 1; }},
        {"delta_t", [](auto& r, auto&) { r.adalora.delta_t = 0; }},
        {"beta1", [](auto& r, auto&) { r.adalora.beta1 = 1.0; }},
        {"base_model", [](auto& r, auto& c) { r.base_model.clear(); c.base_model.clear(); }},
        {"not inside work_root", [](auto& r, auto&) { r.output_dir = "/tmp/elsewhere"; }},
        {"not inside work_root", [](auto& r, auto& c) { r.output_dir = c.work_root + "/../escape"; }},
        {"not inside work_root", [](auto& r, auto& c) { r.output_dir = c.work_root; }},
        {"output_dir", [](auto& r, auto&) { r.output_dir.clear(); }},
        {"trainer script", [](auto&, auto& c) { c.script_path = "/nonexistent/train.py"; }},
        {"convert_lora_to_gguf", [](auto&, auto& c) { c.convert_script_path.clear(); }},
    };
    for (const auto& tc : cases) {
        auto r = makeRequest(work_root);
        auto c = cfg;
        tc.mutate(r, c);
        const std::string err = Backend::validateRequest(r, c);
        EXPECT_NE(err.find(tc.expect), std::string::npos) << "expected '" << tc.expect << "', got '" << err << "'";
    }
}

TEST_F(BackendFixture, AdaLoraChecksSkippedForPlainLora) {
    auto r = makeRequest(work_root);
    r.method = AdapterTrainingMethod::LoRA;
    r.adalora.delta_t = 0;
    EXPECT_EQ(Backend::validateRequest(r, cfg), "");
}

TEST_F(BackendFixture, TrainRejectsInvalidRequestWithoutSpawning) {
    Backend backend(cfg);
    auto r = makeRequest(work_root);
    r.adapter_id = "bad id";
    std::atomic<bool> cancel{false};
    const auto res = backend.train(r, {}, cancel);
    EXPECT_FALSE(res.success);
    EXPECT_NE(res.error.find("invalid training request"), std::string::npos);
    EXPECT_TRUE(std::isnan(res.eval_loss));
    EXPECT_FALSE(fs::exists(r.output_dir));
}

TEST_F(BackendFixture, ExistingInputEntriesAreNotRemoved) {
    Backend backend(cfg);
    std::atomic<bool> cancel{false};
    for (const bool directory : {false, true}) {
        auto r = makeRequest(work_root);
        r.output_dir = (work_root / (directory ? "dir" : "file")).string();
        const auto input = fs::path(r.output_dir) / "input";
        fs::create_directories(r.output_dir);
        if (directory) {
            fs::create_directory(input);
            writeFile(input / "sentinel", "owned by caller");
        } else {
            writeFile(input, "owned by caller");
        }
        const auto result = backend.train(r, {}, cancel);
        EXPECT_FALSE(result.success);
        EXPECT_NE(result.error.find("exclusive input directory"), std::string::npos);
        EXPECT_EQ(readFile(directory ? input / "sentinel" : input), "owned by caller");
    }
}

TEST_F(BackendFixture, CreatedInputIsCleanedOnExportAndLaunchFailure) {
    if (cfg.python_executable.empty()) cfg.python_executable = "unused-interpreter";
    Backend backend(cfg);
    std::atomic<bool> cancel{false};
    auto invalid = makeRequest(work_root);
    invalid.data.samples[0].input = std::string("invalid \xff");
    auto result = backend.train(invalid, {}, cancel);
    EXPECT_FALSE(result.success);
    EXPECT_NE(result.error.find("UTF-8"), std::string::npos) << result.error;
    EXPECT_FALSE(fs::exists(fs::path(invalid.output_dir) / "input"));

    cfg.python_executable = (tmp.path() / "missing-interpreter").string();
    Backend missing(cfg);
    auto request = makeRequest(work_root);
    request.output_dir = (work_root / "launch-failure").string();
    result = missing.train(request, {}, cancel);
    EXPECT_FALSE(result.success);
    EXPECT_NE(result.error.find("cannot start trainer"), std::string::npos) << result.error;
    EXPECT_FALSE(fs::exists(fs::path(request.output_dir) / "input"));
}

#ifndef _WIN32
TEST_F(BackendFixture, ExistingInputSymlinkIsNotRemoved) {
    auto request = makeRequest(work_root);
    fs::create_directories(request.output_dir);
    const auto target = tmp.path() / "caller-data";
    fs::create_directory(target);
    writeFile(target / "sentinel", "unchanged");
    const auto input = fs::path(request.output_dir) / "input";
    fs::create_directory_symlink(target, input);
    Backend backend(cfg);
    std::atomic<bool> cancel{false};
    const auto result = backend.train(request, {}, cancel);
    EXPECT_FALSE(result.success);
    EXPECT_TRUE(fs::is_symlink(input));
    EXPECT_EQ(readFile(target / "sentinel"), "unchanged");
}
#endif

TEST(PeftSubprocessBackendPaths, IsWithinRoot) {
    TempDir t;
    EXPECT_TRUE(Backend::isWithinRoot(t.path() / "a" / "b", t.path()));
    EXPECT_FALSE(Backend::isWithinRoot(t.path(), t.path()));
    EXPECT_FALSE(Backend::isWithinRoot(t.path() / "a" / ".." / "..", t.path()));
    EXPECT_FALSE(Backend::isWithinRoot(t.path().string() + "-sibling", t.path()));
    EXPECT_FALSE(Backend::isWithinRoot("", t.path()));
#ifndef _WIN32
    fs::create_directories(t.path() / "outside");
    fs::create_directories(t.path() / "root");
    fs::create_directory_symlink(t.path() / "outside", t.path() / "root" / "link");
    EXPECT_FALSE(Backend::isWithinRoot(t.path() / "root" / "link" / "x", t.path() / "root"));
#endif
}

TEST(PeftSubprocessBackendIds, AdapterIdRule) {
    EXPECT_TRUE(Backend::isValidAdapterId("A-z_0.9"));
    EXPECT_TRUE(Backend::isValidAdapterId(std::string(128, 'x')));
    EXPECT_FALSE(Backend::isValidAdapterId("a/b"));
    EXPECT_FALSE(Backend::isValidAdapterId("a b"));
    EXPECT_FALSE(Backend::isValidAdapterId("ä"));
}

// ── Split & export ──────────────────────────────────────────────────────────

TEST(PeftSubprocessBackendSplit, DeterministicDisjointComplete) {
    const auto a = Backend::splitTrainEval(100, 0.1, 42);
    const auto b = Backend::splitTrainEval(100, 0.1, 42);
    const auto c = Backend::splitTrainEval(100, 0.1, 43);
    EXPECT_EQ(a.eval, b.eval);
    EXPECT_EQ(a.train, b.train);
    EXPECT_NE(a.eval, c.eval);
    ASSERT_EQ(a.eval.size(), 10u);
    ASSERT_EQ(a.train.size(), 90u);
    std::vector<bool> seen(100, false);
    for (auto i : a.train) seen[i] = true;
    for (auto i : a.eval) {
        EXPECT_FALSE(seen[i]);
        seen[i] = true;
    }
    for (bool s : seen) EXPECT_TRUE(s);
}

TEST(PeftSubprocessBackendSplit, ClampsToAtLeastOneEach) {
    const auto s = Backend::splitTrainEval(2, 0.01, 1);
    EXPECT_EQ(s.eval.size(), 1u);
    EXPECT_EQ(s.train.size(), 1u);
    EXPECT_TRUE(Backend::splitTrainEval(1, 0.1, 1).train.empty());
    EXPECT_TRUE(Backend::splitTrainEval(10, 0.6, 1).eval.empty());
}

TEST(PeftSubprocessBackendExport, JsonlFormat) {
    TempDir t;
    std::vector<themis::llm::lora::TrainingDataSample> samples(3);
    samples[0].input = "q0";
    samples[0].output = "a0";
    samples[1].input = "q1 \"quoted\"\nline";
    samples[1].output = "a1";
    samples[1].metadata = {{"context", {"doc A", "doc B"}}, {"system", "be precise"}, {"other", 1}};
    samples[2].input = "q2";
    samples[2].output = "a2";
    samples[2].metadata = {{"context", {"doc", 5}}};  // not all strings -> ignored
    std::string err;
    const auto path = t.path() / "x.jsonl";
    ASSERT_TRUE(Backend::writeJsonl(path, samples, {2, 1, 0}, &err)) << err;
    const auto lines = readLines(path);
    ASSERT_EQ(lines.size(), 3u);
    EXPECT_EQ(json::parse(lines[0]), (json{{"input", "q2"}, {"output", "a2"}}));
    EXPECT_EQ(json::parse(lines[1]), (json{{"input", "q1 \"quoted\"\nline"},
                                           {"output", "a1"},
                                           {"context", {"doc A", "doc B"}},
                                           {"system", "be precise"}}));
    EXPECT_EQ(json::parse(lines[2]), (json{{"input", "q0"}, {"output", "a0"}}));

    EXPECT_FALSE(Backend::writeJsonl(path, samples, {3}, &err));
    EXPECT_NE(err.find("out of range"), std::string::npos);
    samples[0].input = std::string("bad \xff utf8");
    EXPECT_FALSE(Backend::writeJsonl(path, samples, {0}, &err));
    EXPECT_NE(err.find("UTF-8"), std::string::npos);
}

TEST_F(BackendFixture, JobJsonFields) {
    auto r = makeRequest(work_root);
    r.hyperparameters.learning_rate = 3e-4f;
    r.hyperparameters.target_modules = {"q_proj", "v_proj"};
    r.data.metadata = {{"themis.adapter.version", "5"},
                       {"themis.training.snapshot.merkle_root", "abc"},
                       {"themis.provenance.key_id", "k1"},
                       {"themis.nested", {{"x", 1}}},
                       {"unrelated", "drop"}};
    const json j = Backend::buildJobJson(r, cfg, "/w/train.jsonl", "/w/eval.jsonl", "/w/out");
    EXPECT_EQ(j["method"], "adalora");
    EXPECT_EQ(j["adapter_version"], "5");
    EXPECT_EQ(j["dataset_id"], "ds-1");
    EXPECT_EQ(j["base_model_gguf"], "/models/base.gguf");
    EXPECT_DOUBLE_EQ(j["learning_rate"].get<double>(), 3e-4);
    EXPECT_EQ(j["target_modules"], (json{"q_proj", "v_proj"}));
    EXPECT_EQ(j["adalora"]["deltaT"], r.adalora.delta_t);
    EXPECT_EQ(j["convert_script"], cfg.convert_script_path);
    EXPECT_EQ(j["seed"], 7);
    EXPECT_EQ(j["themis_metadata"],
              (json{{"themis.adapter.version", "5"},
                    {"themis.training.snapshot.merkle_root", "abc"},
                    {"themis.provenance.key_id", "k1"}}));
    r.method = AdapterTrainingMethod::LoRA;
    EXPECT_EQ(Backend::buildJobJson(r, cfg, "a", "b", "c")["method"], "lora");
}

TEST(PeftSubprocessBackendArgv, NoShellArgvList) {
    PeftSubprocessBackendConfig c;
    c.python_executable = "/opt/py/bin/python3";
    c.script_path = "/opt/themis/scripts/lora/themis_lora_train.py";
    const auto a = Backend::buildArgv(c, "/w/dir with space; rm -rf/job.json", false);
    EXPECT_EQ(a, (std::vector<std::string>{"/opt/py/bin/python3", "/opt/themis/scripts/lora/themis_lora_train.py",
                                           "--config", "/w/dir with space; rm -rf/job.json"}));
    const auto b = Backend::buildArgv(c, "/w/c.json", true);
    EXPECT_EQ(b.back(), "--convert-only");
}

// ── Protocol parsing ────────────────────────────────────────────────────────

TEST(PeftSubprocessBackendProtocol, ParseLines) {
    auto p = Backend::parseProtocolLine(
        "THEMIS_PROGRESS {\"progress\":0.25,\"step\":5,\"total_steps\":20,\"train_loss\":1.5,"
        "\"eval_loss\":-1.0,\"phase\":\"train\"}\r\n");
    ASSERT_TRUE(p.has_value());
    EXPECT_EQ(p->kind, ProtocolMessage::Kind::Progress);
    const TrainingProgress tp = Backend::progressFromJson(p->payload);
    EXPECT_FLOAT_EQ(tp.progress, 0.25f);
    EXPECT_EQ(tp.step, 5);
    EXPECT_EQ(tp.total_steps, 20);
    EXPECT_DOUBLE_EQ(tp.train_loss, 1.5);
    EXPECT_DOUBLE_EQ(tp.eval_loss, -1.0);
    EXPECT_EQ(tp.phase, "train");

    auto r = Backend::parseProtocolLine("THEMIS_RESULT {\"success\":true}");
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(r->kind, ProtocolMessage::Kind::Result);

    EXPECT_FALSE(Backend::parseProtocolLine("").has_value());
    EXPECT_FALSE(Backend::parseProtocolLine("loading model...").has_value());
    EXPECT_FALSE(Backend::parseProtocolLine("THEMIS_PROGRESS").has_value());
    EXPECT_FALSE(Backend::parseProtocolLine("THEMIS_PROGRESS {broken").has_value());
    EXPECT_FALSE(Backend::parseProtocolLine("THEMIS_RESULT [1,2]").has_value());
    EXPECT_FALSE(Backend::parseProtocolLine(" THEMIS_RESULT {}").has_value());
}

TEST(PeftSubprocessBackendProtocol, ProgressIsLenientAndClamped) {
    const auto tp = Backend::progressFromJson(json{{"progress", 7.0}, {"step", -3}, {"eval_loss", nullptr}});
    EXPECT_FLOAT_EQ(tp.progress, 1.0f);
    EXPECT_EQ(tp.step, 0);
    EXPECT_DOUBLE_EQ(tp.eval_loss, -1.0);
    EXPECT_TRUE(std::isnan(tp.train_loss));
}

TEST(PeftSubprocessBackendProtocol, ResultNeverFabricatesMetrics) {
    const json payload = {{"success", true},
                          {"error", ""},
                          {"gguf_adapter_path", "/o/adapter.gguf"},
                          {"safetensors_path", "/o/package/adapter_model.safetensors"},
                          {"manifest_path", "/o/adapter.manifest.json"},
                          {"train_loss", 1.0},
                          {"eval_loss", nullptr},
                          {"train_samples", 9},
                          {"eval_samples", -1},
                          {"rank_pattern", {{"m", 3}}}};
    const auto res = Backend::resultFromJson(payload);
    EXPECT_TRUE(res.success);
    EXPECT_EQ(res.gguf_adapter_path, "/o/adapter.gguf");
    EXPECT_DOUBLE_EQ(res.train_loss, 1.0);
    EXPECT_TRUE(std::isnan(res.eval_loss));
    EXPECT_TRUE(std::isnan(res.eval_perplexity));
    EXPECT_TRUE(std::isnan(res.baseline_eval_loss));
    EXPECT_EQ(res.train_samples, 9u);
    EXPECT_EQ(res.eval_samples, 0u);
    EXPECT_EQ(res.rank_pattern, (json{{"m", 3}}));
    EXPECT_EQ(res.raw_report["safetensors_path"], "/o/package/adapter_model.safetensors");
    EXPECT_EQ(res.raw_report["manifest_path"], "/o/adapter.manifest.json");

    const auto bad = Backend::resultFromJson(json{{"success", "yes"}});
    EXPECT_FALSE(bad.success);
    EXPECT_FALSE(bad.error.empty());
}

// ── Real subprocess runs (protocol fixture; not model training) ─────────────

TEST_F(BackendFixture, TrainEndToEndWithFixtureTrainer) {
    if (cfg.python_executable.empty()) GTEST_SKIP() << "python3 not installed";
    Backend backend(cfg);
    auto r = makeRequest(work_root);
    r.data.samples[0].metadata = {{"context", {"doc 1"}}};
    std::vector<TrainingProgress> seen;
    std::atomic<bool> cancel{false};
    const auto res = backend.train(r, [&](const TrainingProgress& p) { seen.push_back(p); }, cancel);
    ASSERT_TRUE(res.success) << res.error;
    EXPECT_EQ(res.train_samples, 8u);
    EXPECT_EQ(res.eval_samples, 2u);
    EXPECT_DOUBLE_EQ(res.eval_loss, 1.5);
    EXPECT_TRUE(std::isnan(res.baseline_eval_loss));  // null stays unavailable
    EXPECT_TRUE(fs::is_regular_file(res.gguf_adapter_path));
    EXPECT_TRUE(fs::is_regular_file(res.raw_report.at("safetensors_path").get<std::string>()));
    EXPECT_FALSE(res.raw_report.at("manifest_path").get<std::string>().empty());
    EXPECT_EQ(res.raw_report["backend"], "peft-subprocess");
    ASSERT_EQ(seen.size(), 1u);
    EXPECT_EQ(seen[0].phase, "train");
    EXPECT_FLOAT_EQ(seen[0].progress, 0.5f);
    // Job inputs (DB-derived text) are removed after the run.
    EXPECT_FALSE(fs::exists(fs::path(r.output_dir) / "input"));
    const json echoed = res.raw_report.at("echo_job");
    EXPECT_EQ(echoed["adapter_id"], "legal_de.v1");
    EXPECT_EQ(echoed["method"], "adalora");
}

TEST_F(BackendFixture, TrainingInputIsCleanedOnCancellationAndTimeout) {
    if (cfg.python_executable.empty()) GTEST_SKIP() << "python3 not installed";
    for (const bool cancel_on_progress : {true, false}) {
        cfg.timeout = std::chrono::seconds(cancel_on_progress ? 15 : 1);
        Backend backend(cfg);
        auto request = makeRequest(work_root);
        request.adapter_id = "hang";
        request.output_dir = (work_root / (cancel_on_progress ? "cancel" : "timeout")).string();
        std::atomic<bool> cancel{false};
        const auto result = backend.train(request, [&](const TrainingProgress&) {
            if (cancel_on_progress) cancel.store(true);
        }, cancel);
        EXPECT_FALSE(result.success);
        EXPECT_NE(result.error.find(cancel_on_progress ? "cancelled" : "timed out"), std::string::npos)
            << result.error;
        EXPECT_FALSE(fs::exists(fs::path(request.output_dir) / "input"));
    }
}

TEST_F(BackendFixture, ConversionScratchIsCleanedOnLaunchFailure) {
    const auto pkg = tmp.path() / "pkg";
    fs::create_directory(pkg);
    writeFile(pkg / "adapter_model.safetensors", "x");
    writeFile(pkg / "adapter_config.json", "{}");
    cfg.python_executable = (tmp.path() / "missing-interpreter").string();
    Backend backend(cfg);
    std::atomic<bool> cancel{false};
    const auto result = backend.convertSafetensorsToGguf(
        pkg.string(), json::object(), (tmp.path() / "out.gguf").string(), cancel);
    EXPECT_FALSE(result.success);
    EXPECT_NE(result.error.find("cannot start converter"), std::string::npos) << result.error;
    EXPECT_TRUE(fs::is_empty(work_root));
}

TEST_F(BackendFixture, TrainRejectsMissingOrNonRegularPackageSidecar) {
    if (cfg.python_executable.empty()) GTEST_SKIP() << "python3 not installed";
    Backend backend(cfg);
    for (const char* mode : {"missing_sidecar", "sidecar_directory"}) {
        auto r = makeRequest(work_root);
        r.adapter_id = mode;
        r.output_dir = (work_root / mode / "job-1").string();
        std::atomic<bool> cancel{false};
        const auto res = backend.train(r, {}, cancel);
        EXPECT_FALSE(res.success) << mode;
        EXPECT_NE(res.error.find("adapter_config.json is missing or outside"), std::string::npos)
            << mode << ": " << res.error;
        EXPECT_FALSE(fs::exists(fs::path(r.output_dir) / "input"));
    }
}

TEST_F(BackendFixture, TrainRejectsPackageSidecarSymlinkOutsideJob) {
    if (cfg.python_executable.empty()) GTEST_SKIP() << "python3 not installed";
    auto r = makeRequest(work_root);
    r.adapter_id = "outside_sidecar";
    const auto package = fs::path(r.output_dir) / "package";
    fs::create_directories(package);
    const auto outside = tmp.path() / "outside_config.json";
    writeFile(outside, R"({"peft_type":"LORA"})");
    std::error_code ec;
    fs::create_symlink(outside, package / "adapter_config.json", ec);
    if (ec) GTEST_SKIP() << "file symlink unavailable: " << ec.message();
    Backend backend(cfg);
    std::atomic<bool> cancel{false};
    const auto res = backend.train(r, {}, cancel);
    EXPECT_FALSE(res.success);
    EXPECT_NE(res.error.find("adapter_config.json is missing or outside"), std::string::npos)
        << res.error;
    EXPECT_TRUE(fs::exists(outside));
    EXPECT_FALSE(fs::exists(fs::path(r.output_dir) / "input"));
}

#ifdef _WIN32

TEST(PeftSubprocessWindowsJob, WaitHelperReportsTimeoutAndInvalidHandle) {
    using themis::llm::lora::peft_windows_detail::waitForExit;
    HANDLE event = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    ASSERT_NE(event, nullptr);
    const auto start = std::chrono::steady_clock::now();
    const auto timeout = waitForExit(event, 25, "test wait");
    EXPECT_NE(timeout.find("timed out"), std::string::npos);
    EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(3));
    ASSERT_TRUE(::SetEvent(event));
    EXPECT_TRUE(waitForExit(event, 0, "test wait").empty());
    ::CloseHandle(event);
    const auto invalid = waitForExit(nullptr, 0, "test wait");
    EXPECT_NE(invalid.find("Win32 error"), std::string::npos);
}

TEST(PeftSubprocessWindowsJob, PipeErrorsDistinguishEofFromFailures) {
    using themis::llm::lora::peft_windows_detail::pipeFailure;
    HANDLE read = nullptr;
    HANDLE write = nullptr;
    ASSERT_TRUE(::CreatePipe(&read, &write, nullptr, 0));
    ::CloseHandle(write);
    DWORD available = 0;
    ASSERT_FALSE(::PeekNamedPipe(read, nullptr, 0, nullptr, &available, nullptr));
    const DWORD eof = ::GetLastError();
    EXPECT_EQ(eof, ERROR_BROKEN_PIPE);
    EXPECT_TRUE(pipeFailure("PeekNamedPipe(stdout)", eof).empty());
    char buffer[1];
    DWORD received = 0;
    ASSERT_FALSE(::ReadFile(read, buffer, sizeof(buffer), &received, nullptr));
    const DWORD read_eof = ::GetLastError();
    EXPECT_EQ(read_eof, ERROR_BROKEN_PIPE);
    EXPECT_TRUE(pipeFailure("ReadFile(stdout)", read_eof).empty());
    ::CloseHandle(read);

    ASSERT_FALSE(::PeekNamedPipe(nullptr, nullptr, 0, nullptr, &available, nullptr));
    const auto peek_error = pipeFailure("PeekNamedPipe(stderr)", ::GetLastError());
    EXPECT_NE(peek_error.find("PeekNamedPipe(stderr) failed"), std::string::npos);
    ASSERT_FALSE(::ReadFile(nullptr, buffer, sizeof(buffer), &received, nullptr));
    const auto read_error = pipeFailure("ReadFile(stderr)", ::GetLastError());
    EXPECT_NE(read_error.find("ReadFile(stderr) failed"), std::string::npos);
    EXPECT_TRUE(pipeFailure("ReadFile", ERROR_HANDLE_EOF).empty());
}

TEST(PeftSubprocessWindowsJob, ChildDoesNotInheritUnrelatedHandles) {
    const auto python = findPython();
    if (python.empty()) GTEST_SKIP() << "set THEMIS_TEST_PYTHON to a Python executable";
    SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    HANDLE event = ::CreateEventW(&security, TRUE, FALSE, nullptr);
    ASSERT_NE(event, nullptr);
    const std::string script =
        "import ctypes,json,sys\n"
        "k=ctypes.WinDLL('kernel32',use_last_error=True)\n"
        "k.SetEvent.argtypes=[ctypes.c_void_p]\n"
        "k.SetEvent(ctypes.c_void_p(int(sys.argv[1])))\n"
        "print('THEMIS_RESULT '+json.dumps({'done':True}),flush=True)\n";
    std::atomic<bool> cancel{false};
    const auto out = Backend::runProtocolProcess(
        {python, "-c", script, std::to_string(reinterpret_cast<std::uintptr_t>(event))},
        {}, cancel, std::chrono::seconds(10), std::chrono::seconds(1), 1024);
    const DWORD event_state = ::WaitForSingleObject(event, 0);
    ::CloseHandle(event);
    ASSERT_TRUE(out.launched) << out.launch_error;
    ASSERT_TRUE(out.result.has_value()) << out.stderr_tail;
    EXPECT_EQ(event_state, WAIT_TIMEOUT);
}

TEST(PeftSubprocessWindowsJob, ChattyChildStillReturnsResult) {
    const auto python = findPython();
    if (python.empty()) GTEST_SKIP() << "set THEMIS_TEST_PYTHON to a Python executable";
    std::atomic<bool> cancel{false};
    const auto out = Backend::runProtocolProcess(
        {python, "-c",
         "import sys; sys.stdout.write('x'*(5*1024*1024)+'\\n'); "
         "print('THEMIS_RESULT {\"success\":true}',flush=True)"},
        {}, cancel, std::chrono::seconds(15), std::chrono::seconds(1), 1024);
    ASSERT_TRUE(out.launched) << out.launch_error;
    ASSERT_TRUE(out.result.has_value()) << out.stderr_tail;
    EXPECT_TRUE(out.result->at("success").get<bool>());
}

TEST(PeftSubprocessWindowsJob, CancellationTerminatesDescendant) {
    const auto python = findPython();
    if (python.empty()) GTEST_SKIP() << "set THEMIS_TEST_PYTHON to a Python executable";
    const std::string script =
        "import subprocess,sys,time,json\n"
        "p=subprocess.Popen([sys.executable,'-c','import time; time.sleep(120)'],"
        "stdout=sys.stdout,stderr=sys.stderr)\n"
        "print('THEMIS_PROGRESS '+json.dumps({'pid':p.pid}),flush=True)\n"
        "time.sleep(120)\n";
    std::atomic<bool> cancel{false};
    HANDLE descendant = nullptr;
    const auto out = Backend::runProtocolProcess(
        {python, "-c", script},
        [&](const ProtocolMessage& message) {
            if (message.kind == ProtocolMessage::Kind::Progress &&
                message.payload.contains("pid")) {
                descendant = ::OpenProcess(SYNCHRONIZE, FALSE, message.payload["pid"].get<DWORD>());
                cancel.store(true);
            }
        }, cancel, std::chrono::seconds(15), std::chrono::seconds(1), 1024);
    ASSERT_TRUE(out.launched) << out.launch_error;
    EXPECT_TRUE(out.cancelled);
    ASSERT_NE(descendant, nullptr);
    EXPECT_EQ(::WaitForSingleObject(descendant, 2000), WAIT_OBJECT_0);
    ::CloseHandle(descendant);
}

TEST(PeftSubprocessWindowsJob, NormalExitTerminatesRemainingDescendant) {
    const auto python = findPython();
    if (python.empty()) GTEST_SKIP() << "set THEMIS_TEST_PYTHON to a Python executable";
    const std::string script =
        "import subprocess,sys,json\n"
        "p=subprocess.Popen([sys.executable,'-c','import time; time.sleep(120)'],"
        "stdout=sys.stdout,stderr=sys.stderr)\n"
        "print('THEMIS_PROGRESS '+json.dumps({'pid':p.pid}),flush=True)\n";
    std::atomic<bool> cancel{false};
    HANDLE descendant = nullptr;
    const auto out = Backend::runProtocolProcess(
        {python, "-c", script},
        [&](const ProtocolMessage& message) {
            if (message.kind == ProtocolMessage::Kind::Progress &&
                message.payload.contains("pid")) {
                descendant = ::OpenProcess(SYNCHRONIZE, FALSE, message.payload["pid"].get<DWORD>());
            }
        }, cancel, std::chrono::seconds(15), std::chrono::seconds(1), 1024);
    ASSERT_TRUE(out.launched) << out.launch_error;
    EXPECT_EQ(out.exit_code, 0);
    ASSERT_NE(descendant, nullptr);
    EXPECT_EQ(::WaitForSingleObject(descendant, 2000), WAIT_OBJECT_0);
    ::CloseHandle(descendant);
}

TEST(PeftSubprocessWindowsJob, TimeoutTerminatesDescendant) {
    const auto python = findPython();
    if (python.empty()) GTEST_SKIP() << "set THEMIS_TEST_PYTHON to a Python executable";
    const std::string script =
        "import subprocess,sys,time,json\n"
        "p=subprocess.Popen([sys.executable,'-c','import time; time.sleep(120)'],"
        "stdout=sys.stdout,stderr=sys.stderr)\n"
        "print('THEMIS_PROGRESS '+json.dumps({'pid':p.pid}),flush=True)\n"
        "time.sleep(120)\n";
    std::atomic<bool> cancel{false};
    HANDLE descendant = nullptr;
    const auto out = Backend::runProtocolProcess(
        {python, "-c", script},
        [&](const ProtocolMessage& message) {
            if (message.kind == ProtocolMessage::Kind::Progress &&
                message.payload.contains("pid")) {
                descendant = ::OpenProcess(SYNCHRONIZE, FALSE, message.payload["pid"].get<DWORD>());
            }
        }, cancel, std::chrono::seconds(1), std::chrono::seconds(1), 1024);
    ASSERT_TRUE(out.launched) << out.launch_error;
    EXPECT_TRUE(out.timed_out);
    ASSERT_NE(descendant, nullptr);
    EXPECT_EQ(::WaitForSingleObject(descendant, 2000), WAIT_OBJECT_0);
    ::CloseHandle(descendant);
}

TEST(PeftSubprocessWindowsJob, MissingExecutableFailsBeforeLaunch) {
    TempDir tmp;
    std::atomic<bool> cancel{false};
    const auto out = Backend::runProtocolProcess(
        {(tmp.path() / "missing.exe").string()}, {}, cancel,
        std::chrono::seconds(2), std::chrono::seconds(1), 1024);
    EXPECT_FALSE(out.launched);
    EXPECT_NE(out.launch_error.find("CreateProcessW"), std::string::npos) << out.launch_error;
}

TEST(PeftSubprocessWindowsJob, ProcessLimitChild) {
    if (!std::getenv("THEMIS_PEFT_RESTRICTED_JOB_CHILD")) GTEST_SKIP() << "child-only test";
    const auto python = findPython();
    ASSERT_FALSE(python.empty());
    TempDir tmp;
    const auto marker = tmp.path() / "ran";
    std::atomic<bool> cancel{false};
    const auto out = Backend::runProtocolProcess(
        {python, "-c", "import pathlib,sys; pathlib.Path(sys.argv[1]).write_text('ran')",
         marker.string()}, {}, cancel, std::chrono::seconds(10), std::chrono::seconds(1), 1024);
    EXPECT_FALSE(out.launched);
    EXPECT_TRUE(out.launch_error.find("CreateProcessW") != std::string::npos ||
                out.launch_error.find("AssignProcessToJobObject") != std::string::npos)
        << out.launch_error;
    EXPECT_FALSE(fs::exists(marker));
}

TEST(PeftSubprocessWindowsJob, ProcessLimitNeverRunsChild) {
    if (findPython().empty()) GTEST_SKIP() << "set THEMIS_TEST_PYTHON to a Python executable";
    HANDLE job = ::CreateJobObjectW(nullptr, nullptr);
    ASSERT_NE(job, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags =
        JOB_OBJECT_LIMIT_ACTIVE_PROCESS | JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    limits.BasicLimitInformation.ActiveProcessLimit = 1;
    if (!::SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits))) {
        ::CloseHandle(job);
        GTEST_SKIP() << "cannot configure restricted parent job";
    }
    wchar_t exe[32768]{};
    const DWORD length = ::GetModuleFileNameW(nullptr, exe, static_cast<DWORD>(std::size(exe)));
    if (length == 0 || length >= std::size(exe)) {
        ::CloseHandle(job);
        FAIL() << "cannot resolve test executable";
    }
    std::wstring command = L"\"" + std::wstring(exe, length) +
        L"\" --gtest_filter=PeftSubprocessWindowsJob.ProcessLimitChild";
    SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    HANDLE read_pipe = nullptr;
    HANDLE write_pipe = nullptr;
    if (!::CreatePipe(&read_pipe, &write_pipe, &security, 0) ||
        !::SetHandleInformation(read_pipe, HANDLE_FLAG_INHERIT, 0)) {
        if (read_pipe) ::CloseHandle(read_pipe);
        if (write_pipe) ::CloseHandle(write_pipe);
        ::CloseHandle(job);
        FAIL() << "cannot create child output pipe";
    }
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = ::GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = write_pipe;
    startup.hStdError = write_pipe;
    PROCESS_INFORMATION process{};
    ::SetEnvironmentVariableW(L"THEMIS_PEFT_RESTRICTED_JOB_CHILD", L"1");
    const BOOL created = ::CreateProcessW(exe, command.data(), nullptr, nullptr, TRUE,
                                          CREATE_SUSPENDED | CREATE_NO_WINDOW,
                                          nullptr, nullptr, &startup, &process);
    ::SetEnvironmentVariableW(L"THEMIS_PEFT_RESTRICTED_JOB_CHILD", nullptr);
    ::CloseHandle(write_pipe);
    if (!created) {
        ::CloseHandle(read_pipe);
        ::CloseHandle(job);
        FAIL() << "cannot create restricted-job test process";
    }
    if (!::AssignProcessToJobObject(job, process.hProcess)) {
        const BOOL terminated = ::TerminateProcess(process.hProcess, 1);
        const DWORD finished = ::WaitForSingleObject(process.hProcess, 5000);
        ::CloseHandle(process.hThread);
        ::CloseHandle(process.hProcess);
        ::CloseHandle(read_pipe);
        ::CloseHandle(job);
        if (!terminated || finished != WAIT_OBJECT_0) {
            FAIL() << "cannot terminate suspended restricted-job test process";
        }
        GTEST_SKIP() << "cannot place test process in restricted parent job";
    }
    const DWORD resumed = ::ResumeThread(process.hThread);
    const DWORD waited = ::WaitForSingleObject(process.hProcess, 30000);
    if (waited != WAIT_OBJECT_0) {
        const BOOL terminated = ::TerminateJobObject(job, 1);
        const DWORD finished = ::WaitForSingleObject(process.hProcess, 5000);
        if (!terminated || finished != WAIT_OBJECT_0) {
            ::CloseHandle(process.hThread);
            ::CloseHandle(process.hProcess);
            ::CloseHandle(read_pipe);
            ::CloseHandle(job);
            FAIL() << "restricted-job test process did not terminate";
        }
    }
    DWORD code = 1;
    ::GetExitCodeProcess(process.hProcess, &code);
    std::string output;
    char buffer[4096];
    DWORD count = 0;
    while (::ReadFile(read_pipe, buffer, sizeof(buffer), &count, nullptr) && count) {
        output.append(buffer, count);
    }
    ::CloseHandle(process.hThread);
    ::CloseHandle(process.hProcess);
    ::CloseHandle(read_pipe);
    ::CloseHandle(job);
    EXPECT_NE(resumed, static_cast<DWORD>(-1));
    EXPECT_EQ(waited, WAIT_OBJECT_0);
    EXPECT_EQ(code, 0u) << output;
}

#endif

#ifndef _WIN32

TEST_F(BackendFixture, ChattyTrainerStillReturnsItsResult) {
    if (cfg.python_executable.empty()) GTEST_SKIP() << "python3 not installed";
    Backend backend(cfg);
    auto r = makeRequest(work_root);
    r.adapter_id = "chatty";
    std::atomic<bool> cancel{false};
    const auto res = backend.train(r, {}, cancel);
    EXPECT_TRUE(res.success) << res.error;
}

TEST_F(BackendFixture, TrainerCrashReportsStderrTail) {
    if (cfg.python_executable.empty()) GTEST_SKIP() << "python3 not installed";
    Backend backend(cfg);
    auto r = makeRequest(work_root);
    r.adapter_id = "crash";
    std::atomic<bool> cancel{false};
    const auto res = backend.train(r, {}, cancel);
    EXPECT_FALSE(res.success);
    EXPECT_NE(res.error.find("exited with code 1"), std::string::npos) << res.error;
    EXPECT_NE(res.error.find("Traceback: boom"), std::string::npos) << res.error;
}

TEST_F(BackendFixture, NoImprovementIsAFailureWithMeasuredLosses) {
    if (cfg.python_executable.empty()) GTEST_SKIP() << "python3 not installed";
    Backend backend(cfg);
    auto r = makeRequest(work_root);
    r.adapter_id = "noimprove";
    std::atomic<bool> cancel{false};
    const auto res = backend.train(r, {}, cancel);
    EXPECT_FALSE(res.success);
    EXPECT_EQ(res.error, "adapter did not improve");
    EXPECT_DOUBLE_EQ(res.baseline_eval_loss, 1.9);
    EXPECT_EQ(res.raw_report["exit_code"], 3);
}

TEST_F(BackendFixture, CancelTerminatesChild) {
    if (cfg.python_executable.empty()) GTEST_SKIP() << "python3 not installed";
    Backend backend(cfg);
    auto r = makeRequest(work_root);
    r.adapter_id = "hang";
    std::atomic<bool> cancel{false};
    const auto start = std::chrono::steady_clock::now();
    const auto res = backend.train(r, [&](const TrainingProgress&) { cancel = true; }, cancel);
    EXPECT_FALSE(res.success);
    EXPECT_EQ(res.error, "training cancelled");
    EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(30));
}

TEST_F(BackendFixture, TimeoutTerminatesChild) {
    if (cfg.python_executable.empty()) GTEST_SKIP() << "python3 not installed";
    cfg.timeout = std::chrono::seconds(1);
    Backend backend(cfg);
    auto r = makeRequest(work_root);
    r.adapter_id = "hang";
    std::atomic<bool> cancel{false};
    const auto res = backend.train(r, {}, cancel);
    EXPECT_FALSE(res.success);
    EXPECT_NE(res.error.find("timed out"), std::string::npos) << res.error;
}

TEST_F(BackendFixture, MissingInterpreterIsLaunchError) {
    cfg.python_executable = (tmp.path() / "no-such-python").string();
    Backend backend(cfg);
    std::atomic<bool> cancel{false};
    const auto res = backend.train(makeRequest(work_root), {}, cancel);
    EXPECT_FALSE(res.success);
    EXPECT_NE(res.error.find("cannot start trainer"), std::string::npos) << res.error;
}

TEST_F(BackendFixture, ConvertPassesThemisMetadataThrough) {
    if (cfg.python_executable.empty()) GTEST_SKIP() << "python3 not installed";
    const fs::path pkg = tmp.path() / "pkg";
    fs::create_directories(pkg);
    writeFile(pkg / "adapter_model.safetensors", "x");
    writeFile(pkg / "adapter_config.json", "{}");
    Backend backend(cfg);
    std::atomic<bool> cancel{false};
    const json meta = {{"themis.provenance.signature", "ab12"}, {"themis.training.snapshot.hlc_ts", "77"}};
    const auto out = tmp.path() / "out" / "adapter.gguf";
    fs::create_directories(out.parent_path());
    const auto res = backend.convertSafetensorsToGguf(pkg.string(), meta, out.string(), cancel);
    ASSERT_TRUE(res.success) << res.error;
    EXPECT_EQ(res.gguf_adapter_path, out.string());
    EXPECT_EQ(res.raw_report["metadata"], meta);
    EXPECT_EQ(readFile(out), "GGUF");
    // No scratch directories are left behind.
    for (const auto& e : fs::directory_iterator(work_root)) {
        EXPECT_EQ(e.path().filename().string().rfind(".themis-convert-", 0), std::string::npos);
    }
}

#endif  // !_WIN32

TEST_F(BackendFixture, ConvertRejectsBadInputsBeforeSpawning) {
    const fs::path pkg = tmp.path() / "pkg";
    fs::create_directories(pkg);
    writeFile(pkg / "adapter_model.safetensors", "x");
    writeFile(pkg / "adapter_config.json", "{}");
    Backend backend(cfg);
    std::atomic<bool> cancel{false};
    const auto out = (tmp.path() / "a.gguf").string();

    auto res = backend.convertSafetensorsToGguf((tmp.path() / "missing").string(), json::object(), out, cancel);
    EXPECT_NE(res.error.find("not found"), std::string::npos);
    res = backend.convertSafetensorsToGguf(pkg.string(), json{{"general.name", "x"}}, out, cancel);
    EXPECT_NE(res.error.find("must start with 'themis.'"), std::string::npos);
    res = backend.convertSafetensorsToGguf(pkg.string(), json{{"themis.x", json::array()}}, out, cancel);
    EXPECT_NE(res.error.find("string, number or bool"), std::string::npos);
    res = backend.convertSafetensorsToGguf(pkg.string(), json::object(), (tmp.path() / "a.bin").string(), cancel);
    EXPECT_NE(res.error.find(".gguf"), std::string::npos);
    writeFile(pkg / "adapter_model.bin", "pickle");
    res = backend.convertSafetensorsToGguf(pkg.string(), json::object(), out, cancel);
    EXPECT_FALSE(res.success);
    EXPECT_NE(res.error.find("pickle"), std::string::npos);
}
