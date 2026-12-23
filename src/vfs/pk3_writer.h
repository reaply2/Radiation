#pragma once
// Builds a pk3 in memory. Tests use it now and packaging will use it later.
#include "core/result.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace spline {

class Pk3Writer {
public:
    // Stores the data without compression when that is smaller.
    Status add(std::string_view name, std::string_view contents);
    // Returns the finished archive. The writer is empty afterwards.
    std::string finish();

private:
    std::string data_;
    std::string directory_;
    std::uint16_t count_ = 0;
};

} // namespace spline
