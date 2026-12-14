#pragma once
#include <fstream>
#include <limits>
#include <string>
#include <unordered_map>

namespace startup_advice {
enum class Mode { None, Current, Fixed, Observed, Mixed, Caution, InputWait };

// Launchers read this metadata for startup notices and per-launch clock selection.
class Catalog {
    std::unordered_map<std::string, Mode> rows;
public:
    explicit Catalog(const char* path) {
        std::ifstream file(path,std::ios::binary);
        char line[80];
        while(file) {
            file.getline(line,sizeof(line));
            if(file.bad()){rows.clear();return;}
            if(file.fail()){
                if(file.eof())break;
                // One overlong row must not hide all subsequent identities.
                file.clear();
                file.ignore(std::numeric_limits<std::streamsize>::max(),'\n');
                if(file.bad()){rows.clear();return;}
                continue;
            }
            // gcount includes a consumed newline; retain embedded NULs so
            // malformed rows cannot become valid by accidental truncation.
            const auto n=size_t(file.gcount())-(file.eof()?0u:1u);
            std::string row(line,n);
            if(!row.empty()&&row.back()=='\r')row.pop_back();
            if (row.size()<66 || row[64]!=' ' || row.find_first_not_of("0123456789abcdef")!=64) continue;
            const auto mode=row.substr(65);
            static const std::unordered_map<std::string,Mode> modes{
                {"current",Mode::Current},{"date",Mode::Fixed},{"observed",Mode::Observed},
                {"input_wait",Mode::InputWait},{"mixed",Mode::Mixed},{"caution",Mode::Caution}
            };
            const auto match=modes.find(mode);
            if(match!=modes.end()){
                const auto result=rows.emplace(row.substr(0,64),match->second);
                if(!result.second&&result.first->second!=match->second)result.first->second=Mode::None;
            }
        }
    }
    Mode lookup(const std::string& identity) const {
        const auto at=rows.find(identity);
        return at==rows.end()?Mode::None:at->second;
    }
};
inline Mode packaged(const std::string& identity){
    static const Catalog catalog("romfs:/ui/startup-advice.txt");
    return catalog.lookup(identity);
}
}
