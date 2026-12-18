#pragma once

#include <cstddef>
#include <map>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "blueprint/result.hpp"

namespace bp::json {

class Value;
using Array  = std::vector<Value>;
using Object = std::map<std::string, Value, std::less<>>;

// A JSON value: null, bool, number, string, array or object.
class Value {
public:
    using Storage = std::variant<std::nullptr_t, bool, double, std::string, Array, Object>;

    Value() : data_(nullptr) {}
    Value(std::nullptr_t) : data_(nullptr) {}
    Value(bool b) : data_(b) {}
    Value(double d) : data_(d) {}
    Value(std::string s) : data_(std::move(s)) {}
    Value(Array a) : data_(std::move(a)) {}
    Value(Object o) : data_(std::move(o)) {}

    bool is_null()   const { return std::holds_alternative<std::nullptr_t>(data_); }
    bool is_bool()   const { return std::holds_alternative<bool>(data_); }
    bool is_number() const { return std::holds_alternative<double>(data_); }
    bool is_string() const { return std::holds_alternative<std::string>(data_); }
    bool is_array()  const { return std::holds_alternative<Array>(data_); }
    bool is_object() const { return std::holds_alternative<Object>(data_); }

    // Typed access: nullptr if the value holds a different type.
    const bool*        as_bool()   const { return std::get_if<bool>(&data_); }
    const double*      as_number() const { return std::get_if<double>(&data_); }
    const std::string* as_string() const { return std::get_if<std::string>(&data_); }
    const Array*       as_array()  const { return std::get_if<Array>(&data_); }
    const Object*      as_object() const { return std::get_if<Object>(&data_); }

    // Object member lookup: nullptr if not an object or key missing.
    const Value* find(std::string_view key) const;

    // String member or fallback, for flat lookups like part["Manufacturer"].
    std::string string_or(std::string_view key, std::string_view fallback = {}) const;

    const Storage& storage() const { return data_; }

private:
    Storage data_;
};

// Parses a complete JSON document (RFC 8259). Trailing non-whitespace is an error.
Result<Value> parse(std::string_view text);

// Escapes text for use inside a JSON string literal (without the quotes), so
// untrusted input cannot change the structure of a request body.
std::string escape(std::string_view text);

}  // namespace bp::json
