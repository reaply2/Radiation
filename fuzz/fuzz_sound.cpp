#include "ui/audio.h"

#include <cstddef>
#include <cstdint>
#include <string>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    static_cast<void>(spline::decode_sound(std::string(reinterpret_cast<const char*>(data), size)));
    return 0;
}
