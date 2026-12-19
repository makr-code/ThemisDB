#include "vector_legacy_tool.h"

#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

void usage(std::ostream& output) {
    output << "Offline legacy vector inventory, validation, and schema-v2 staging\n"
           << "  themis-vector-legacy-assessment assess --source DB --report inventory.json\n"
           << "  themis-vector-legacy-assessment validate-mapping --inventory inventory.json --mapping mapping.json\n"
           << "  themis-vector-legacy-assessment stage --source DB --inventory inventory.json --mapping mapping.json --plan plan.json --destination NEW_DB\n"
           << "\nStage creates only a new isolated destination. No records are adopted,\n"
           << "cut over, dual-read, rolled back, or activated for runtime serving.\n";
}

std::string requireValue(int& index, int argc, char** argv) {
    if (++index >= argc) {
        throw std::runtime_error(std::string("missing value for ") + argv[index - 1]);
    }
    return argv[index];
}

bool isHelp(const std::string& value) {
    return value == "--help" || value == "-h";
}

} // namespace

int main(int argc, char** argv) {
    try {
        if (argc < 2) {
            usage(std::cout);
            return 2;
        }
        if (argc == 2 && isHelp(argv[1])) {
            usage(std::cout);
            return 0;
        }

        const std::string command = argv[1];
        if (command != "assess" && command != "validate-mapping" &&
            command != "stage") {
            throw std::runtime_error("unknown command: " + command);
        }
        if (argc == 3 && isHelp(argv[2])) {
            usage(std::cout);
            return 0;
        }

        if (command == "assess") {
            std::filesystem::path source;
            std::filesystem::path report;
            for (int index = 2; index < argc; ++index) {
                const std::string option = argv[index];
                if (option == "--source") {
                    source = requireValue(index, argc, argv);
                } else if (option == "--report") {
                    report = requireValue(index, argc, argv);
                } else {
                    throw std::runtime_error("unknown option: " + option);
                }
            }
            if (source.empty() || report.empty()) {
                throw std::runtime_error("assess requires --source and --report");
            }
            themis::vector_migration::writeAssessment(source, report);
            std::cout << "Read-only inventory written; all vector records remain unresolved.\n";
        } else if (command == "validate-mapping") {
            std::filesystem::path inventory;
            std::filesystem::path mapping;
            for (int index = 2; index < argc; ++index) {
                const std::string option = argv[index];
                if (option == "--inventory") {
                    inventory = requireValue(index, argc, argv);
                } else if (option == "--mapping") {
                    mapping = requireValue(index, argc, argv);
                } else {
                    throw std::runtime_error("unknown option: " + option);
                }
            }
            if (inventory.empty() || mapping.empty()) {
                throw std::runtime_error(
                    "validate-mapping requires --inventory and --mapping");
            }
            (void)themis::vector_migration::validateMapping(inventory, mapping);
            std::cout << "Explicit legacy vector authority mapping is valid.\n";
        } else {
            themis::vector_migration::StageOptions options;
            for (int index = 2; index < argc; ++index) {
                const std::string option = argv[index];
                if (option == "--source") {
                    options.source_database = requireValue(index, argc, argv);
                } else if (option == "--inventory") {
                    options.inventory_file = requireValue(index, argc, argv);
                } else if (option == "--mapping") {
                    options.mapping_file = requireValue(index, argc, argv);
                } else if (option == "--plan") {
                    options.plan_file = requireValue(index, argc, argv);
                } else if (option == "--destination") {
                    options.destination_database = requireValue(index, argc, argv);
                } else {
                    throw std::runtime_error("unknown option: " + option);
                }
            }
            if (options.source_database.empty() || options.inventory_file.empty() ||
                options.mapping_file.empty() || options.plan_file.empty() ||
                options.destination_database.empty()) {
                throw std::runtime_error(
                    "stage requires --source, --inventory, --mapping, --plan, and --destination");
            }
            const auto result = themis::vector_migration::stage(options);
            std::cout << result.status.dump(2) << '\n';
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << '\n';
        usage(std::cerr);
        return 2;
    }
}
