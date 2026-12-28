#pragma once
// Connections to the player's devices, or to a script in a hidden test. None of these presses enter the recording.
#include "menu.h"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>

namespace ae3 {

// Reads the whole script before the game starts. Each line gives a field and the presses for that one pause. A controller press is pad:cross and so on.
std::function<Menu::Input()> menu_script(const std::filesystem::path& file);

// Keeps what the menu has changed for the next start. A thread of its own writes, because the disk or a program that looks for viruses can take its time.
class MenuFile {
public:
    explicit MenuFile(std::filesystem::path file) : file_(std::move(file)) {} // empty: nothing is kept
    ~MenuFile(); // the last changes are still written
    void save(const platform::Settings& before, const platform::Settings& now); // game thread
    bool failed() { return failed_.exchange(false); } // since the last question. The next save tries it once more
    bool written(); // waits up to a second until everything has been tried once. Whether all of it is in the file

private:
    void write();
    const std::filesystem::path file_;
    std::mutex lock_; // for the next six
    std::condition_variable wake_, rests_;
    // What is not in the file yet, each time before and after the menu. They stay apart, because what has changed between two of them is not for the file:
    // the size of a window that the player has dragged, for example.
    std::deque<std::pair<platform::Settings, platform::Settings>> changes_;
    bool asked_ = false, ends_ = false, writes_ = false;
    std::atomic<bool> failed_ = false;
    std::thread thread_;
};

} // namespace ae3
