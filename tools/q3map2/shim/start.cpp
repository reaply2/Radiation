// Shows each line at once when another program reads the output. Without this it
// comes in blocks of a few kilobytes.
#include <cstdio>

static const int unbuffered = std::setvbuf(stdout, nullptr, _IONBF, 0);
