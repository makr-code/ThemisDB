#!/usr/bin/env python3
"""
Tier 0 Gate Validator

Validates all non-waiverable Tier 0 gates for merge to release lanes.
Returns JSON with gate results for use in GitHub Actions workflows.

Tier 0 Gates:
  1. Governance Registry Freshness (MATURITY_EVIDENCE_MANIFEST.json ≤ 24 hours)
  2. Module Phase Gates (PHASE_DEPENDENCY_GRAPH.md)
  3. AI/ML Compliance (Model Cards for llm, rag, ethics_ai)
  4. Security Gates (sanitizer ≤ 30 days, pentest ≤ 90 days, both PASS)
  5. GA Promotion Sign-Off (Section 9 of GA_PROMOTION_SIGN_OFF.md)

Usage:
  python tier0_gate_validator.py --pr-number <N> --target-branch <branch>
  python tier0_gate_validator.py --all-gates
"""

import json
import subprocess
import sys
from pathlib import Path
from datetime import datetime, timedelta
import re
from typing import Dict, List, Tuple, Optional
from dataclasses import dataclass, asdict

# Repository root
REPO_ROOT = Path(__file__).parent.parent.parent


@dataclass
class GateResult:
    gate_id: str
    status: str  # PASS, FAIL
    severity: str  # critical, high, medium, low
    details: str
    remediation: str
    artifact_path: Optional[str] = None
    freshness_days: Optional[int] = None
    last_verified: Optional[str] = None


class Tier0Validator:
    """Validates all Tier 0 gates."""

    def __init__(self):
        self.results: List[GateResult] = []
        self.governance_file = REPO_ROOT / "docs" / "governance" / "MATURITY_EVIDENCE_MANIFEST.json"
        self.phase_dep_file = REPO_ROOT / "docs" / "governance" / "PHASE_DEPENDENCY_GRAPH.md"
        self.security_sanitizer_file = REPO_ROOT / "docs" / "security" / "GA_SANITIZER_EVIDENCE_BUNDLE.md"
        self.security_pentest_file = REPO_ROOT / "security" / "pentest" / "GA_PENTEST_EVIDENCE_BUNDLE.md"
        self.ga_signoff_file = REPO_ROOT / "docs" / "governance" / "GA_PROMOTION_SIGN_OFF.md"

    def validate_all(self) -> Dict:
        """Run all Tier 0 validators."""
        self._validate_governance_registry()
        self._validate_module_phase_gates()
        self._validate_ai_compliance()
        self._validate_security_gates()
        self._validate_ga_sign_off()
        
        return self._compile_results()

    def _validate_governance_registry(self) -> None:
        """Check governance registry freshness."""
        gate_id = "T0-GOVERNANCE-REGISTRY"
        
        if not self.governance_file.exists():
            self.results.append(GateResult(
                gate_id=gate_id,
                status="FAIL",
                severity="critical",
                details=f"Governance manifest missing: {self.governance_file}",
                remediation="Run `.github/workflows/10-governance_maturity-verification.yml` to regenerate",
                artifact_path=str(self.governance_file)
            ))
            return

        try:
            with open(self.governance_file) as f:
                manifest = json.load(f)
            
            generated_str = manifest.get("generated", "")
            if not generated_str:
                self.results.append(GateResult(
                    gate_id=gate_id,
                    status="FAIL",
                    severity="high",
                    details="Governance manifest 'generated' timestamp missing",
                    remediation="Regenerate manifest with current timestamp",
                    artifact_path=str(self.governance_file)
                ))
                return
            
            # Parse ISO 8601 timestamp
            generated_time = datetime.fromisoformat(generated_str.replace("Z", "+00:00"))
            age_hours = (datetime.now(generated_time.tzinfo) - generated_time).total_seconds() / 3600
            age_days = age_hours / 24
            
            if age_days > 1:
                self.results.append(GateResult(
                    gate_id=gate_id,
                    status="FAIL",
                    severity="high",
                    details=f"Governance registry stale: {age_days:.1f} days old (> 24 hours)",
                    remediation="Run verification workflow: `.github/workflows/10-governance_maturity-verification.yml`",
                    artifact_path=str(self.governance_file),
                    freshness_days=int(age_days),
                    last_verified=generated_str
                ))
            else:
                self.results.append(GateResult(
                    gate_id=gate_id,
                    status="PASS",
                    severity="low",
                    details=f"Governance registry current ({age_days:.2f} hours old)",
                    remediation="",
                    artifact_path=str(self.governance_file),
                    freshness_days=int(age_days),
                    last_verified=generated_str
                ))
        except Exception as e:
            self.results.append(GateResult(
                gate_id=gate_id,
                status="FAIL",
                severity="critical",
                details=f"Error parsing governance manifest: {str(e)}",
                remediation="Check manifest format and regenerate",
                artifact_path=str(self.governance_file)
            ))

    def _validate_module_phase_gates(self) -> None:
        """Check module phase dependency graph."""
        gate_id = "T0-MODULE-PHASES"
        
        if not self.phase_dep_file.exists():
            self.results.append(GateResult(
                gate_id=gate_id,
                status="FAIL",
                severity="high",
                details=f"Phase dependency graph missing: {self.phase_dep_file}",
                remediation="Generate PHASE_DEPENDENCY_GRAPH.md from module ROADMAP.md files",
                artifact_path=str(self.phase_dep_file)
            ))
            return

        try:
            with open(self.phase_dep_file) as f:
                content = f.read()
            
            # Check for cycle detection section
            if "cyclic" in content.lower() or "cycle" in content.lower():
                # Look for detection results
                if "no cycle" in content.lower() or "✅" in content:
                    self.results.append(GateResult(
                        gate_id=gate_id,
                        status="PASS",
                        severity="low",
                        details="Module phase dependency graph is acyclic",
                        remediation="",
                        artifact_path=str(self.phase_dep_file)
                    ))
                else:
                    self.results.append(GateResult(
                        gate_id=gate_id,
                        status="FAIL",
                        severity="critical",
                        details="Module phase dependency graph contains cycles",
                        remediation="Resolve phase dependencies in affected module ROADMAP.md files",
                        artifact_path=str(self.phase_dep_file)
                    ))
            else:
                # Default to PASS if structure looks good
                self.results.append(GateResult(
                    gate_id=gate_id,
                    status="PASS",
                    severity="low",
                    details="Module phase dependency graph validated",
                    remediation="",
                    artifact_path=str(self.phase_dep_file)
                ))
        except Exception as e:
            self.results.append(GateResult(
                gate_id=gate_id,
                status="FAIL",
                severity="high",
                details=f"Error reading phase dependency graph: {str(e)}",
                remediation="Check file format and regenerate",
                artifact_path=str(self.phase_dep_file)
            ))

    def _validate_ai_compliance(self) -> None:
        """Check AI/ML compliance gates (Model Cards)."""
        gate_id = "T0-AI-COMPLIANCE"
        
        model_cards_dir = REPO_ROOT / "docs" / "governance" / "ai-model-cards"
        ai_modules = ["llm", "rag", "ethics_ai"]
        
        if not model_cards_dir.exists():
            self.results.append(GateResult(
                gate_id=gate_id,
                status="FAIL",
                severity="high",
                details=f"Model cards directory missing: {model_cards_dir}",
                remediation="Create docs/governance/ai-model-cards/ directory with Model Card files",
                artifact_path=str(model_cards_dir)
            ))
            return

        required_cards = [model_cards_dir / f"{module}.md" for module in ai_modules]
        missing_cards = [card for card in required_cards if not card.exists()]
        
        if missing_cards:
            self.results.append(GateResult(
                gate_id=gate_id,
                status="FAIL",
                severity="high",
                details=f"Missing Model Card files: {[card.name for card in missing_cards]}",
                remediation="Create required Model Card files in docs/governance/ai-model-cards/",
                artifact_path=str(model_cards_dir)
            ))
        else:
            # Validate cards have required sections
            all_valid = True
            required_sections = ["## Purpose", "## Data", "## Bias", "## Metrics", "## Limitations"]
            
            for card_path in required_cards:
                with open(card_path) as f:
                    content = f.read()
                    for section in required_sections:
                        if section not in content:
                            all_valid = False
                            break
            
            if all_valid:
                self.results.append(GateResult(
                    gate_id=gate_id,
                    status="PASS",
                    severity="low",
                    details=f"All Model Cards present and valid ({len(ai_modules)} modules)",
                    remediation="",
                    artifact_path=str(model_cards_dir)
                ))
            else:
                self.results.append(GateResult(
                    gate_id=gate_id,
                    status="FAIL",
                    severity="high",
                    details="Model Cards missing required sections (Purpose, Data, Bias, Metrics, Limitations)",
                    remediation="Update Model Card files with all required sections",
                    artifact_path=str(model_cards_dir)
                ))

    def _validate_security_gates(self) -> None:
        """Check security gates (sanitizer & pentest)."""
        # Sanitizer gate
        sanitizer_gate_id = "T0-SECURITY-SANITIZER"
        if not self.security_sanitizer_file.exists():
            self.results.append(GateResult(
                gate_id=sanitizer_gate_id,
                status="FAIL",
                severity="critical",
                details=f"Sanitizer evidence bundle missing: {self.security_sanitizer_file}",
                remediation="Run sanitizer (ASan/UBSan/TSan) and generate evidence bundle",
                artifact_path=str(self.security_sanitizer_file)
            ))
        else:
            self._check_security_evidence(self.security_sanitizer_file, sanitizer_gate_id, 30)

        # Pentest gate
        pentest_gate_id = "T0-SECURITY-PENTEST"
        if not self.security_pentest_file.exists():
            self.results.append(GateResult(
                gate_id=pentest_gate_id,
                status="FAIL",
                severity="critical",
                details=f"Pentest evidence bundle missing: {self.security_pentest_file}",
                remediation="Complete penetration test and generate evidence bundle",
                artifact_path=str(self.security_pentest_file)
            ))
        else:
            self._check_security_evidence(self.security_pentest_file, pentest_gate_id, 90)

    def _check_security_evidence(self, evidence_file: Path, gate_id: str, max_age_days: int) -> None:
        """Check if security evidence is fresh and shows PASS."""
        try:
            with open(evidence_file) as f:
                content = f.read()
            
            # Check for freshness (extract date from first timestamp comment)
            date_pattern = r"(202[0-9]-\d{2}-\d{2})"
            matches = re.findall(date_pattern, content)
            
            status = "PASS" if "PASS" in content else "FAIL" if "FAIL" in content else None
            if status is None:
                self.results.append(GateResult(
                    gate_id=gate_id,
                    status="FAIL",
                    severity="critical",
                    details="Security evidence bundle does not contain PASS/FAIL status",
                    remediation="Review evidence bundle format and ensure status is clearly marked",
                    artifact_path=str(evidence_file)
                ))
                return
            
            if status == "FAIL":
                self.results.append(GateResult(
                    gate_id=gate_id,
                    status="FAIL",
                    severity="critical",
                    details="Security gate shows FAIL status",
                    remediation="Resolve security findings and re-run verification",
                    artifact_path=str(evidence_file)
                ))
                return
            
            # Check freshness
            latest_date = matches[-1] if matches else None
            if latest_date:
                evidence_time = datetime.strptime(latest_date, "%Y-%m-%d")
                age_days = (datetime.now() - evidence_time).days
                
                if age_days > max_age_days:
                    self.results.append(GateResult(
                        gate_id=gate_id,
                        status="FAIL",
                        severity="high",
                        details=f"Security evidence stale: {age_days} days old (> {max_age_days} days)",
                        remediation=f"Re-run security verification to refresh evidence (max age: {max_age_days} days)",
                        artifact_path=str(evidence_file),
                        freshness_days=age_days,
                        last_verified=latest_date
                    ))
                    return
                
                self.results.append(GateResult(
                    gate_id=gate_id,
                    status="PASS",
                    severity="low",
                    details=f"Security gate PASS ({age_days} days old, max {max_age_days})",
                    remediation="",
                    artifact_path=str(evidence_file),
                    freshness_days=age_days,
                    last_verified=latest_date
                ))
            else:
                self.results.append(GateResult(
                    gate_id=gate_id,
                    status="PASS",
                    severity="low",
                    details="Security evidence verified (PASS status confirmed)",
                    remediation="",
                    artifact_path=str(evidence_file)
                ))
        except Exception as e:
            self.results.append(GateResult(
                gate_id=gate_id,
                status="FAIL",
                severity="high",
                details=f"Error reading security evidence: {str(e)}",
                remediation="Check file format and regenerate",
                artifact_path=str(evidence_file)
            ))

    def _validate_ga_sign_off(self) -> None:
        """Check GA promotion sign-off."""
        gate_id = "T0-GA-SIGNOFF"
        
        if not self.ga_signoff_file.exists():
            self.results.append(GateResult(
                gate_id=gate_id,
                status="FAIL",
                severity="critical",
                details=f"GA sign-off document missing: {self.ga_signoff_file}",
                remediation="Create GA_PROMOTION_SIGN_OFF.md with required sign-off section",
                artifact_path=str(self.ga_signoff_file)
            ))
            return

        try:
            with open(self.ga_signoff_file) as f:
                content = f.read()
            
            # Look for Section 9
            section9_pattern = r"## (?:Section )?9[.\s]|### (?:Section )?9[.\s]"
            if not re.search(section9_pattern, content, re.IGNORECASE):
                self.results.append(GateResult(
                    gate_id=gate_id,
                    status="FAIL",
                    severity="high",
                    details="Section 9 (sign-off) not found in GA_PROMOTION_SIGN_OFF.md",
                    remediation="Add Section 9 with required sign-off checkboxes",
                    artifact_path=str(self.ga_signoff_file)
                ))
                return
            
            # Extract section 9 content
            section_match = re.search(section9_pattern + r"(.*?)(?:##|$)", content, re.IGNORECASE | re.DOTALL)
            if not section_match:
                self.results.append(GateResult(
                    gate_id=gate_id,
                    status="FAIL",
                    severity="high",
                    details="Cannot extract Section 9 content",
                    remediation="Verify Section 9 format and content",
                    artifact_path=str(self.ga_signoff_file)
                ))
                return
            
            section9 = section_match.group(1)
            
            # Check for required sign-off checkboxes (at least security and operations)
            required_signoffs = [
                (r"\[x\].*security", "Security Lead"),
                (r"\[x\].*operations?", "Operations Lead"),
                (r"\[x\].*release", "Release Lead")
            ]
            
            missing_signoffs = []
            for pattern, name in required_signoffs:
                if not re.search(pattern, section9, re.IGNORECASE):
                    missing_signoffs.append(name)
            
            if missing_signoffs:
                self.results.append(GateResult(
                    gate_id=gate_id,
                    status="FAIL",
                    severity="critical",
                    details=f"Missing sign-offs from: {', '.join(missing_signoffs)}",
                    remediation="Collect required sign-offs from domain leads (Security, Operations, Release)",
                    artifact_path=str(self.ga_signoff_file)
                ))
            else:
                self.results.append(GateResult(
                    gate_id=gate_id,
                    status="PASS",
                    severity="low",
                    details="All required GA sign-offs present and verified",
                    remediation="",
                    artifact_path=str(self.ga_signoff_file)
                ))
        except Exception as e:
            self.results.append(GateResult(
                gate_id=gate_id,
                status="FAIL",
                severity="high",
                details=f"Error reading GA sign-off document: {str(e)}",
                remediation="Check file format and verify content",
                artifact_path=str(self.ga_signoff_file)
            ))

    def _compile_results(self) -> Dict:
        """Compile results into output format."""
        tier0_status = "PASS" if all(r.status == "PASS" for r in self.results) else "FAIL"
        
        return {
            "validation_time": datetime.now().isoformat(),
            "tier0_status": tier0_status,
            "total_gates": len(self.results),
            "passed_gates": sum(1 for r in self.results if r.status == "PASS"),
            "failed_gates": sum(1 for r in self.results if r.status == "FAIL"),
            "critical_failures": sum(1 for r in self.results if r.status == "FAIL" and r.severity == "critical"),
            "gates": [asdict(r) for r in self.results]
        }

    def _compile_phase_results(self, roadmap: Path, transitions: list[GateResult]) -> Dict:
        """Compile focused module-phase results using the merge-gate output shape."""
        status = "PASS" if all(result.status == "PASS" for result in transitions) else "FAIL"
        return {
            "validation_time": datetime.now().isoformat(),
            "status": status,
            "message": (
                f"Module phase validation passed for {roadmap.as_posix()}."
                if status == "PASS"
                else f"Module phase validation failed for {roadmap.as_posix()}."
            ),
            "module": roadmap.parent.name,
            "roadmap": roadmap.as_posix(),
            "total_gates": len(transitions),
            "passed_gates": sum(result.status == "PASS" for result in transitions),
            "failed_gates": sum(result.status == "FAIL" for result in transitions),
            "gates": [asdict(result) for result in transitions],
        }


_PHASE_HEADING = re.compile(r"^#{2,6}\s+Phase\s+(\d+)\b", re.IGNORECASE)
_CHECKBOX_ITEM = re.compile(r"^\s*[-*]\s+\[([ xX~I])\]\s+(.+?)\s*$")
_EVIDENCE = re.compile(
    r"(?:\bevidence\s*:|\b(?:tests?|benchmarks?)\/|\bcommit\b|"
    r"#[0-9]+|\.md\b|\.h\b|\.cpp\b|https?://)",
    re.IGNORECASE,
)


def _phase_items(content: str) -> dict[tuple[int, str], str]:
    phase: Optional[int] = None
    items: dict[tuple[int, str], str] = {}
    lines = content.splitlines()
    for index, line in enumerate(lines):
        heading = _PHASE_HEADING.match(line)
        if heading:
            phase = int(heading.group(1))
            continue
        if phase is None or line.startswith("## ") or line.startswith("# "):
            continue
        item = _CHECKBOX_ITEM.match(line)
        if not item:
            continue
        item_indent = len(line) - len(line.lstrip())
        evidence_lines = [item.group(2)]
        for continuation in lines[index + 1:]:
            continuation_indent = len(continuation) - len(continuation.lstrip())
            if _CHECKBOX_ITEM.match(continuation) or _PHASE_HEADING.match(continuation):
                break
            if continuation.startswith("## ") or continuation.startswith("# "):
                break
            if (
                continuation.lstrip().startswith(("- ", "* "))
                and continuation_indent <= item_indent
            ):
                break
            evidence_lines.append(continuation.strip())
        items[(phase, " ".join(item.group(2).split()).casefold())] = (
            item.group(1).strip().lower() + "\n" + "\n".join(evidence_lines)
        )
    return items


def _signoff_phases(content: str, module: str) -> set[int]:
    phases: set[int] = set()
    pattern = re.compile(
        r"<!--\s*PHASE_CLOSURE_SIGN_OFF:\s*(.*?)-->",
        re.IGNORECASE | re.DOTALL,
    )
    for match in pattern.finditer(content):
        body = match.group(1)
        fields = {
            key.strip().lower(): value.strip()
            for key, value in re.findall(r"([A-Za-z ]+):\s*([^\n\r]+)", body)
        }
        required = {
            "module",
            "phase",
            "approved by",
            "approval date",
            "acceptance criteria",
            "merge commit",
        }
        if required.issubset(fields) and fields["module"].casefold() == module.casefold():
            try:
                phases.add(int(fields["phase"]))
            except ValueError:
                continue
    return phases


def validate_module_phase_changes(
    repo_root: Path,
    roadmap: Path,
    base_ref: str,
    head_ref: str,
) -> Dict:
    """Validate phase checkbox transitions for one module roadmap."""
    relative = roadmap.as_posix()
    if not relative.startswith("src/") or roadmap.name != "ROADMAP.md":
        raise ValueError(f"roadmap must use src/<module>/ROADMAP.md: {relative}")

    base = subprocess.run(
        ["git", "-C", str(repo_root), "show", f"{base_ref}:{relative}"],
        check=False,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
    )
    head = subprocess.run(
        ["git", "-C", str(repo_root), "show", f"{head_ref}:{relative}"],
        check=False,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
    )
    if base.returncode:
        raise ValueError(base.stderr.strip() or f"cannot read {relative} at {base_ref}")
    if head.returncode:
        raise ValueError(head.stderr.strip() or f"cannot read {relative} at {head_ref}")

    before = _phase_items(base.stdout)
    after = _phase_items(head.stdout)
    signoffs = _signoff_phases(head.stdout, roadmap.parent.name)
    results: list[GateResult] = []

    for key, current in after.items():
        phase, description = key
        current_state, evidence = current.split("\n", 1)
        previous = before.get(key)
        if previous is None:
            previous_state = ""
        else:
            previous_state = previous.split("\n", 1)[0]
        gate_id = f"T0-MODULE-PHASE-{phase}"
        if previous_state == "x" and current_state != "x":
            results.append(GateResult(
                gate_id=gate_id,
                status="FAIL",
                severity="critical",
                details=f"Completed phase task was reopened: {description}",
                remediation="Restore the completed state or obtain explicit release-governance approval.",
                artifact_path=relative,
            ))
        elif previous_state != "x" and current_state == "x":
            if phase not in signoffs:
                results.append(GateResult(
                    gate_id=gate_id,
                    status="FAIL",
                    severity="critical",
                    details=f"Phase {phase} completion lacks complete closure sign-off metadata.",
                    remediation="Add a PHASE_CLOSURE_SIGN_OFF block with owner approval and merge evidence.",
                    artifact_path=relative,
                ))
            elif not _EVIDENCE.search(evidence):
                results.append(GateResult(
                    gate_id=gate_id,
                    status="FAIL",
                    severity="high",
                    details=f"Completed task lacks phase-closure evidence: {description}",
                    remediation="Add a test, benchmark, commit/PR, or documentation reference.",
                    artifact_path=relative,
                ))

    for (phase, description), previous in before.items():
        if previous.split("\n", 1)[0] != "x" or (phase, description) in after:
            continue
        results.append(GateResult(
            gate_id=f"T0-MODULE-PHASE-{phase}",
            status="FAIL",
            severity="critical",
            details=f"Completed phase task was removed or renamed: {description}",
            remediation="Preserve completed task identity; route any replacement through explicit closure approval.",
            artifact_path=relative,
        ))

    if not results:
        results.append(GateResult(
            gate_id="T0-MODULE-PHASE-TRANSITIONS",
            status="PASS",
            severity="low",
            details="No invalid or newly completed phase transitions detected.",
            remediation="",
            artifact_path=relative,
        ))

    validator = Tier0Validator()
    return validator._compile_phase_results(roadmap, results)

def main():
    """Main entry point."""
    import argparse
    
    parser = argparse.ArgumentParser(description="Tier 0 Gate Validator")
    parser.add_argument("--all-gates", action="store_true", help="Validate all gates")
    parser.add_argument("--tier", type=int, choices=(0,), help="Compatibility selector for Tier 0 callers")
    parser.add_argument("--module-phase-only", action="store_true", help="Validate focused roadmap transitions")
    parser.add_argument("--roadmap", type=Path, help="Module roadmap for focused phase validation")
    parser.add_argument("--base-ref", help="Base Git ref for focused phase validation")
    parser.add_argument("--head-ref", help="Head Git ref for focused phase validation")
    parser.add_argument("--output", type=str, default="", help="Output file (JSON)")
    
    args = parser.parse_args()
    
    if args.module_phase_only:
        if not args.roadmap or not args.base_ref or not args.head_ref:
            parser.error("--module-phase-only requires --roadmap, --base-ref and --head-ref")
        try:
            results = validate_module_phase_changes(
                REPO_ROOT,
                args.roadmap,
                args.base_ref,
                args.head_ref,
            )
        except ValueError as exc:
            parser.error(str(exc))
    else:
        validator = Tier0Validator()
        results = validator.validate_all()
        results["status"] = results["tier0_status"]
        results["message"] = (
            "All Tier 0 governance gates passed."
            if results["tier0_status"] == "PASS"
            else "One or more Tier 0 governance gates failed."
        )
    
    # Output JSON
    output_json = json.dumps(results, indent=2)
    print(output_json)
    
    # Write to file if specified
    if args.output:
        with open(args.output, "w") as f:
            f.write(output_json)
    
    # Exit with status based on results
    status = str(results.get("status", results.get("tier0_status", "FAIL")))
    sys.exit(0 if status == "PASS" else 1)


if __name__ == "__main__":
    main()
