#pragma once
// Error handling without exceptions for expected failures (bad files, full
// disks). An Error says what went wrong, where, and what to do next.
#include <cassert>
#include <string>
#include <utility>
#include <variant>

namespace spline {

enum class ErrorCode {
    invalid_argument,
    not_found,
    already_exists,
    access_denied,
    io,
    too_large,
    corrupt,
    unsupported,
    conflict,
    cancelled,
    internal,
};

const char* to_string(ErrorCode code);

struct Error {
    ErrorCode code = ErrorCode::internal;
    std::string message;
    std::string where; // file, "file:line", or object. May be empty.
    std::string hint;  // what the user can do next. May be empty.

    std::string text() const;
};

template <class T>
class [[nodiscard]] Result {
public:
    Result(T value) : data_(std::in_place_index<0>, std::move(value)) {}
    Result(Error error) : data_(std::in_place_index<1>, std::move(error)) {}

    explicit operator bool() const { return data_.index() == 0; }
    T& operator*() & { assert(*this); return *std::get_if<0>(&data_); }
    const T& operator*() const& { assert(*this); return *std::get_if<0>(&data_); }
    T&& operator*() && { assert(*this); return std::move(*std::get_if<0>(&data_)); }
    T* operator->() { assert(*this); return std::get_if<0>(&data_); }
    const T* operator->() const { assert(*this); return std::get_if<0>(&data_); }
    const Error& error() const { assert(!*this); return *std::get_if<1>(&data_); }

private:
    std::variant<T, Error> data_;
};

template <>
class [[nodiscard]] Result<void> {
public:
    Result() = default;
    Result(Error error) : error_(std::move(error)), failed_(true) {}

    explicit operator bool() const { return !failed_; }
    const Error& error() const { assert(failed_); return error_; }

private:
    Error error_;
    bool failed_ = false;
};

using Status = Result<void>;

} // namespace spline
