#!/usr/bin/env python3
"""Run a model-backed benchmark over ThemisDB's native HTTP inference route."""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import os
import socket
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from datetime import datetime, timezone
from pathlib import Path
from typing import Any

import httpx


WORKLOAD_ID = "themisdb:e2e/llm-http-native-inference@1"
MAX_CONCURRENCY = 64
SHA256_LENGTH = 64


class BenchmarkError(RuntimeError):
    """Raised when an E2E benchmark result is invalid or incomplete."""


def canonical_json(value: Any) -> bytes:
    return json.dumps(
        value,
        sort_keys=True,
        separators=(",", ":"),
        ensure_ascii=False,
        allow_nan=False,
    ).encode("utf-8")


def sha256_bytes(value: bytes) -> str:
    return hashlib.sha256(value).hexdigest()


def sha256_file(path: Path) -> str:
    try:
        digest = hashlib.sha256()
        with path.open("rb") as stream:
            for chunk in iter(lambda: stream.read(1024 * 1024), b""):
                digest.update(chunk)
        return digest.hexdigest()
    except OSError as exc:
        raise BenchmarkError(f"Cannot hash required file {path}: {exc}") from exc


def load_json_object(path: Path, label: str) -> dict[str, Any]:
    try:
        payload = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        raise BenchmarkError(f"Cannot read {label} {path}: {exc}") from exc
    if not isinstance(payload, dict):
        raise BenchmarkError(f"{label} must contain a JSON object")
    return payload


def require_nonempty_string(
    value: Any, field: str, *, owner: str = "manifest"
) -> str:
    if not isinstance(value, str) or not value.strip():
        raise BenchmarkError(f"{owner} field {field!r} must be a non-empty string")
    return value.strip()


def normalize_sha256(value: Any, field: str, *, owner: str = "manifest") -> str:
    digest = require_nonempty_string(value, field, owner=owner).lower()
    if len(digest) != SHA256_LENGTH or any(
        character not in "0123456789abcdef" for character in digest
    ):
        raise BenchmarkError(f"{owner} field {field!r} must be a SHA-256 digest")
    return digest


def resolve_source_commit(repo_root: Path, supplied: str | None) -> str:
    if supplied:
        commit = supplied.strip().lower()
    else:
        try:
            commit = subprocess.check_output(
                ("git", "rev-parse", "HEAD"),
                cwd=repo_root,
                text=True,
                stderr=subprocess.DEVNULL,
            ).strip().lower()
        except (OSError, subprocess.CalledProcessError) as exc:
            raise BenchmarkError(
                "Cannot resolve source commit; pass --source-commit outside a Git checkout"
            ) from exc
    if len(commit) != 40 or any(character not in "0123456789abcdef" for character in commit):
        raise BenchmarkError("--source-commit must be a full 40-character Git SHA")
    return commit


def resolve_source_dirty(repo_root: Path) -> bool | None:
    try:
        result = subprocess.check_output(
            ("git", "status", "--porcelain"),
            cwd=repo_root,
            text=True,
            stderr=subprocess.DEVNULL,
        )
    except (OSError, subprocess.CalledProcessError):
        return None
    return bool(result.strip())


def percentile(samples: list[float], percentage: float) -> float:
    if not samples:
        raise BenchmarkError("Cannot calculate a percentile from an empty sample")
    ordered = sorted(samples)
    index = max(0, math.ceil(percentage * len(ordered)) - 1)
    return ordered[min(index, len(ordered) - 1)]


def aggregate_output_tokens_per_second(tokens: int, elapsed_seconds: float) -> float:
    if tokens < 0 or elapsed_seconds < 0.0:
        raise BenchmarkError("Tokens and elapsed time must be non-negative")
    return tokens / elapsed_seconds if elapsed_seconds > 0.0 else 0.0


def finite_number(value: Any, field: str, *, positive: bool = False) -> float:
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        raise BenchmarkError(f"{field} must be numeric")
    number = float(value)
    if not math.isfinite(number) or (positive and number <= 0.0):
        qualifier = "positive and finite" if positive else "finite"
        raise BenchmarkError(f"{field} must be {qualifier}")
    return number


class LlmHttpE2EBenchmark:
    def __init__(
        self,
        *,
        endpoint: str,
        model_manifest: dict[str, Any],
        hardware_manifest: dict[str, Any],
        prompt: str,
        max_tokens: int,
        requests: int,
        warmup: int,
        concurrency: int,
        timeout: float,
        token: str | None,
        source_commit: str,
        source_dirty: bool | None,
        model_file_sha256: str | None,
        server_binary_sha256: str | None,
        generated_at: str,
        repo_root: Path,
        client: httpx.Client | None = None,
    ) -> None:
        if not endpoint.startswith(("http://", "https://")):
            raise BenchmarkError("--endpoint must use http:// or https://")
        if requests <= 0 or warmup < 0 or max_tokens <= 0 or timeout <= 0:
            raise BenchmarkError(
                "requests, max-tokens, and timeout must be positive; warmup "
                "must be non-negative"
            )
        if isinstance(concurrency, bool) or not 1 <= concurrency <= MAX_CONCURRENCY:
            raise BenchmarkError(
                f"concurrency must be between 1 and {MAX_CONCURRENCY}"
            )
        if not prompt.strip():
            raise BenchmarkError("prompt must not be empty")

        self.endpoint = endpoint.rstrip("/")
        self.model_manifest = model_manifest
        self.hardware_manifest = hardware_manifest
        self.prompt = prompt
        self.max_tokens = max_tokens
        self.requests = requests
        self.warmup = warmup
        self.concurrency = concurrency
        self.source_commit = source_commit
        self.source_dirty = source_dirty
        self.model_file_sha256 = model_file_sha256
        self.server_binary_sha256 = server_binary_sha256
        self.generated_at = generated_at
        self.repo_root = repo_root

        self.model_id = require_nonempty_string(
            model_manifest.get("model_id"), "model_id"
        )
        self.model_sha256 = normalize_sha256(
            model_manifest.get("sha256"), "sha256"
        )
        if self.model_file_sha256 and self.model_file_sha256 != self.model_sha256:
            raise BenchmarkError(
                f"Local model SHA-256 {self.model_file_sha256} does not match "
                f"manifest SHA-256 {self.model_sha256}"
            )
        aliases = model_manifest.get("aliases", [])
        if not isinstance(aliases, list) or not all(
            isinstance(alias, str) and alias.strip() for alias in aliases
        ):
            raise BenchmarkError("model manifest field 'aliases' must be a string array")
        self.model_ids = {self.model_id, *(alias.strip() for alias in aliases)}
        for field in ("name", "platform", "cpu", "gpu"):
            require_nonempty_string(
                hardware_manifest.get(field), field, owner="hardware manifest"
            )
        ram_bytes = hardware_manifest.get("ram_bytes")
        if (
            isinstance(ram_bytes, bool)
            or not isinstance(ram_bytes, int)
            or ram_bytes <= 0
        ):
            raise BenchmarkError(
                "hardware manifest field 'ram_bytes' must be a positive integer"
            )

        headers = {"Accept": "application/json"}
        if token:
            headers["Authorization"] = f"Bearer {token}"
        self.client = client or httpx.Client(
            base_url=self.endpoint,
            headers=headers,
            timeout=timeout,
        )
        self.owns_client = client is None
        self.request_payload = {
            "model": self.model_id,
            "prompt": prompt,
            "max_tokens": max_tokens,
            "temperature": 0.0,
            "top_p": 1.0,
        }
        self.request_sha256 = sha256_bytes(canonical_json(self.request_payload))

    def close(self) -> None:
        if self.owns_client:
            self.client.close()

    def _request(self, request_index: int, *, warmup: bool) -> dict[str, Any]:
        started = time.perf_counter()
        try:
            response = self.client.post(
                "/api/v1/llm/inference", json=self.request_payload
            )
        except httpx.HTTPError as exc:
            raise BenchmarkError(
                f"Request {request_index} failed before receiving a response: {exc}"
            ) from exc
        wall_ms = (time.perf_counter() - started) * 1000.0
        if response.status_code != 200:
            detail = response.text[:500].replace("\n", " ")
            raise BenchmarkError(
                f"Request {request_index} returned HTTP {response.status_code}: {detail}"
            )
        try:
            payload = response.json()
        except ValueError as exc:
            raise BenchmarkError(
                f"Request {request_index} returned invalid JSON"
            ) from exc
        if not isinstance(payload, dict):
            raise BenchmarkError(f"Request {request_index} returned non-object JSON")

        text = payload.get("text")
        if not isinstance(text, str) or not text.strip():
            raise BenchmarkError(
                f"Request {request_index} returned no completion content"
            )
        response_model = require_nonempty_string(
            payload.get("model"), "model", owner="response"
        )
        if response_model not in self.model_ids:
            raise BenchmarkError(
                f"Request {request_index} returned model {response_model!r}, "
                f"expected one of {sorted(self.model_ids)}"
            )

        prompt_tokens = payload.get("prompt_tokens")
        completion_tokens = payload.get("tokens_generated")
        if (
            isinstance(prompt_tokens, bool)
            or not isinstance(prompt_tokens, int)
            or prompt_tokens < 0
            or isinstance(completion_tokens, bool)
            or not isinstance(completion_tokens, int)
            or completion_tokens <= 0
        ):
            raise BenchmarkError(
                f"Request {request_index} returned invalid token usage"
            )

        themis = payload.get("themis")
        telemetry = (
            themis.get("telemetry")
            if isinstance(themis, dict) and isinstance(themis.get("telemetry"), dict)
            else None
        )
        if telemetry is None:
            raise BenchmarkError(
                f"Request {request_index} returned no ThemisDB telemetry"
            )
        backend_e2e_ms = finite_number(
            telemetry.get("e2e_ms"), "themis.telemetry.e2e_ms", positive=True
        )
        ttft_ms = finite_number(
            telemetry.get("ttft_ms"), "themis.telemetry.ttft_ms", positive=True
        )
        tpot_ms = finite_number(
            telemetry.get("tpot_ms"), "themis.telemetry.tpot_ms", positive=True
        )
        server_output_tokens = telemetry.get("output_tokens", completion_tokens)
        if server_output_tokens != completion_tokens:
            raise BenchmarkError(
                f"Request {request_index} telemetry token count does not match usage"
            )
        backend_sha = telemetry.get("artifact_sha256") or telemetry.get(
            "artifact_digest"
        )
        if backend_sha is None:
            raise BenchmarkError(
                f"Request {request_index} telemetry omitted artifact SHA-256"
            )
        backend_sha = normalize_sha256(
            backend_sha, "artifact_sha256", owner="response telemetry"
        )
        if backend_sha != self.model_sha256:
            raise BenchmarkError(
                f"Request {request_index} used model SHA-256 {backend_sha}, "
                f"expected {self.model_sha256}"
            )

        output_tokens_per_second = finite_number(
            telemetry.get(
                "output_tokens_per_second",
                completion_tokens * 1000.0 / backend_e2e_ms,
            ),
            "themis.telemetry.output_tokens_per_second",
            positive=True,
        )
        if ttft_ms > backend_e2e_ms or tpot_ms > backend_e2e_ms:
            raise BenchmarkError(
                f"Request {request_index} TTFT or TPOT exceeds backend E2E"
            )
        implied_e2e_ms = completion_tokens * 1000.0 / output_tokens_per_second
        tolerance_ms = max(1.0, backend_e2e_ms * 0.01)
        if abs(implied_e2e_ms - backend_e2e_ms) > tolerance_ms:
            raise BenchmarkError(
                f"Request {request_index} throughput is inconsistent with "
                "backend E2E and output token count"
            )
        result = {
            "request_index": request_index,
            "warmup": warmup,
            "http_status": response.status_code,
            "client_e2e_ms": wall_ms,
            "backend_e2e_ms": backend_e2e_ms,
            "ttft_ms": ttft_ms,
            "tpot_ms": tpot_ms,
            "prompt_tokens": prompt_tokens,
            "completion_tokens": completion_tokens,
            "generated_tokens_per_second": output_tokens_per_second,
            "server": response.headers.get("server"),
            "response_model": response_model,
            "artifact_sha256_observed": backend_sha,
            "finish_reason": (
                "length" if payload.get("hit_max_tokens_limit") else "stop"
            ),
            "telemetry": telemetry,
        }
        if wall_ms < backend_e2e_ms:
            raise BenchmarkError(
                f"Request {request_index} client E2E {wall_ms:.3f} ms is less "
                f"than backend E2E {backend_e2e_ms:.3f} ms"
            )
        return result

    def run(self) -> dict[str, Any]:
        warmups = [
            self._request(index, warmup=True)
            for index in range(self.warmup)
        ]
        measured_started = time.perf_counter()
        with ThreadPoolExecutor(max_workers=self.concurrency) as executor:
            measured = list(
                executor.map(
                    lambda index: self._request(index, warmup=False),
                    range(self.requests),
                )
            )
        measured_elapsed_seconds = time.perf_counter() - measured_started
        if len(measured) != self.requests:
            raise BenchmarkError("Measured request count does not match expected requests")
        if any(row["completion_tokens"] <= 0 for row in measured):
            raise BenchmarkError("A measured request generated no output tokens")

        return build_report(
            benchmark=self,
            warmups=warmups,
            measured=measured,
            measured_elapsed_seconds=measured_elapsed_seconds,
            repo_root=self.repo_root,
        )


def build_report(
    *,
    benchmark: LlmHttpE2EBenchmark,
    warmups: list[dict[str, Any]],
    measured: list[dict[str, Any]],
    measured_elapsed_seconds: float,
    repo_root: Path,
) -> dict[str, Any]:
    case_name = (
        "ThemisLLMHttpE2E/NativeInference/"
        f"concurrency_{benchmark.concurrency}/max_tokens_{benchmark.max_tokens}"
    )
    rows = []
    for request in measured:
        rows.append(
            {
                "name": case_name,
                "run_name": case_name,
                "run_type": "iteration",
                "repetition_index": request["request_index"],
                "real_time": request["client_e2e_ms"],
                "time_unit": "ms",
                "client_e2e_ms": request["client_e2e_ms"],
                "backend_e2e_ms": request["backend_e2e_ms"],
                "e2e_ms": request["backend_e2e_ms"],
                "ttft_ms": request["ttft_ms"],
                "tpot_ms": request["tpot_ms"],
                "generated_tokens": request["completion_tokens"],
                "prompt_tokens": request["prompt_tokens"],
                "generated_tokens_per_second": request["generated_tokens_per_second"],
                "items_per_second": 1000.0 / request["client_e2e_ms"],
                "finish_reason": request["finish_reason"],
                "http_status": request["http_status"],
            }
        )
    latency_values = [row["client_e2e_ms"] for row in rows]
    ttft_values = [row["ttft_ms"] for row in rows]
    tpot_values = [row["tpot_ms"] for row in rows]
    throughput_values = [row["generated_tokens_per_second"] for row in rows]
    output_tokens = sum(row["completion_tokens"] for row in measured)
    model_identities = {
        row["response_model"] for row in measured
    }
    artifact_identities = {
        row["artifact_sha256_observed"] for row in measured
        if row["artifact_sha256_observed"] is not None
    }
    if len(model_identities) != 1:
        raise BenchmarkError("Measured requests used inconsistent response model identities")
    if artifact_identities and artifact_identities != {benchmark.model_sha256}:
        raise BenchmarkError("Measured requests used inconsistent artifact identities")
    model_without_artifact = sum(
        request["artifact_sha256_observed"] is None for request in measured
    )
    release_ready = (
        model_without_artifact == 0
        and benchmark.source_dirty is False
        and benchmark.model_file_sha256 is not None
        and benchmark.server_binary_sha256 is not None
    )
    limitations = []
    if model_without_artifact:
        limitations.append(
            f"{model_without_artifact} responses omitted artifact SHA-256 telemetry"
        )
    if benchmark.source_dirty is None:
        limitations.append("source-tree cleanliness could not be verified")
    elif benchmark.source_dirty:
        limitations.append("source tree was dirty during benchmark")
    if benchmark.model_file_sha256 is None:
        limitations.append("local model file SHA-256 was not supplied")
    if benchmark.server_binary_sha256 is None:
        limitations.append("server binary SHA-256 was not supplied")
    if not limitations:
        limitations.append("server TTFT/TPOT are telemetry values, not independent client timing")

    context = {
        "date": benchmark.generated_at,
        "host_name": socket.gethostname(),
        "num_cpus": os.cpu_count() or 0,
        "mhz_per_cpu": None,
        "caches": {},
        "library_version": "themisdb-llm-http-e2e-v1",
        "library_build_type": "unknown",
        "json_schema_version": 1,
        "themisdb": {
            "source_commit": benchmark.source_commit,
            "source_dirty": benchmark.source_dirty,
            "endpoint": benchmark.endpoint,
            "server_binary_sha256": benchmark.server_binary_sha256,
            "model_sha256": benchmark.model_sha256,
            "request_sha256": benchmark.request_sha256,
            "workload_id": WORKLOAD_ID,
        },
    }
    evidence = {
        "schema_version": 1,
        "kind": "themisdb.llm-http-e2e",
        "workload_id": WORKLOAD_ID,
        "source": {
            "repository": repo_root.name,
            "commit": benchmark.source_commit,
            "dirty": benchmark.source_dirty,
        },
        "server": {
            "endpoint": benchmark.endpoint,
            "binary_sha256": benchmark.server_binary_sha256,
            "reported_names": sorted(
                {request["server"] for request in measured if request["server"]}
            ),
        },
        "model_manifest": benchmark.model_manifest,
        "model_file_sha256": benchmark.model_file_sha256,
        "hardware_manifest": benchmark.hardware_manifest,
        "request": {
            "sha256": benchmark.request_sha256,
            "prompt_sha256": sha256_bytes(benchmark.prompt.encode("utf-8")),
            "model": benchmark.model_id,
            "max_tokens": benchmark.max_tokens,
            "temperature": benchmark.request_payload["temperature"],
            "top_p": benchmark.request_payload["top_p"],
            "route": "/api/v1/llm/inference",
            "warmup_requests": benchmark.warmup,
            "measured_requests": benchmark.requests,
            "concurrency": benchmark.concurrency,
        },
        "summary": {
            "latency_ms_p50": percentile(latency_values, 0.50),
            "latency_ms_p95": percentile(latency_values, 0.95),
            "latency_ms_p99": percentile(latency_values, 0.99),
            "ttft_ms_p50": percentile(ttft_values, 0.50),
            "ttft_ms_p95": percentile(ttft_values, 0.95),
            "tpot_ms_p50": percentile(tpot_values, 0.50),
            "tpot_ms_p95": percentile(tpot_values, 0.95),
            "output_tokens": output_tokens,
            "output_tokens_per_second_p50": percentile(throughput_values, 0.50),
            "aggregate_output_tokens_per_second": aggregate_output_tokens_per_second(
                output_tokens, measured_elapsed_seconds
            ),
            "measured_elapsed_seconds": measured_elapsed_seconds,
            "warmup_requests_completed": len(warmups),
            "measured_requests_completed": len(measured),
        },
        "release_evidence_ready": release_ready,
        "limitations": limitations,
    }
    return {
        "context": context,
        "benchmarks": rows,
        "themisdb_llm_e2e": evidence,
    }


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--endpoint", required=True)
    parser.add_argument("--model-manifest", type=Path, required=True)
    parser.add_argument("--hardware-manifest", type=Path, required=True)
    prompt_group = parser.add_mutually_exclusive_group(required=True)
    prompt_group.add_argument("--prompt")
    prompt_group.add_argument("--prompt-file", type=Path)
    parser.add_argument("--max-tokens", type=int, default=64)
    parser.add_argument("--requests", type=int, default=10)
    parser.add_argument("--warmup", type=int, default=2)
    parser.add_argument("--concurrency", type=int, default=1)
    parser.add_argument("--timeout", type=float, default=300.0)
    parser.add_argument(
        "--token",
        default=os.environ.get("THEMIS_LLM_BENCH_TOKEN"),
        help="Bearer token; prefer THEMIS_LLM_BENCH_TOKEN to keep it out of process arguments",
    )
    parser.add_argument("--source-commit")
    parser.add_argument("--repo-root", type=Path, default=Path("."))
    parser.add_argument("--model-file", type=Path)
    parser.add_argument("--server-binary", type=Path)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--generated-at")
    parser.add_argument(
        "--require-release-evidence",
        action="store_true",
        help="Fail unless model/server hashes and a clean source tree are recorded",
    )
    return parser.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    if args.output.exists():
        raise BenchmarkError(f"Refusing to overwrite existing output {args.output}")
    if args.prompt_file:
        try:
            prompt = args.prompt_file.read_text(encoding="utf-8")
        except OSError as exc:
            raise BenchmarkError(f"Cannot read prompt file {args.prompt_file}: {exc}") from exc
    else:
        prompt = args.prompt
    repo_root = args.repo_root.resolve()
    model_manifest = load_json_object(args.model_manifest, "model manifest")
    hardware_manifest = load_json_object(args.hardware_manifest, "hardware manifest")
    source_commit = resolve_source_commit(repo_root, args.source_commit)
    source_dirty = resolve_source_dirty(repo_root)
    model_file_sha256 = (
        sha256_file(args.model_file.resolve()) if args.model_file else None
    )
    server_binary_sha256 = (
        sha256_file(args.server_binary.resolve()) if args.server_binary else None
    )
    generated_at = args.generated_at or datetime.now(timezone.utc).isoformat().replace(
        "+00:00", "Z"
    )
    benchmark = LlmHttpE2EBenchmark(
        endpoint=args.endpoint,
        model_manifest=model_manifest,
        hardware_manifest=hardware_manifest,
        prompt=prompt,
        max_tokens=args.max_tokens,
        requests=args.requests,
        warmup=args.warmup,
        concurrency=args.concurrency,
        timeout=args.timeout,
        token=args.token,
        source_commit=source_commit,
        source_dirty=source_dirty,
        model_file_sha256=model_file_sha256,
        server_binary_sha256=server_binary_sha256,
        generated_at=generated_at,
        repo_root=repo_root,
    )
    try:
        report = benchmark.run()
    finally:
        benchmark.close()
    if args.require_release_evidence and not report["themisdb_llm_e2e"][
        "release_evidence_ready"
    ]:
        raise BenchmarkError(
            "Run is not release-evidence ready: "
            + "; ".join(report["themisdb_llm_e2e"]["limitations"])
        )
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(
        json.dumps(report, indent=2, allow_nan=False) + "\n",
        encoding="utf-8",
    )
    print(json.dumps(report["themisdb_llm_e2e"], indent=2, allow_nan=False))
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except BenchmarkError as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        raise SystemExit(1) from exc
