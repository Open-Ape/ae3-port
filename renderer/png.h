// Files in the format PNG. Any thread.
#pragma once

#include "display.h"

#include <string>

void write_png(const std::string& file, const renderer::Image& image); // not compressed
