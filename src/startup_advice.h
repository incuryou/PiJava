#pragma once
#include <fstream>
#include <string>
#include <unordered_map>

namespace startup_advice {
enum class Mode { None, Current, Fixed, Observed, Mixed, Caution, InputWait };

// Launchers read this metadata for startup notices and per-launch clock selection.
class Catalog {
    std::unordered_map<std::string, Mode> rows;
public:
    explicit Catalog(const char* path) {
        std::ifstream file(path);
        char line[80];
        while (file.getline(line,sizeof(line))) {
            const std::string row(line);
            if (row.size()<66 || row[64]!=' ' || row.find_first_not_of("0123456789abcdef")!=64) continue;
            const auto mode=row.substr(65);
            static const std::unordered_map<std::string,Mode> modes{
                {"current",Mode::Current},{"date",Mode::Fixed},{"observed",Mode::Observed},
                {"input_wait",Mode::InputWait},{"mixed",Mode::Mixed},{"caution",Mode::Caution}
            };
            const auto match=modes.find(mode);
            if(match!=modes.end())rows.emplace(row.substr(0,64),match->second);
        }
    }
    Mode lookup(const std::string& identity) const {
        const auto at=rows.find(identity);
        return at==rows.end()?Mode::None:at->second;
    }
};
}
