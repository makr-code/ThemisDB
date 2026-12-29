import hashlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import tempfile
import threading
import unittest
from pathlib import Path
from unittest.mock import patch

import httpx

from benchmarks.llm_http_e2e import (
    BenchmarkError,
    LlmHttpE2EBenchmark,
    aggregate_output_tokens_per_second,
    main,
)
from benchmarks.release_baseline_builder import aggregate_results, load_manifest, select_included_benchmarks


MODEL_SHA = hashlib.sha256(b"model").hexdigest()
MODEL_MANIFEST = {
    "model_id": "benchmark-model",
    "aliases": ["runtime-model"],
    "sha256": MODEL_SHA,
    "format": "GGUF",
    "quantization": "Q4_K_M",
}
HARDWARE_MANIFEST = {
    "name": "llm-e2e-test-host",
    "platform": "test",
    "cpu": "deterministic",
    "gpu": "not-used",
    "ram_bytes": 1_000_000,
}


def response_payload(index: int = 0, **overrides):
    payload = {
        "model": "runtime-model",
        "text": f"response-{index}",
        "prompt_tokens": 12,
        "tokens_generated": 8,
        "inference_time_ms": 0.1,
        "hit_max_tokens_limit": False,
        "themis": {
            "telemetry": {
                "model": "runtime-model",
                "artifact_sha256": MODEL_SHA,
                "prompt_tokens": 12,
                "output_tokens": 8,
                "e2e_ms": 0.1,
                "ttft_ms": 0.02,
                "tpot_ms": 0.01,
                "output_tokens_per_second": 8000.0,
                "gpu_layers": 20,
            },
        },
    }
    for key, value in overrides.items():
        payload[key] = value
    return payload


def make_benchmark(handler, *, requests=3, concurrency=2, warmup=1, source_dirty=False):
    return LlmHttpE2EBenchmark(
        endpoint="http://themis.test",
        model_manifest=MODEL_MANIFEST,
        hardware_manifest=HARDWARE_MANIFEST,
        prompt="Explain ThemisDB indexing in one sentence.",
        max_tokens=32,
        requests=requests,
        warmup=warmup,
        concurrency=concurrency,
        timeout=10.0,
        token=None,
        source_commit="a" * 40,
        source_dirty=source_dirty,
        model_file_sha256=MODEL_SHA,
        server_binary_sha256="b" * 64,
        generated_at="2026-12-28T00:00:00Z",
        repo_root=Path.cwd(),
        client=httpx.Client(
            base_url="http://themis.test",
            transport=httpx.MockTransport(handler),
        ),
    )


class LlmHttpE2EBenchmarkTests(unittest.TestCase):
    def test_runs_over_real_loopback_http_transport(self):
        class Handler(BaseHTTPRequestHandler):
            def do_POST(self):
                if self.path != "/api/v1/llm/inference":
                    self.send_error(404)
                    return
                length = int(self.headers.get("Content-Length", "0"))
                request = json.loads(self.rfile.read(length))
                self.assert_route_request(request)
                body = json.dumps(response_payload()).encode("utf-8")
                self.send_response(200)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(body)))
                self.send_header("Server", "ThemisDB-LLM/test")
                self.end_headers()
                self.wfile.write(body)

            def log_message(self, *_args):
                return

        testcase = self

        def assert_route_request(request):
            testcase.assertEqual(request["model"], "benchmark-model")
            testcase.assertEqual(request["prompt"], "Explain ThemisDB indexing.")

        Handler.assert_route_request = staticmethod(assert_route_request)
        server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        benchmark = LlmHttpE2EBenchmark(
            endpoint=f"http://127.0.0.1:{server.server_port}",
            model_manifest=MODEL_MANIFEST,
            hardware_manifest=HARDWARE_MANIFEST,
            prompt="Explain ThemisDB indexing.",
            max_tokens=8,
            requests=2,
            warmup=1,
            concurrency=1,
            timeout=5.0,
            token=None,
            source_commit="a" * 40,
            source_dirty=False,
            model_file_sha256=MODEL_SHA,
            server_binary_sha256="b" * 64,
            generated_at="2026-12-28T00:00:00Z",
            repo_root=Path.cwd(),
        )
        try:
            evidence = benchmark.run()["themisdb_llm_e2e"]
        finally:
            benchmark.close()
            server.shutdown()
            server.server_close()
            thread.join(timeout=5)
        self.assertEqual(evidence["summary"]["measured_requests_completed"], 2)
        self.assertTrue(evidence["server"]["reported_names"])
        self.assertTrue(
            evidence["server"]["reported_names"][0].endswith("ThemisDB-LLM/test")
        )

    def test_runs_warmup_and_concurrent_measured_requests_with_telemetry(self):
        call_count = 0
        active = 0
        maximum_active = 0
        lock = threading.Lock()

        def handler(request):
            nonlocal call_count, active, maximum_active
            self.assertEqual(request.url.path, "/api/v1/llm/inference")
            with lock:
                call_count += 1
                index = call_count
                active += 1
                maximum_active = max(maximum_active, active)
            active -= 1
            self.assertEqual(
                json.loads(request.content),
                {
                    "model": "benchmark-model",
                    "prompt": "Explain ThemisDB indexing in one sentence.",
                    "max_tokens": 32,
                    "temperature": 0.0,
                    "top_p": 1.0,
                },
            )
            return httpx.Response(200, json=response_payload(index))

        benchmark = make_benchmark(handler)
        try:
            report = benchmark.run()
        finally:
            benchmark.close()

        evidence = report["themisdb_llm_e2e"]
        self.assertEqual(call_count, 4)
        self.assertGreaterEqual(maximum_active, 1)
        self.assertEqual(len(report["benchmarks"]), 3)
        self.assertTrue(evidence["release_evidence_ready"])
        self.assertEqual(evidence["request"]["warmup_requests"], 1)
        self.assertEqual(evidence["request"]["measured_requests"], 3)
        self.assertEqual(evidence["summary"]["measured_requests_completed"], 3)
        self.assertEqual(
            evidence["request"]["sha256"],
            hashlib.sha256(
                json.dumps(
                    benchmark.request_payload,
                    sort_keys=True,
                    separators=(",", ":"),
                    ensure_ascii=False,
                    allow_nan=False,
                ).encode("utf-8")
            ).hexdigest(),
        )
        self.assertTrue(all(row["ttft_ms"] == 0.02 for row in report["benchmarks"]))
        self.assertGreater(evidence["summary"]["latency_ms_p95"], 0.0)
        self.assertNotIn("payload", evidence["request"])
        self.assertNotIn(
            "Explain ThemisDB indexing",
            json.dumps(evidence, sort_keys=True),
        )

    def test_rejects_model_digest_mismatch(self):
        def handler(request):
            payload = response_payload()
            payload["themis"]["telemetry"]["artifact_sha256"] = "f" * 64
            return httpx.Response(200, json=payload)

        benchmark = make_benchmark(handler, requests=1, warmup=0, concurrency=1)
        try:
            with self.assertRaisesRegex(BenchmarkError, "expected " + MODEL_SHA):
                benchmark.run()
        finally:
            benchmark.close()

    def test_rejects_local_model_file_digest_mismatch(self):
        with self.assertRaisesRegex(BenchmarkError, "does not match manifest"):
            LlmHttpE2EBenchmark(
                endpoint="http://themis.test",
                model_manifest=MODEL_MANIFEST,
                hardware_manifest=HARDWARE_MANIFEST,
                prompt="hello",
                max_tokens=8,
                requests=1,
                warmup=0,
                concurrency=1,
                timeout=5.0,
                token=None,
                source_commit="a" * 40,
                source_dirty=False,
                model_file_sha256="c" * 64,
                server_binary_sha256="b" * 64,
                generated_at="2026-12-28T00:00:00Z",
                repo_root=Path.cwd(),
                client=httpx.Client(
                    transport=httpx.MockTransport(
                        lambda request: httpx.Response(
                            200, json=response_payload()
                        )
                    )
                ),
            )

    def test_rejects_incomplete_hardware_manifest(self):
        with self.assertRaisesRegex(BenchmarkError, "ram_bytes"):
            LlmHttpE2EBenchmark(
                endpoint="http://themis.test",
                model_manifest=MODEL_MANIFEST,
                hardware_manifest={"name": "host", "platform": "test",
                                   "cpu": "cpu", "gpu": "gpu"},
                prompt="hello",
                max_tokens=8,
                requests=1,
                warmup=0,
                concurrency=1,
                timeout=5.0,
                token=None,
                source_commit="a" * 40,
                source_dirty=False,
                model_file_sha256=MODEL_SHA,
                server_binary_sha256="b" * 64,
                generated_at="2026-12-28T00:00:00Z",
                repo_root=Path.cwd(),
            )

    def test_rejects_missing_telemetry_and_empty_completion(self):
        cases = []
        missing = response_payload()
        del missing["themis"]["telemetry"]
        cases.append((missing, "no ThemisDB telemetry"))
        empty = response_payload()
        empty["text"] = ""
        cases.append((empty, "no completion content"))

        for payload, message in cases:
            with self.subTest(message=message):
                benchmark = make_benchmark(
                    lambda request, payload=payload: httpx.Response(200, json=payload),
                    requests=1,
                    warmup=0,
                    concurrency=1,
                )
                try:
                    with self.assertRaisesRegex(BenchmarkError, message):
                        benchmark.run()
                finally:
                    benchmark.close()

    def test_rejects_non_finite_or_inconsistent_metrics(self):
        cases = []
        malformed = response_payload()
        malformed["themis"]["telemetry"]["ttft_ms"] = "not-a-number"
        cases.append((malformed, "must be numeric"))
        impossible = response_payload()
        impossible["themis"]["telemetry"]["output_tokens_per_second"] = 1.0
        cases.append((impossible, "throughput is inconsistent"))
        impossible_latency = response_payload()
        impossible_latency["themis"]["telemetry"]["ttft_ms"] = 1.0
        impossible_latency["themis"]["telemetry"]["e2e_ms"] = 0.1
        cases.append((impossible_latency, "exceeds backend E2E"))
        for payload, message in cases:
            with self.subTest(message=message):
                benchmark = make_benchmark(
                    lambda request, payload=payload: httpx.Response(
                        200, json=payload
                    ),
                    requests=1,
                    warmup=0,
                    concurrency=1,
                )
                try:
                    with self.assertRaisesRegex(BenchmarkError, message):
                        benchmark.run()
                finally:
                    benchmark.close()

    def test_dirty_source_without_binary_hash_is_diagnostic_not_release_evidence(self):
        benchmark = make_benchmark(
            lambda request: httpx.Response(
                200,
                json=response_payload(),
            ),
            requests=1,
            warmup=0,
            concurrency=1,
            source_dirty=True,
        )
        benchmark.server_binary_sha256 = None
        benchmark.model_file_sha256 = None
        try:
            evidence = benchmark.run()["themisdb_llm_e2e"]
        finally:
            benchmark.close()
        self.assertFalse(evidence["release_evidence_ready"])
        self.assertTrue(any("dirty" in item for item in evidence["limitations"]))
        self.assertTrue(any("local model file" in item for item in evidence["limitations"]))
        self.assertTrue(any("server binary" in item for item in evidence["limitations"]))

    def test_main_refuses_to_overwrite_and_requires_release_evidence(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            model = root / "model.json"
            hardware = root / "hardware.json"
            prompt = root / "prompt.txt"
            output = root / "report.json"
            model.write_text(json.dumps(MODEL_MANIFEST), encoding="utf-8")
            hardware.write_text(json.dumps(HARDWARE_MANIFEST), encoding="utf-8")
            prompt.write_text("hello", encoding="utf-8")
            output.write_text("keep", encoding="utf-8")
            with self.assertRaisesRegex(BenchmarkError, "Refusing to overwrite"):
                main([
                    "--endpoint", "http://themis.test",
                    "--model-manifest", str(model),
                    "--hardware-manifest", str(hardware),
                    "--prompt-file", str(prompt),
                    "--source-commit", "a" * 40,
                    "--output", str(output),
                ])
            self.assertEqual(output.read_text(encoding="utf-8"), "keep")

    def test_aggregate_output_throughput_uses_wall_clock_elapsed_time(self):
        self.assertAlmostEqual(aggregate_output_tokens_per_second(80, 4.0), 20.0)
        self.assertEqual(aggregate_output_tokens_per_second(80, 0.0), 0.0)

    def test_http_e2e_output_is_aggregatable_by_release_contract(self):
        benchmark = make_benchmark(
            lambda request: httpx.Response(200, json=response_payload()),
            requests=3,
            warmup=0,
            concurrency=1,
        )
        try:
            report = benchmark.run()
        finally:
            benchmark.close()
        with tempfile.TemporaryDirectory() as temp:
            paths = []
            for index in range(3):
                path = Path(temp) / f"run-{index}.json"
                path.write_text(json.dumps(report), encoding="utf-8")
                paths.append(path)
            benchmarks, files, rows = aggregate_results(paths, min_samples=3)
            manifest = load_manifest(
                Path(__file__).resolve().parents[1]
                / "baselines"
                / "contracts"
                / "themis-llm-http-e2e-v1.json",
                "themis-llm-http-e2e-v1",
            )
            selected = select_included_benchmarks(benchmarks, manifest)
            case = next(iter(selected.values()))
            self.assertEqual(files, 3)
            self.assertEqual(rows, 9)
            self.assertEqual(case["statistics"]["ttft_ms"]["count"], 9)
            self.assertEqual(case["statistics"]["tpot_ms"]["count"], 9)
            self.assertEqual(case["statistics"]["e2e_ms"]["count"], 9)


if __name__ == "__main__":
    unittest.main()
