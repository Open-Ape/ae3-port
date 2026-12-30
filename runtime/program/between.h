#pragma once
// The game thread knows the owners. Only the list thread sees the prepared lists,
// and only the drawing thread touches private render targets.
#include "drawing_thread.h"
#include <memory>

namespace renderer { struct ListData; }

namespace ae3 {
class Jumps;

class Between {
public:
    Between(Jumps &jumps, DrawingThread &drawing, bool hidden);
    ~Between();
    Between(const Between &) = delete;
    Between &operator=(const Between &) = delete;

    void observe(bool on); // game thread
    bool observing() const;
    // Material-only lists can still suppress an original strip. Their
    // replay must consult this pass's near draw, just like a pose upload.
    static void include_figure(renderer::ListData &data);
    void next_field();
    void finish(DrawingThread::Show show, bool stop); // list thread

private:
    struct Parts;
    std::unique_ptr<Parts> parts_;
};

} // namespace ae3
