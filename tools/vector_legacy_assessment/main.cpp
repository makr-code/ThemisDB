#include "vector_legacy_tool.h"

#include <iostream>
#include <stdexcept>
#include <string>

namespace {

void usage(std::ostream& output) {
    output << "Read-only legacy vector inventory; no records are migrated or modified\n"
           << "  themis-vector-legacy-assessment assess --source DB --report inventory.json\n"
           << "  themis-vector-legacy-assessment validate-mapping --inventory inventory.json --mapping mapping.json\n"
           << "  themis-vector-legacy-assessment stage --source DB --inventory inventory.json --mapping mapping.json --destination staging-db\n";
}

std::string requireValue(int& index, int argc, char** argv) {
    if (++index >= argc) {
        throw std::runtime_error(std::string("missing value for ") + argv[index - 1]);
    }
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
        if (command == "assess") {
            std::filesystem::path source;
            std::filesystem::path report;
            for (int i = 2; i < argc; ++i) {
                const std::string option = argv[i];
                if (option == "--source") source = requireValue(i, argc, argv);
                else if (option == "--report") report = requireValue(i, argc, argv);
                else throw std::runtime_error("unknown option: " + option);
            }
            if (source.empty() || report.empty()) {
                throw std::runtime_error("assess requires --source and --report");
            }
            themis::vector_migration::writeAssessment(source, report);
            std::cout << "Read-only inventory written; all vector records remain unresolved.\n";
        } else if (command == "validate-mapping") {
            std::filesystem::path inventory;
            std::filesystem::path mapping;
            for (int i = 2; i < argc; ++i) {
                const std::string option = argv[i];
                if (option == "--inventory") inventory = requireValue(i, argc, argv);
                else if (option == "--mapping") mapping = requireValue(i, argc, argv);
                else throw std::runtime_error("unknown option: " + option);
            }
            if (inventory.empty() || mapping.empty()) {
                throw std::runtime_error(
                    "validate-mapping requires --inventory and --mapping");
            }
            (void)themis::vector_migration::validateMapping(inventory, mapping);
            std::cout << "Legacy vector mapping is structurally valid.\n";
        } else if (command == "stage") {
            std::filesystem::path source;
            std::filesystem::path inventory;
            std::filesystem::path mapping;
            std::filesystem::path destination;
            for (int i = 2; i < argc; ++i) {
                const std::string option = argv[i];
                if (option == "--source") source = requireValue(i, argc, argv);
                else if (option == "--inventory") inventory = requireValue(i, argc, argv);
                else if (option == "--mapping") mapping = requireValue(i, argc, argv);
                else if (option == "--destination") destination = requireValue(i, argc, argv);
                else throw std::runtime_error("unknown option: " + option);
            }
            if (source.empty() || inventory.empty() ||
                mapping.empty() || destination.empty()) {
                throw std::runtime_error(
                    "stage requires --source, --inventory, --mapping and --destination");
            }
            themis::vector_migration::stageMapping(
                source, inventory, mapping, destination);
            std::cout << "Validated legacy records staged; no cutover performed.\n";
        } else {
            throw std::runtime_error("unknown command");
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << '\n';
        usage(std::cerr);
        return 2;
    }
}
