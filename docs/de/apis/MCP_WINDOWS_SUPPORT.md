---
Author: "ThemisDB Team"
Created: "2025-12-20"
Last Updated: "2026-11-24"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

# MCP Windows-Unterstuetzung

Exact model backend not verifiable from final document text alone.

> **Kategorie:** Core API  
> **Seit Version:** 1.3.0  
> **Status:** Eingeschränkt; native MCP-Transporte sind nicht produktionsreif
> **Aktualisiert:** 24. November 2026

---

## Inhaltsverzeichnis

- [Ueberblick](#ueberblick)
- [Plattform-Unterstuetzung](#plattform-unterstuetzung)
- [Erste Schritte](#erste-schritte)
- [Windows-Implementierung](#windows-implementierung)
- [Best Practices](#best-practices)
- [Troubleshooting](#troubleshooting)
- [Siehe auch](#siehe-auch)

---

## Ueberblick

Der native MCP-Server ist nicht produktionsreif oder in den Serverstart eingebunden. Für Windows-Byte-Stream-Pipes gilt der begrenzte Vertrag in `src/server/API.md`; Konsole, Dateien und POSIX sind von diesem Block nicht abgedeckt.

## Platform Support

| Platform | Support | Implementation | Status |
|----------|---------|----------------|--------|
| **Windows** | Eingeschränkt | Win32 API und Asio-Timer für Pipes | Nicht produktionsreif |
| **Linux** | Eingeschränkt | POSIX (select() on STDIN_FILENO) | Nicht produktionsreif |
| **macOS** | Eingeschränkt | POSIX (select() on STDIN_FILENO) | Nicht produktionsreif |
| **Other** | ⚠️ Limited | Compile-time warning | Not Tested |

## Windows Implementation Details

### Architecture

The Windows stdio transport uses the following Win32 APIs:

```cpp
// Get stdin handle
HANDLE h_stdin = GetStdHandle(STD_INPUT_HANDLE);

// Check for available data (non-blocking)
DWORD bytes_available = 0;
PeekNamedPipe(h_stdin, NULL, 0, NULL, &bytes_available, NULL);

// Read data when available
DWORD bytes_read = 0;
ReadFile(h_stdin, buffer, buffer_size, &bytes_read, NULL);
```

### Key Features

- **Pipe polling**: Uses `PeekNamedPipe()` and a bounded read; this requires an exclusive reader
- **Async Pipe Input**: Uses Boost.Asio callbacks and a timer to poll pipe input
- **Console and File Input**: Uses a separate blocking fallback without the pipe guarantees
- **JSON Message Parsing**: Line-buffered input with incremental JSON parsing
- **Shutdown Limitation**: EOF invalidates the pipe generation, but blocked stdout can prevent stop and restart

### Polling Strategy

For byte-stream pipes the Windows implementation uses:

1. **PeekNamedPipe()** - Check if data is available (works for pipe handles)
2. **Bounded ReadFile()** - Read at most 4096 available bytes per callback
3. **Asio timer** - Retry after 10ms when idle without occupying an I/O thread
4. **EOF Detection** - Stop the active generation on stdin closure

Console/file fallback remains blocking. The stdin handle must be a synchronous
byte-stream pipe, is borrowed and must stay valid and exclusive to the
transport until stop or EOF. Output uses a bounded process-wide broker:
frames are limited to 16 MiB, queued bytes to 64 MiB, and stop waits up to
250 ms for an active write cancellation attempt. Stale queued generations are
discarded per transport. Frame/queue overflow or an active write permanently
poisons broker output; cancellation is not guaranteed to finish within the
wait limit and cannot isolate unrelated stdout writers. `send()` confirms
queue acceptance, not delivery; a later asynchronous write failure is reported
through the Windows debugger channel and fails subsequent sends. See
`src/server/API.md` for the full contract.

## Building on Windows

The examples below are historical and do not establish native MCP startup wiring.

### Prerequisites

- Visual Studio 2019 or later (MSVC compiler)
- CMake 3.15+
- Windows 10 or later
- Boost (included or system-installed)

### Build Commands

```powershell
# Configure with MCP enabled
cmake -B build -S . `
  -DTHEMIS_ENABLE_MCP=ON `
  -DCMAKE_BUILD_TYPE=Release `
  -G "Visual Studio 16 2019"

# Build
cmake --build build --config Release

# Test
cd build\Release
.\themis_server.exe --mcp-stdio
```

### Visual Studio Setup

```xml
<!-- Include in your .vcxproj or via CMake -->
<PreprocessorDefinitions>
  THEMIS_ENABLE_MCP;
  _WIN32_WINNT=0x0601;  <!-- Windows 7+ -->
  WIN32_LEAN_AND_MEAN;
  %(PreprocessorDefinitions)
</PreprocessorDefinitions>
```

## Usage on Windows

### Claude Desktop Configuration

Create or edit `%APPDATA%\Claude\claude_desktop_config.json`:

```json
{
  "mcpServers": {
    "themisdb": {
      "command": "C:\\path\\to\\themis_server.exe",
      "args": ["--mcp-stdio"]
    }
  }
}
```

### PowerShell Testing

```powershell
# Start server
$process = Start-Process -FilePath ".\themis_server.exe" `
  -ArgumentList "--mcp-stdio" `
  -NoNewWindow -PassThru `
  -RedirectStandardInput "input.json" `
  -RedirectStandardOutput "output.json"

# Send initialize request
@"
{"jsonrpc":"2.0","method":"initialize","params":{"protocolVersion":"2024-11-05","clientInfo":{"name":"test","version":"1.0"}},"id":1}
"@ | Out-File -FilePath "input.json" -Encoding utf8

# Wait and read response
Start-Sleep -Seconds 1
Get-Content "output.json"

# Cleanup
Stop-Process -Id $process.Id
```

### Command Prompt Testing

```cmd
REM Start server with piped I/O
echo {"jsonrpc":"2.0","method":"initialize","params":{"protocolVersion":"2024-11-05"},"id":1} | themis_server.exe --mcp-stdio
```

## Platform-Specific Considerations

### Windows Console vs Pipes

The Windows implementation automatically detects the input type:

| Input Type | Detection | Behavior |
|------------|-----------|----------|
| **Console (cmd.exe)** | Non-pipe handle | Blocking fallback |
| **Pipe** | `GetFileType()` | Bounded polling with exclusive reader |
| **Redirected File** | Non-pipe handle | Blocking fallback |

### Line Endings

Windows uses CRLF (`\r\n`) but the implementation handles both:
- Reads until `\n` regardless of `\r` presence
- Outputs with `\n` only (standard JSON-RPC)
- Compatible with both Windows and Unix-style line endings

### Unicode Support

Pipe messages are expected to contain UTF-8 JSON. Console encoding is not
established by this transport.

## Performance Characteristics

### Windows Performance

Measurements for the current implementation are not established.

### Comparison to POSIX

No current comparative measurements are available.

## Troubleshooting

### "Failed to get stdin handle"

**Cause**: Server not run with proper stdin redirection

**Solution**: Ensure stdin is available:
```powershell
# Good: stdin from pipe
echo '{"id":1}' | .\themis_server.exe --mcp-stdio

# Good: stdin from file
.\themis_server.exe --mcp-stdio < input.json

# Bad: stdin is terminal but not attached
Start-Process themis_server.exe -WindowStyle Hidden  # No stdin!
```

### PeekNamedPipe Errors

**Cause**: A pipe handle failed or is no longer readable. Pipe errors stop the
active transport. Non-pipe handles use the separate blocking fallback.
```powershell
$env:SPDLOG_LEVEL="debug"
.\themis_server.exe --mcp-stdio
```

### Claude Desktop Connection Issues

**Cause**: Path or configuration errors

**Solution**:
1. Use absolute paths in `claude_desktop_config.json`
2. Escape backslashes: `"C:\\path\\to\\file"`
3. Check permissions: Ensure exe is not blocked
4. View Claude logs: `%APPDATA%\Claude\logs`

### High CPU Usage

The non-pipe fallback is blocking and has not been performance-validated.
For pipe input, profile the application and its handlers before attributing
CPU consumption to polling.

## API Differences

### Conditional Compilation

The codebase uses preprocessor directives for platform selection:

```cpp
#if defined(_WIN32)
    // Windows-specific code
    HANDLE h_stdin = GetStdHandle(STD_INPUT_HANDLE);
    PeekNamedPipe(h_stdin, ...);
#elif defined(__unix__) || defined(__APPLE__)
    // POSIX-specific code
    select(STDIN_FILENO + 1, &readfds, ...);
#else
    #warning "Platform not supported for stdio transport"
#endif
```

### Runtime Detection

The transport selects the pipe path from the stdin handle type at start.

## Security Considerations

### Windows-Specific

1. **UAC**: No elevation required for normal operation
2. **AppContainer**: Compatible with sandboxed Claude Desktop
3. **Code Signing**: Recommended for distribution to avoid SmartScreen warnings
4. **Antivirus**: May flag stdin/stdout manipulation; whitelist if needed

### General Security

- The Windows pipe path limits each input line to 1 MiB.
- Authentication, isolation and protocol interoperability require further work.

## Testing on Windows

### Unit Tests

```powershell
# Build with tests
cmake -B build -S . -DTHEMIS_ENABLE_MCP=ON -DTHEMIS_BUILD_TESTS=ON
cmake --build build --config Release

# Run MCP tests
cd build\Release
.\themis_tests.exe --gtest_filter="MCPServerTest.*"
```

### Integration Tests

```powershell
# Test stdio transport
$testInput = @"
{"jsonrpc":"2.0","method":"initialize","params":{"protocolVersion":"2024-11-05"},"id":1}
{"jsonrpc":"2.0","method":"tools/list","id":2}
"@

$testInput | .\themis_server.exe --mcp-stdio | Out-File results.json
Get-Content results.json
```

### Stress Test

```powershell
# Send 1000 requests
1..1000 | ForEach-Object {
    @"
{"jsonrpc":"2.0","method":"tools/call","params":{"name":"get_entity","arguments":{"key":"test:$_"}},"id":$_}
"@
} | .\themis_server.exe --mcp-stdio
```

## Future Enhancements

### Planned Features

- [ ] **I/O Completion Ports**: Use IOCP for true async I/O on Windows
- [ ] **Named Pipes**: Support for IPC via `\\.\pipe\themisdb`
- [ ] **UTF-16 Console**: Native wide character support
- [ ] **Performance Monitoring**: ETW (Event Tracing for Windows) integration
- [ ] **Windows Service**: Run as background service

### Community Contributions

Windows-specific improvements are welcome! Areas of interest:

1. Async I/O with IOCP (eliminates polling)
2. Better console detection and handling
3. Windows Service wrapper
4. MSI installer for distribution
5. PowerShell module for scripting

## References

### Windows APIs

- [GetStdHandle](https://docs.microsoft.com/en-us/windows/console/getstdhandle)
- [ReadFile](https://docs.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-readfile)
- [PeekNamedPipe](https://docs.microsoft.com/en-us/windows/win32/api/namedpipeapi/nf-namedpipeapi-peeknamedpipe)

### POSIX APIs

- [select(2)](https://man7.org/linux/man-pages/man2/select.2.html)
- [read(2)](https://man7.org/linux/man-pages/man2/read.2.html)

### MCP Protocol

- [Model Context Protocol Specification](https://spec.modelcontextprotocol.io/)
- [Claude Desktop Configuration](https://docs.anthropic.com/claude/docs/desktop-app)

## Changelog

### Current implementation
- Windows byte-stream stdin pipes use bounded timer-driven polls.
- Console/file and POSIX input are outside that contract and remain blocking.

### Future Versions
- v1.1.0: I/O Completion Ports for Windows
- v1.2.0: Named pipes support
- v1.3.0: Windows Service integration

---

**Platform Support Summary**: Native MCP is not production-ready or wired into server startup.
