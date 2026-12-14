#pragma once

#include <string_view>

namespace arraycopy_covariance {
// from/to are validated array descriptors of reference storage. The class
// predicate may consult linked metadata but must not load a class or run Java.
template<class LinkedAssignable>
bool proven(std::string_view from, std::string_view to, LinkedAssignable&& linked_assignable) {
    while (!from.empty() && !to.empty() && from.front() == '[' && to.front() == '[') {
        from.remove_prefix(1);
        to.remove_prefix(1);
    }
    if (from.empty() || to.empty()) return false;
    if (from == to) return true;
    if (from.front() == '[')
        return to == "Ljava/lang/Object;" || to == "Ljava/lang/Cloneable;" ||
               to == "Ljava/io/Serializable;";
    if (from.size() < 3 || to.size() < 3 || from.front() != 'L' || to.front() != 'L' ||
        from.back() != ';' || to.back() != ';') return false;
    return linked_assignable(from.substr(1, from.size() - 2), to.substr(1, to.size() - 2));
}
}
