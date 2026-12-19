"""Verify authenticated Agent Skills routes through the main server process."""

import http.client
import json
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import time


def assert_llm_disabled_startup(binary):
    """Run against a server built with THEMIS_ENABLE_LLM=OFF."""
    host = "127.0.0.1"
    cases = (
        ("absent", {}, True, None),
        ("llm-null", {"llm": None}, True, None),
        ("skills-null", {"llm": {"agent_skills": None}}, True, None),
        ("disabled", {"llm": {"agent_skills": {
            "enabled": False, "startup_failure_policy": "invalid"}}}, True, None),
        ("default-disabled", {"llm": {"agent_skills": {}}}, True, None),
        ("optional", {"llm": {"agent_skills": {
            "enabled": True, "startup_failure_policy": "optional"}}},
         True, "Optional Agent Skills process host is unavailable"),
        ("required", {"llm": {"agent_skills": {
            "enabled": True, "startup_failure_policy": "required"}}},
         False, "THEMIS_ENABLE_LLM=OFF"),
        ("default-required", {"llm": {"agent_skills": {"enabled": True}}},
         False, "THEMIS_ENABLE_LLM=OFF"),
        ("malformed-top", [], False, "top-level configuration must be an object"),
        ("malformed-llm", {"llm": []}, False, "llm must be an object"),
        ("malformed-skills", {"llm": {"agent_skills": []}},
         False, "llm.agent_skills must be an object"),
        ("malformed-enabled", {"llm": {"agent_skills": {"enabled": "true"}}},
         False, "enabled must be a boolean"),
        ("malformed-policy", {"llm": {"agent_skills": {
            "enabled": True, "startup_failure_policy": "OPTIONAL"}}},
         False, "startup_failure_policy must be"),
        ("null-policy", {"llm": {"agent_skills": {
            "enabled": True, "startup_failure_policy": None}}},
         False, "startup_failure_policy must be"),
    )
    with tempfile.TemporaryDirectory(prefix="themis-skills-no-llm-") as directory:
        root = Path(directory)
        for name, config, should_listen, expected in cases:
            with socket.socket() as reservation:
                reservation.bind((host, 0))
                port = reservation.getsockname()[1]
            config_path = root / f"{name}.json"
            config_path.write_text(json.dumps(config), encoding="utf-8")
            with (root / f"{name}.log").open("w+", encoding="utf-8") as log:
                child = subprocess.Popen(
                    [os.path.abspath(binary), "--db", str(root / f"db-{name}"),
                     "--host", host, "--port", str(port), "--threads", "2",
                     "--config", str(config_path), "--server-profile", "minimal",
                     "--allow-stub-hsm", "--allow-degraded-build"],
                    stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT)
                try:
                    deadline = time.monotonic() + 90
                    listened = False
                    while child.poll() is None and time.monotonic() < deadline:
                        try:
                            with socket.create_connection((host, port), timeout=1):
                                listened = True
                                break
                        except OSError:
                            time.sleep(0.2)
                    if not listened and child.poll() is None:
                        raise TimeoutError(f"{name}: server did not start or exit")
                    log.flush()
                    log.seek(0)
                    output = log.read()
                    assert listened == should_listen, (name, child.poll(), output[-12000:])
                    if not should_listen:
                        assert child.returncode != 0, (name, output[-12000:])
                    if expected:
                        assert expected in output, (name, output[-12000:])
                finally:
                    if child.poll() is None:
                        child.terminate()
                        try:
                            child.wait(timeout=15)
                        except subprocess.TimeoutExpired:
                            child.kill()
                            child.wait(timeout=15)
    print("Agent Skills no-LLM startup process cases passed")


def assert_lora_rpc_rejected(binary, base_config, root, host, port, environment):
    cases = (
        (
            {"consumer_follow": {}},
            "consumer_follow is unsupported",
        ),
        (
            {"enabled": True},
            "lora_manifest_rpc.enabled is unsupported",
        ),
    )
    for index, (rpc_config, expected_message) in enumerate(cases):
        config = json.loads(base_config.read_text(encoding="utf-8"))
        config["sharding"] = {"lora_manifest_rpc": rpc_config}
        config_path = root / f"lora-rpc-rejected-{index}.json"
        config_path.write_text(json.dumps(config), encoding="utf-8")
        result = subprocess.run(
            [
                os.path.abspath(binary),
                "--db", str(root / f"lora-rpc-rejected-db-{index}"),
                "--host", host,
                "--port", str(port),
                "--threads", "2",
                "--config", str(config_path),
                "--server-profile", "minimal",
                "--allow-stub-hsm",
                "--allow-degraded-build",
            ],
            stdin=subprocess.DEVNULL,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            timeout=30,
            env=environment,
        )
        assert result.returncode != 0, (
            "unsupported LoRA RPC configuration unexpectedly started")
        assert expected_message in result.stdout, result.stdout[-12000:]


def main():
    import argparse

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", required=True)
    parser.add_argument("--llm-disabled-only", action="store_true",
                        help="exercise startup using a THEMIS_ENABLE_LLM=OFF server")
    args = parser.parse_args()

    if args.llm_disabled_only:
        assert_llm_disabled_startup(args.binary)
        return 0

    host = "127.0.0.1"
    with socket.socket() as reservation:
        reservation.bind((host, 0))
        port = reservation.getsockname()[1]

    with tempfile.TemporaryDirectory(prefix="themis-agent-skills-process-") as directory:
        root = Path(directory)
        skills_root = root / "skills"
        skill_root = skills_root / "process-test-skill"
        skill_root.mkdir(parents=True)
        (skill_root / "SKILL.md").write_text(
            "---\nname: process-test-skill\ndescription: Process E2E fixture.\n---\n"
            "Use only authorized host operations.\n",
            encoding="utf-8",
        )

        mode_spec = root / "mode-pack.yaml"
        mode_spec.write_text(
            """apiVersion: themis.ai/v1
kind: ThemisModePack
metadata:
  name: agent-skills-process-test
  version: "1.0.0"
default_mode: agentic
tools:
  - name: list_skills
    description: List the selected skill
    schema: {type: object}
  - name: load_skill
    description: Load the selected skill
    schema: {type: object}
  - name: read_skill_resource
    description: Read a selected resource
    schema: {type: object}
modes:
  - id: agentic
    model: default
    tools_allowed: [list_skills, load_skill, read_skill_resource]
    budgets: {max_tokens: 128, timeout_ms: 5000}
""",
            encoding="utf-8",
        )

        config = root / "config.json"
        config.write_text(json.dumps({
            "features": {"mcp": False},
            "llm": {
                "agent_skills": {
                    "enabled": True,
                    "root": str(skills_root),
                    "startup_failure_policy": "required",
                },
                "orchestrator": {
                    "enabled": True,
                    "mode_spec_path": str(mode_spec),
                },
            },
        }), encoding="utf-8")

        policies = root / "policies.json"
        policies.write_text(json.dumps({"policies": [{
            "id": "agent-skills-list-only",
            "subjects": ["rag_reader"],
            "actions": ["llm.agent.skills.list"],
            "resources": ["/agent_skills"],
            "effect": "allow",
        }]}), encoding="utf-8")

        environment = os.environ.copy()
        for name in (
            "THEMIS_TOKEN_ADMIN",
            "THEMIS_TOKEN_READONLY",
            "THEMIS_TOKEN_ANALYST",
            "THEMIS_TOKEN_RAG",
            "THEMIS_TOKEN_RAG_TENANT",
            "THEMIS_ENTITY_TENANT_ID",
            "THEMIS_ENTITY_TRUSTED_SINGLE_TENANT",
            "THEMIS_JWT_JWKS_URL",
            "THEMIS_JWT_EXPECTED_ISSUER",
            "THEMIS_JWT_EXPECTED_AUDIENCE",
            "THEMIS_JWT_TENANT_CLAIM",
            "THEMIS_OPA_ENDPOINT_URL",
        ):
            environment.pop(name, None)
        environment["THEMIS_TOKEN_RAG"] = "agent-skills-process-token"
        environment["THEMIS_TOKEN_RAG_TENANT"] = "tenant-process-test"
        environment["THEMIS_POLICIES_PATH"] = str(policies)
        environment["THEMIS_ALLOW_UNAUTHENTICATED"] = "false"

        with (root / "server.log").open("w+", encoding="utf-8") as log:
            child = subprocess.Popen(
                [
                    os.path.abspath(args.binary),
                    "--db", str(root / "db"),
                    "--host", host,
                    "--port", str(port),
                    "--threads", "2",
                    "--config", str(config),
                    "--server-profile", "minimal",
                    "--allow-stub-hsm",
                    "--allow-degraded-build",
                ],
                stdin=subprocess.DEVNULL,
                stdout=log,
                stderr=subprocess.STDOUT,
                env=environment,
            )

            def request(path, token=None, tenant=None, body=None):
                client = http.client.HTTPConnection(host, port, timeout=10)
                headers = {}
                if token:
                    headers["Authorization"] = f"Bearer {token}"
                if tenant:
                    headers["X-Tenant-ID"] = tenant
                if body is not None:
                    headers["Content-Type"] = "application/json"
                try:
                    client.request("GET" if body is None else "POST",
                                   path, body=body, headers=headers)
                    response = client.getresponse()
                    return response.status, response.read().decode("utf-8", "replace")
                finally:
                    client.close()

            try:
                deadline = time.monotonic() + 90
                while True:
                    if child.poll() is not None:
                        raise RuntimeError(
                            f"server exited before listening with {child.returncode}")
                    if time.monotonic() >= deadline:
                        raise TimeoutError("server did not start listening")
                    try:
                        with socket.create_connection((host, port), timeout=1):
                            break
                    except OSError:
                        time.sleep(0.2)

                status, body = request("/api/v1/agent/skills")
                assert status == 401, (status, body)

                token = "agent-skills-process-token"
                tenant = "tenant-process-test"
                status, body = request(
                    "/api/v1/agent/skills", token=token, tenant=tenant)
                assert status == 200, (status, body)
                listing = json.loads(body)
                assert len(listing["skills"]) == 1, listing
                skill = listing["skills"][0]
                assert skill["name"] == "process-test-skill", skill
                assert set(skill) == {
                    "name",
                    "description",
                    "revision_sha256",
                }, skill

                status, body = request(
                    "/api/v1/agent/skills", token=token, tenant="tenant-other")
                assert status == 403, (status, body)

                denied_use = json.dumps({
                    "name": skill["name"],
                    "revision_sha256": skill["revision_sha256"],
                    "prompt": "Use the selected skill.",
                })
                status, body = request(
                    "/api/v1/agent/skills", token=token, tenant=tenant,
                    body=denied_use)
                assert status == 403, (status, body)

                print(
                    "Main-server Agent Skills E2E passed: authenticated listing, "
                    "tenant binding, and exact list-only policy")
            except Exception:
                log.flush()
                log.seek(0)
                print(log.read()[-12000:], file=sys.stderr)
                raise
            finally:
                if child.poll() is None:
                    child.terminate()
                    try:
                        child.wait(timeout=15)
                    except subprocess.TimeoutExpired:
                        child.kill()
                        child.wait(timeout=15)

        assert_lora_rpc_rejected(
            args.binary, config, root, host, port, environment)

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
