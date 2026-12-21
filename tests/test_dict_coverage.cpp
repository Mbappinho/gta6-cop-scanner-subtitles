#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "dictionary.h"
#include "text_sanitizer.h"

int main(int argc, char** argv) {
    const std::filesystem::path dict_path =
        argc > 1 ? argv[1] : "assets/cop-scanner-fr.json";
    const std::filesystem::path samples_path =
        argc > 2 ? argv[2] : "build/i18n/coverage_samples.txt";

    copsub::ScannerDictionary dict;
    std::string err;
    if (!dict.load_from_file(dict_path, &err)) {
        std::cerr << "[FAIL] Could not load dictionary " << dict_path << ": " << err << "\n";
        return 1;
    }

    std::cout << "Loaded dictionary: voices=" << dict.voice_count()
              << " exact=" << dict.exact_count()
              << " templates=" << dict.template_count()
              << " slot_groups=" << dict.slot_group_count() << "\n";

    std::ifstream in(samples_path, std::ios::binary);
    if (!in) {
        std::cerr << "[SKIP] No samples file at " << samples_path << "\n";
        return 0;
    }

    const bool print_mode = (argc > 3 && std::string(argv[3]) == "--print");
    size_t total = 0;
    size_t matched = 0;
    std::vector<std::string> missed;
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        ++total;
        const auto fr = dict.translate_english(line);
        if (fr.has_value()) {
            const std::string san = copsub::sanitize_subtitle_utf8(*fr);
            if (!san.empty() && san.size() <= 510) {
                ++matched;
                if (print_mode) {
                    std::cout << "  EN: " << line << "\n  FR: " << san << "\n\n";
                }
            } else {
                missed.push_back("INVALID_SAN: " + line);
            }
        } else {
            missed.push_back(line);
        }
    }

    std::cout << "Coverage: " << matched << "/" << total << " matched\n";
    if (!missed.empty()) {
        std::cerr << "[FAIL] Unmatched samples (" << missed.size() << "):\n";
        for (size_t i = 0; i < missed.size() && i < 20; ++i) {
            std::cerr << "  - " << missed[i] << "\n";
        }
        return 1;
    }
    return 0;
}
