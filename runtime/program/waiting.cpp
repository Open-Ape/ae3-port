#include "waiting.h"

#include <algorithm>
#include <chrono>
#include <mutex>

namespace ae3 {
namespace {

using Time = std::chrono::steady_clock;
std::mutex lock;
bool waits;
Time::time_point began;
std::string what_for;

} // namespace

Waiting::Waiting(const std::string &what)
{
    const std::lock_guard hold(lock);
    waits = true;
    began = Time::now();
    what_for = what;
}

Waiting::~Waiting()
{
    const std::lock_guard hold(lock);
    waits = false;
}

void Waiting::say(const std::string &what)
{
    const std::lock_guard hold(lock);
    what_for = what;
}

double Waiting::lasts()
{
    const std::lock_guard hold(lock);
    return waits ? std::max(1e-6, std::chrono::duration<double>(Time::now() - began).count()) : 0;
}

std::string Waiting::sentence()
{
    const std::lock_guard hold(lock);
    return waits ? what_for : std::string();
}

} // namespace ae3
