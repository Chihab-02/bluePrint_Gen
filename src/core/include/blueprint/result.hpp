#pragma once

#include <expected>
#include <string>

namespace bp {

struct Error {
    std::string message;
};

// Either a T or an Error. Every fallible operation returns this.
template <typename T>
using Result = std::expected<T, Error>;

inline std::unexpected<Error> fail(std::string message) {
    return std::unexpected<Error>(Error{std::move(message)});
}

}  // namespace bp
