#include "blueprint/json/json.hpp"

#include <cstdio>

namespace bp::json {

const Value* Value::find(std::string_view key) const {
    const Object* object = as_object();
    if (object == nullptr) return nullptr;
    const auto it = object->find(key);
    return it != object->end() ? &it->second : nullptr;
}

std::string Value::string_or(std::string_view key, std::string_view fallback) const {
    const Value* member = find(key);
    if (member != nullptr) {
        if (const std::string* s = member->as_string()) return *s;
    }
    return std::string(fallback);
}

std::string escape(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 2);
    for (const char c : text) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n";  break;
            case '\r': out += "\\r";  break;
            case '\t': out += "\\t";  break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof buf, "\\u%04x", static_cast<unsigned>(c));
                    out += buf;
                } else {
                    out += c;
                }
        }
    }
    return out;
}

}  // namespace bp::json
