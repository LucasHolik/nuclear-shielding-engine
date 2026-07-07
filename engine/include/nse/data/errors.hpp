#pragma once

// Error taxonomy of the data layer. Three failure classes, three types:
//   IoError     — the operating system failed us (open/stat/map/read).
//   FormatError — the bytes are not a valid NSDB file (docs/data_format.md).
//   RangeError  — a lookup outside table coverage; the format forbids
//                 extrapolation (docs/data_format.md section 2.1).
// All are std::runtime_error subclasses so callers may catch coarsely.

#include <stdexcept>
#include <string>

namespace nse::data {

class IoError : public std::runtime_error {
public:
    explicit IoError(const std::string& what) : std::runtime_error(what) {}
};

class FormatError : public std::runtime_error {
public:
    explicit FormatError(const std::string& what) : std::runtime_error(what) {}
};

class RangeError : public std::runtime_error {
public:
    explicit RangeError(const std::string& what) : std::runtime_error(what) {}
};

}  // namespace nse::data
