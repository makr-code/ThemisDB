#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace {
struct ModuleLoadMarker {
    ModuleLoadMarker() {
        if (const char* marker = std::getenv("THEMIS_TEST_MODULE_LOAD_MARKER")) {
            if (FILE* file = std::fopen(marker, "a")) {
                std::fputs("loaded\n", file);
                std::fclose(file);
            }
        }
    }
};

const ModuleLoadMarker module_load_marker;
} // namespace

#ifdef _WIN32
#  define THEMIS_TEST_EXPORT __declspec(dllexport)
#else
#  define THEMIS_TEST_EXPORT
#endif

extern "C" {
THEMIS_TEST_EXPORT const char* themis_module_version() { return "1.0.0"; }
THEMIS_TEST_EXPORT const char* themis_module_abi_version() { return "1.0"; }
THEMIS_TEST_EXPORT const char* themis_module_build_id() { return "focused-fixture"; }
THEMIS_TEST_EXPORT std::uint32_t themis_api_version_major() { return 1; }
THEMIS_TEST_EXPORT std::uint32_t themis_api_version_minor() { return 0; }
THEMIS_TEST_EXPORT std::uint32_t themis_api_version_patch() { return 0; }
}
