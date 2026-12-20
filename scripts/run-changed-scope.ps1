#!/usr/bin/env pwsh
<#
.SYNOPSIS
Runs the smallest focused validation set derived from Git changes.
.DESCRIPTION
Uses compile_commands.json and the configured CTest JSON inventory to select
only affected module targets and focused tests. This command intentionally does
not replace the separate windows-release build/test gate.
#>

[CmdletBinding()]
param(
    [string]$BuildDir = "F:\CopilotSessionBuilds\ThemisDB",
    [string]$Base,
    [int]$Jobs = 16,
    [int]$MaxTests = 20,
    [switch]$PlanOnly
)

$ErrorActionPreference = "Stop"
$repoRoot = (git rev-parse --show-toplevel).Trim()
if ($LASTEXITCODE -ne 0) {
    throw "This command must run inside a Git worktree."
}

$planPath = Join-Path ([IO.Path]::GetTempPath()) (
    "themis-changed-scope-" + [Guid]::NewGuid().ToString("N") + ".json"
)
$arguments = @(
    "tools/ci/plan_changed_scope.py",
    "--repo-root", $repoRoot,
    "--build-dir", $BuildDir,
    "--max-tests", $MaxTests,
    "--json"
)
if ($Base) {
    $arguments += @("--base", $Base)
}

try {
    & python @arguments | Set-Content -Path $planPath -Encoding utf8
    if ($LASTEXITCODE -ne 0) {
        throw "Changed-scope planning failed."
    }
    $plan = Get-Content $planPath -Raw | ConvertFrom-Json

    Write-Host "=== Changed scope ===" -ForegroundColor Cyan
    Write-Host "Modules: $($plan.modules -join ', ')"
    Write-Host "Build targets: $($plan.build_targets -join ', ')"
    Write-Host "Focused CTests: $($plan.ctest_names -join ', ')"
    Write-Host "Docs checks: $($plan.documentation_checks -join ', ')"
    if ($plan.release_gate_required) {
        Write-Host "Release gate required after this focused pass." -ForegroundColor Yellow
    }

    if ($PlanOnly) {
        return
    }
    if ($plan.warnings.Count -gt 0) {
        throw "Changed-scope plan requires review: $($plan.warnings -join '; ')"
    }

    if ($plan.requires_configure) {
        throw "CMake configuration changed; reconfigure the F: build tree before running this command."
    }

    & git diff --check
    if ($LASTEXITCODE -ne 0) {
        throw "git diff --check failed."
    }

    if ($plan.build_targets.Count -gt 0) {
        & cmake --build $BuildDir --target @($plan.build_targets) --parallel $Jobs
        if ($LASTEXITCODE -ne 0) {
            throw "Focused build failed."
        }
    }

    if ($plan.ctest_names.Count -gt 0) {
        $escaped = $plan.ctest_names |
            ForEach-Object { [Regex]::Escape([string]$_) }
        $regex = "^(" + ($escaped -join "|") + ")$"
        & ctest --test-dir $BuildDir --output-on-failure -R $regex
        if ($LASTEXITCODE -ne 0) {
            throw "Focused CTest scope failed."
        }
    }

    if ($plan.documentation_checks -contains "doc-metadata" -and
        $plan.documentation_checks -contains "primary-doc-structure") {
        & python -m pytest -q tests/test_doc_metadata_gate.py tests/test_primary_doc_structure_gate.py
        if ($LASTEXITCODE -ne 0) {
            throw "Documentation gates failed."
        }
    }
    if ($plan.documentation_checks -contains "python-syntax") {
        $pythonFiles = @(
            $plan.changed_paths |
                Where-Object { $_ -match '\.py$' -and $_ -match '^(scripts|tools)/' } |
                Where-Object { Test-Path $_ }
        )
        foreach ($pythonFile in $pythonFiles) {
            & python -m py_compile $pythonFile
            if ($LASTEXITCODE -ne 0) {
                throw "Python syntax validation failed: $pythonFile"
            }
        }
    }
    if ($plan.documentation_checks -contains "wiki-sync") {
        & python scripts/ai-dev-llm-wiki-sync.py --fail-on-findings
        if ($LASTEXITCODE -ne 0) {
            throw "Developer wiki is not synchronized."
        }
    }

    Write-Host "Focused change-scope validation passed." -ForegroundColor Green
}
finally {
    Remove-Item $planPath -Force -ErrorAction SilentlyContinue
}
