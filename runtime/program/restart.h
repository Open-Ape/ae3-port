#pragma once
#include <filesystem>
#include <memory>

namespace ae3 {

// Called after play() has given back the game, the screen, sound, controllers, disc and memory cards.
bool started_again();
int start_again(std::shared_ptr<void> window, std::filesystem::path &log);

} // namespace ae3
