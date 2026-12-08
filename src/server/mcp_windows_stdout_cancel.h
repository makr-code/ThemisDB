#pragma once

#ifdef _WIN32
#include <windows.h>

namespace themis::server::detail {

// Cancellation is dispatched by the broker's process-lifetime cancellation
// worker. This wait never executes CancelSynchronousIo on the stopping thread.
inline DWORD waitForStdoutCompletion(HANDLE completion, DWORD timeout_ms) {
    return WaitForSingleObject(completion, timeout_ms);
}

}
#endif
