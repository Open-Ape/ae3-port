#pragma once
// Names by physical position, before any layout chosen for the game.
#include <string_view>

namespace ae3 {

struct FaceButtons {
    std::string_view bottom, right, left, top;
    bool operator==(const FaceButtons&) const = default;
};

inline constexpr FaceButtons positions{"Bottom face", "Right face", "Left face", "Top face"};

constexpr FaceButtons face_buttons(std::string_view model)
{
    if (model == "switch2") return {"B", "A", "Y", "X"};
    if (model == "xbox") return {"A", "B", "X", "Y"};
    if (model.empty() || model == "dualsense" || model == "dualshock4") return {"Cross", "Circle", "Square", "Triangle"};
    return positions;
}

} // namespace ae3
