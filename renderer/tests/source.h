// Where the viewer gets its fields from: a recorded picture, a film, or something made up by a test.
#pragma once

#include "display.h"
#include "memory.h"
#include "state.h"

#include <cstddef>
#include <optional>

class Source {
public:
    virtual ~Source() = default;
    // Goes back to before the first field and sets all of the GS's memory to what it was then.
    virtual void start(renderer::Memory& memory) = 0;
    // Runs the lists of the next field, and says what the television shows then. Nothing: that was the end.
    [[nodiscard]] virtual std::optional<renderer::Display> next(renderer::Backend& backend) = 0;
    // The smallest step there is, for the arrow keys. A source with fields of several lists can stop between them.
    [[nodiscard]] virtual std::optional<renderer::Display> step(renderer::Backend& backend) { return next(backend); }
    // How many steps lead from the start to the present picture.
    [[nodiscard]] virtual std::size_t position() const = 0;
};
