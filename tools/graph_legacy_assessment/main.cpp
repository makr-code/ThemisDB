#include "legacy_graph_tool.h"

#include <charconv>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

void usage(std::ostream& output) {
    output << "Offline legacy graph assessment and staging tool (never activates runtime data)\n"
           << "  themis-graph-legacy assess --source DB --report inventory.json\n"
           << "  themis-graph-legacy stage --source DB --inventory inventory.json\n"
           << "      --mapping reviewed-mapping.json --destination STAGING_DB [--max-records N]\n";
}

std::string requireValue(int& index, int argc, char** argv) {
    if (++index >= argc) throw std::runtime_error(std::string("missing value for ") + argv[index - 1]);
    return argv[index];
}

} // namespace

int main(int argc, char** argv) {
    try {
        if (argc < 2 || std::string(argv[1]) == "--help") {
            usage(std::cout);
            return argc < 2 ? 2 : 0;
        }
        const std::string command = argv[1];
        std::filesystem::path source;
        std::filesystem::path report;
        std::filesystem::path inventory;
        std::filesystem::path mapping;
        std::filesystem::path destination;
        std::size_t maxRecords = 0;
        for (int i = 2; i < argc; ++i) {
            const std::string option = argv[i];
            if (option == "--source") source = requireValue(i, argc, argv);
            else if (option == "--report") report = requireValue(i, argc, argv);
            else if (option == "--inventory") inventory = requireValue(i, argc, argv);
            else if (option == "--mapping") mapping = requireValue(i, argc, argv);
            else if (option == "--destination") destination = requireValue(i, argc, argv);
            else if (option == "--max-records") {
                const auto value = requireValue(i, argc, argv);
                std::size_t parsed = 0;
                const auto [end, error] = std::from_chars(
                    value.data(), value.data() + value.size(), parsed);
                if (error != std::errc{} || end != value.data() + value.size() || parsed == 0) {
                    throw std::runtime_error("--max-records must be a positive integer");
                }
                maxRecords = parsed;
            } else {
                throw std::runtime_error("unknown option: " + option);
            }
        }

        if (command == "assess") {
            if (source.empty() || report.empty() || !inventory.empty() ||
                !mapping.empty() || !destination.empty() || maxRecords != 0) {
                throw std::runtime_error("assess requires only --source and --report");
            }
            themis::graph_migration::writeAssessment(source, report);
            std::cout << "Read-only assessment written. All graph candidates remain unresolved by default.\n";
            return 0;
        }
        if (command == "stage") {
            if (source.empty() || inventory.empty() || mapping.empty() ||
                destination.empty() || !report.empty()) {
                throw std::runtime_error("stage requires --source, --inventory, --mapping, and --destination");
            }
            const auto result = themis::graph_migration::stage(
                {source, inventory, mapping, destination, maxRecords});
            std::cout << result.status.dump(2) << "\n";
            return result.complete ? 0 : 3;
        }
        throw std::runtime_error("command must be assess or stage");
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << "\n";
        usage(std::cerr);
        return 2;
    }
}
