#pragma once
#include <cstddef>
#include <string>

namespace array_descriptor {
inline bool parse(const std::string& descriptor, char& kind,
                  std::size_t& width) {
    if (descriptor.size() < 2 || descriptor[0] != '[') return false;
    std::size_t dimensions = 0;
    while (dimensions < descriptor.size() && descriptor[dimensions] == '[') {
        ++dimensions;
    }
    if (dimensions > 255 || dimensions == descriptor.size()) return false;
    const char leaf = descriptor[dimensions];
    if (leaf == 'L') {
        if (descriptor.size() < dimensions + 3 || descriptor.back() != ';') {
            return false;
        }
        // A nonempty internal class name consists of nonempty slash-separated
        // names, with no descriptor punctuation, dots, or embedded NULs.
        bool segment_empty = true;
        for (std::size_t i = dimensions + 1; i + 1 < descriptor.size(); ++i) {
            const char c = descriptor[i];
            if (c == '.' || c == ';' || c == '[' || c == '\0') return false;
            if (c == '/') {
                if (segment_empty) return false;
                segment_empty = true;
            } else {
                segment_empty = false;
            }
        }
        if (segment_empty) return false;
    } else {
        if (dimensions + 1 != descriptor.size()) return false;
        switch (leaf) {
        case 'Z': case 'B': case 'C': case 'S':
        case 'I': case 'F': case 'J': case 'D': break;
        default: return false;
        }
    }

    kind = dimensions > 1 || leaf == 'L' ? 'R' : leaf;
    switch (kind) {
    case 'Z': case 'B': width = 1; break;
    case 'C': case 'S': width = 2; break;
    case 'I': case 'F': case 'R': width = 4; break;
    case 'J': case 'D': width = 8; break;
    default: return false;
    }
    return true;
}

} // namespace array_descriptor
