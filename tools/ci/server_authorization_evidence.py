#!/usr/bin/env python3
"""Source inventory and fail-closed LCOV gate for the server authorization boundary.

The inventory is static evidence, not proof that optional transports are built,
registered, or authorized at runtime. Never classify a proto declaration as a
passing HTTP-registry test.
"""
import argparse
import json
from pathlib import Path
import re
import subprocess


ROOT = Path(__file__).resolve().parents[2]
CRITICAL_FILES = (
    "src/server/http_server.cpp",
    "src/server/auth_middleware.cpp",
    "src/server/policy_engine.cpp",
    "src/auth/jwt_validator.cpp",
)
LINE_THRESHOLD = 70
BRANCH_THRESHOLD = 60


def without_comments(text):
    """Preserve strings and line numbers while removing C++/proto comments."""
    pattern = r'"(?:\\.|[^"\\])*"|//[^\n]*|/\*.*?\*/'
    return re.sub(pattern, lambda m: m[0] if m[0].startswith('"')
                  else re.sub(r"[^\n]", " ", m[0]), text, flags=re.S)


def block(text, opening):
    """Extract a brace-balanced block, ignoring braces within string literals."""
    depth = 0
    for token in re.finditer(r'"(?:\\.|[^"\\])*"|[{}]', text[opening:]):
        if token[0] == "{":
            depth += 1
        elif token[0] == "}":
            depth -= 1
            if depth == 0:
                return text[opening + 1:opening + token.start()]
    raise ValueError("Unbalanced source block")


def proto_methods(path, source):
    source = without_comments(source)
    package = re.search(r"\bpackage\s+([\w.]+)\s*;", source)
    package = package[1] + "." if package else ""
    methods = []
    rpc_pattern = re.compile(
        r"\brpc\s+(\w+)\s*\(\s*(stream\s+)?([\w.]+)\s*\)"
        r"\s*returns\s*\(\s*(stream\s+)?([\w.]+)\s*\)")
    for service in re.finditer(r"\bservice\s+(\w+)\s*\{", source):
        body = block(source, service.end() - 1)
        matches = list(rpc_pattern.finditer(body))
        if len(matches) != len(re.findall(r"\brpc\s+\w+", body)):
            raise ValueError(f"Unparsed RPC declaration in {path}:{service[1]}")
        for rpc in matches:
            methods.append({
                "source": path, "service": package + service[1], "method": rpc[1],
                "full_method": "/" + package + service[1] + "/" + rpc[1],
                "request": rpc[3], "response": rpc[5],
                "client_streaming": bool(rpc[2]), "server_streaming": bool(rpc[4]),
                "authorization_owner": "native service implementation (not HTTP registry)",
                "runtime_verified": False,
            })
    if len(methods) != len(re.findall(r"\brpc\s+\w+", source)):
        raise ValueError(f"RPC outside a parsed service in {path}")
    return methods


def inventory(root=ROOT):
    source_path = "src/server/http_server.cpp"
    source = without_comments((root / source_path).read_text(encoding="utf-8"))
    enum_start = source.index("enum class Route {") + len("enum class Route ")
    enum_names = set(re.findall(r"\b(\w+)\s*(?:,|$)", block(source, enum_start)))
    enum_names.discard("NotFound")
    policies = re.findall(
        r'^THEMIS_ROUTE_POLICY\((\w+),\s*"([^"]*)"\)',
        (root / "include/server/route_auth_policy.inc").read_text(encoding="utf-8"), re.M)
    if len({name for name, _ in policies}) != len(policies):
        raise ValueError("Duplicate route authorization policy")
    policy_map = dict(policies)
    if enum_names != policy_map.keys():
        raise ValueError(f"Route/policy mismatch: missing={enum_names - policy_map.keys()}, "
                         f"extra={policy_map.keys() - enum_names}")
    classifier_start = source.index("Route classifyRoute(")
    classifier = block(source, source.index("{", classifier_start))
    selections = {}
    previous = 0
    for match in re.finditer(r"\breturn\s+Route::(\w+)\s*;", classifier):
        if match[1] == "NotFound":
            continue
        # Retain exact selection expressions, including named path constants.
        # This is intentionally not an invented concrete request for a dynamic path.
        context = classifier[previous:match.end()].strip()
        selections.setdefault(match[1], []).append({
            "selection_expression": context,
            "path_literals": re.findall(r'"(/[^"]*)"', context),
            "source_line": source[:source.index("{", classifier_start) + 1 +
                                  match.start()].count("\n") + 1,
        })
        previous = match.end()
    if set(selections) != enum_names:
        raise ValueError(f"Unclassified route policies: {enum_names - selections.keys()}")

    header = (root / "include/server/route_auth_policy.h").read_text(encoding="utf-8")
    def path_policies(name):
        section = header.split(name + "[] = {", 1)[1].split("};", 1)[0]
        return [{"path": path, "scope": scope} for path, scope in
                re.findall(r'\{"([^"]+)",\s*"([^"]*)"\}', section)]

    proto_paths = subprocess.check_output(
        ["git", "-C", str(root), "ls-files", "*.proto"], text=True).splitlines()
    protos = [{
        "path": path,
        "methods": proto_methods(path, (root / path).read_text(encoding="utf-8")),
    } for path in sorted(proto_paths)]
    http_routes = [{"route": name, "scope": scope, "selections": selections[name]}
                   for name, scope in policies]
    return {
        "schema_version": 1,
        "evidence_kind": "static source inventory; not runtime transport qualification",
        "http_transports": {
            "HTTP/1.1": "HttpServer::routeRequest",
            "HTTP/2": "Http2Session -> HttpServer::routeRequest (build gated)",
            "HTTP/3": "Http3Session -> HttpServer::routeRequest (build gated)",
            "SSE": "registered HTTP route plus handler-owned streaming checks",
        },
        "http_source": source_path,
        "http_classifier_source": classifier,
        "http_routes": http_routes,
        "websocket_and_tls_paths": path_policies("kWebSocketAuthPolicies"),
        "module_router_prefixes": path_policies("kExtensionAuthPolicies"),
        "graphql_paths": [row for row in http_routes if row["route"].startswith("GraphQL")],
        "proto_files": protos,
        "summary": {
            "http_routes": len(http_routes),
            "proto_files": len(protos),
            "proto_methods": sum(len(proto["methods"]) for proto in protos),
        },
    }


def coverage_evidence(text, critical_files=CRITICAL_FILES):
    """Merge DA/BRDA identities across LCOV records, treating '-' as uncovered."""
    records = {path: {"lines": {}, "branches": {}} for path in critical_files}
    current = None
    for line in text.splitlines():
        if line.startswith("SF:"):
            source = line[3:].replace("\\", "/")
            current = next((records[path] for path in records
                            if source == path or source.endswith("/" + path)), None)
        elif line == "end_of_record":
            current = None
        elif current is not None and line.startswith("DA:"):
            number, count, *_ = line[3:].split(",")
            current["lines"][number] = current["lines"].get(number, False) or int(count) > 0
        elif current is not None and line.startswith("BRDA:"):
            number, group, branch, count = line[5:].split(",")
            key = (number, group, branch)
            current["branches"][key] = (current["branches"].get(key, False) or
                                       (count != "-" and int(count) > 0))
    measurements = {}
    for path, data in records.items():
        row = {}
        for kind in ("lines", "branches"):
            values = data[kind].values()
            row[kind + "_found"] = len(values)
            row[kind + "_hit"] = sum(values)
            row[kind + "_percent"] = 100 * sum(values) / len(values) if values else None
        row["passed"] = (
            row["lines_percent"] is not None and row["branches_percent"] is not None and
            row["lines_percent"] >= LINE_THRESHOLD and
            row["branches_percent"] >= BRANCH_THRESHOLD)
        measurements[path] = row
    return {
        "minimum_line_percent": LINE_THRESHOLD, "minimum_branch_percent": BRANCH_THRESHOLD,
        "missing_or_uninstrumented_is_failure": True, "files": measurements,
        "passed": all(row["passed"] for row in measurements.values()),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=("inventory", "coverage"))
    parser.add_argument("--lcov", type=Path)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    if args.command == "coverage":
        if not args.lcov:
            parser.error("coverage requires --lcov")
        result = coverage_evidence(args.lcov.read_text(encoding="utf-8"))
    else:
        result = inventory()
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(result.get("summary", {"passed": result.get("passed")})))
    return 0 if result.get("passed", True) else 1


if __name__ == "__main__":
    raise SystemExit(main())
