// The European picture keeps its 512 lines and its own graphics memory layout. A few clocks
// in the game use the television system or language as a proxy for the field rate.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>

namespace ae3 {

struct EuropeanTime {
    static constexpr float rate = 59.94f; // the same constants as game_setVersion on the other two discs
    static constexpr float step = static_cast<float>(1.0 / 59.94); // 3C88AB85, as it lies in the other two programs; 1.0f / rate would be one last bit longer

    static constexpr double sequence_scale = 1001.0 / 1000.0;

    // At 60000/1001 Hz, 1200 fields take exactly 1001 PAL fields. The stream itself counts
    // 59.94 Hz units. Only the decoder, which expects two fields per 25 Hz picture, needs this.
    static constexpr std::uint64_t movie_field(std::uint64_t elapsed) { return elapsed * 1001 / 1200; }

    // total_play_time in an existing European save is a count at 50 Hz. Carry the fraction
    // across rooms. Only frames that playTime_countFrame actually counts enter this clock.
    bool count_saved_field()
    {
        fraction += 1001;
        if (fraction < 1200)
            return false;
        fraction -= 1200;
        return true;
    }

private:
    unsigned fraction = 0;
};

class Jumps;
class Places;
struct GameCall;

namespace frame_rate {
// Layout of the game's ScreenOptions, on all three discs. Only change the installed copy.
struct PictureOptions {
    std::uint8_t always_waits;
    std::uint32_t fields_per_picture;
    std::uint8_t may_drop, blends;
    std::uint32_t field;

    // True for a film whose pictures hold two moments, when its pictures no longer begin on a fixed field.
    bool keep_every_picture(bool european)
    {
        may_drop = 0;
        if (european && always_waits && fields_per_picture == 2 && field == 1) {
            // MpegDemoScene_begin requests odd fields. At 60 Hz a 25 Hz picture can fall on either field.
            fields_per_picture = 1;
            field = 0;
            return true;
        }
        return false;
    }
};
static_assert(sizeof(PictureOptions) == 16 && offsetof(PictureOptions, may_drop) == 8 && offsetof(PictureOptions, field) == 12);

void install(const Places &places, Jumps &table, bool pal);
bool handle(GameCall &call); // also when --watch replaces the usual entry point
void stop(); // take the watches out before dumping memory

// Such a film shows its even lines first and its odd ones a fiftieth of a second later. Which of them belong to the picture that the television shows now?
// Nothing where every picture begins on the right field: there the number of the field says it.
std::optional<bool> second_half_of_film(bool next); // next: in the picture that follows, for those that are drawn between the two
} // namespace frame_rate

} // namespace ae3
