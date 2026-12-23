// The list of game entities is a file people can edit, so it can be damaged.
#include "map/catalogue.h"

#include <cstddef>
#include <cstdint>
#include <string>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    static_cast<void>(spline::Catalogue::parse(std::string(reinterpret_cast<const char*>(data), size)));
    return 0;
}
