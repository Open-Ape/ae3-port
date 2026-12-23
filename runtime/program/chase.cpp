#include "chase.h"

#include <cmath>
#include <numbers>

namespace ae3 {

Pad Chase::next()
{
    constexpr int forwards = 16, sidewards = 12; // fields of learning
    const float x = *at<const float>(own_), z = *at<const float>(own_ + 8);
    const float dx = x - x_, dz = z - z_, step = std::hypot(dx, dz);
    if (fields_ && pushed_ && step > 0.03f && step < 2) {
        const float heading = std::atan2(dx, dz);
        if (fields_ == forwards + sidewards) // now it goes to the right for some time
            turn_ = std::sin(heading - std::atan2(ahead_x_, ahead_z_)) < 0 ? -1.0f : 1.0f;
        if (fields_ <= forwards || fields_ > forwards + sidewards) {
            const float camera = heading - turn_ * stick_, weight = fields_ <= forwards ? 1.0f : 0.25f;
            ahead_x_ += (std::sin(camera) - ahead_x_) * weight;
            ahead_z_ += (std::cos(camera) - ahead_z_) * weight;
        }
    }
    x_ = x, z_ = z;
    const float to_x = *at<const float>(other_) - x, to_z = *at<const float>(other_ + 8) - z;
    if (fields_ < forwards)
        stick_ = 0;
    else if (fields_ < forwards + sidewards)
        stick_ = std::numbers::pi_v<float> / 2;
    else
        stick_ = turn_ * (std::atan2(to_x, to_z) - std::atan2(ahead_x_, ahead_z_));
    fields_++;
    Pad pad;
    pad.connected = true;
    pad.sticks[2] = static_cast<std::uint8_t>(128 + 127 * std::sin(stick_));
    pad.sticks[3] = static_cast<std::uint8_t>(128 - 127 * std::cos(stick_));
    pushed_ = true;
    if (++since_press_ > 30 && fields_ > forwards + sidewards && std::hypot(to_x, to_z) < near_)
        since_press_ = 0;
    if (since_press_ < 8 && button_)
        pad.buttons = button_;
    else if (since_press_ < 8) // the right stick swings the net
        pad.sticks[0] = pad.sticks[2], pad.sticks[1] = pad.sticks[3];
    return pad;
}

} // namespace ae3
