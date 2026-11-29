$ErrorActionPreference = 'Stop'
$prior = 'C:\Users\mkrueger\.copilot\session-state\a41621a3-3a68-482a-93a1-f7a34f1c9894\files\codeql-sdk-018-offline'
$root = $PSScriptRoot
$suffix = [guid]::NewGuid().ToString('N').Substring(0,12)
$server = "e2e-gemma-ollama-$suffix"
$runner = "e2e-gemma-runner-$suffix"
$ollamaImage = 'sha256:4dea9fb511947e24a84237bb636b0203abcb2ff0d3fbc7b4ff865deb91362131'
$runnerImage = 'sha256:c58e2b364da03b0c804c7d660f2ecbedf2f221a382b9baa0b344b0144780ff43'
$available = (Get-CimInstance Win32_OperatingSystem).FreePhysicalMemory * 1KB
$disk = (Get-PSDrive C).Free
if ($available -lt 21GB -or $disk -lt 20GB) { throw "Insufficient headroom: RAM=$available disk=$disk" }
New-Item -ItemType Directory -Path "$root\ollama\tmp", "$root\sdk" | Out-Null
try {
    $cid = docker run -d --rm --pull never --name $server --network none --read-only --memory 13g --memory-swap 13g --cpus 2 --pids-limit 256 --cap-drop ALL --security-opt no-new-privileges --mount "type=bind,source=C:\Projects\ThemisDB\models\gemma4_latest.gguf,target=/model/model.gguf,readonly" --mount "type=bind,source=$root,target=/scratch" -e OLLAMA_HOST=127.0.0.1:11434 -e OLLAMA_MODELS=/scratch/ollama/models -e HOME=/scratch/ollama -e TMPDIR=/scratch/ollama/tmp -e OLLAMA_NO_CLOUD=1 -e CUDA_VISIBLE_DEVICES=-1 -e ROCR_VISIBLE_DEVICES=-1 -e GOMAXPROCS=2 $ollamaImage
    if ($LASTEXITCODE -ne 0) { throw 'Ollama container failed to start' }
    Write-Output "server_id=$cid"
    docker inspect $server --format 'server_network={{.HostConfig.NetworkMode}} readonly={{.HostConfig.ReadonlyRootfs}} memory={{.HostConfig.Memory}} swap={{.HostConfig.MemorySwap}} cpu={{.HostConfig.NanoCpus}} pids={{.HostConfig.PidsLimit}} mounts={{json .Mounts}}'
    $ready = $false
    for ($i = 0; $i -lt 30; $i++) {
        docker exec $server ollama list 2>$null | Out-Null
        if ($LASTEXITCODE -eq 0) { $ready = $true; break }
        Start-Sleep -Seconds 1
    }
    if (!$ready) { throw 'Ollama server did not become ready' }
    $create = Start-Process docker -PassThru -NoNewWindow -ArgumentList @('exec', $server, 'ollama', 'create', 'e2e-local', '-f', '/scratch/Modelfile') -RedirectStandardOutput "$root\create.out" -RedirectStandardError "$root\create.err"
    if (!$create.WaitForExit(600000)) { Stop-Process -Id $create.Id -Force; throw 'Model import timed out' }
    $create.Refresh()
    Write-Output "create_exit=$($create.ExitCode)"
    if ($create.ExitCode -ne 0) { Get-Content "$root\create.err" -Tail 10; throw 'Model import failed' }
    docker exec $server ollama show e2e-local
    $args = @('run', '--rm', '--init', '--pull', 'never', '--name', $runner,
      '--network', "container:$cid", '--read-only', '--memory', '1g', '--memory-swap', '1g', '--cpus', '1',
      '--pids-limit', '128', '--cap-drop', 'ALL', '--security-opt', 'no-new-privileges',
      '--mount', "type=bind,source=$root,target=/scratch",
      '--mount', "type=bind,source=$prior\package,target=/assets/sdk,readonly",
      '--mount', "type=bind,source=$prior\extension\dist\codeql,target=/assets/codeql,readonly",
      '--mount', "type=bind,source=$prior\selected.sarif,target=/assets/selected.sarif,readonly",
      '--workdir', '/scratch/sdk', '--entrypoint', '/opt/acttoolcache/node/24.19.0/x64/bin/node',
      $runnerImage, '/scratch/probe.cjs')
    $proc = Start-Process docker -PassThru -NoNewWindow -ArgumentList $args -RedirectStandardOutput "$root\probe.out" -RedirectStandardError "$root\probe.err"
    if (!$proc.WaitForExit(1230000)) { Stop-Process -Id $proc.Id -Force; throw 'SDK runner timed out' }
    $proc.Refresh()
    Write-Output "runner_exit=$($proc.ExitCode)"
    Get-Content "$root\probe.out"
    Get-Content "$root\probe.err"
    if ($proc.ExitCode -ne 0) { throw 'SDK runner exited unsuccessfully' }
} finally {
    docker stop --time 2 $runner 2>$null | Out-Null
    docker stop --time 2 $server 2>$null | Out-Null
    foreach ($path in @("$root\ollama", "$root\sdk")) {
        if (Test-Path -LiteralPath $path) { Remove-Item -LiteralPath $path -Recurse -Force }
    }
    Write-Output 'own containers stopped; own Ollama model copy and SDK runtime state removed'
}
