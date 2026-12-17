#include "blueprint/json/json.hpp"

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

}  // namespace bp::json
