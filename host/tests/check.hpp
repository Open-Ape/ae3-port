#pragma once

#include <stdexcept>

// Keep checks enabled in Release.
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while (false)
