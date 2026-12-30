#pragma once
// How far the graphics card is behind, how long it needs, and how fine a picture it can draw in that time. A card is slower than the game's own calculations
// on many PCs. Without a limit its work would pile up, until Windows takes the card away from the program and starts its driver anew.
#include <cstdint>
#include <memory>

struct ID3D11Device;

namespace ae3 {

struct DrawnField {
    double seconds = -1; // that the card has worked for it; less than 0 if it does not say
    unsigned scale = 0;  // with which it was drawn. 0: this is none, the card has not answered yet
    unsigned draws = 0;  // how many draws the game has asked for
    bool late = false;   // the game was a whole field behind, for whatever reason: the player sees a picture twice, or does not see this one
    bool seen = true;    // the window was not minimized
};

// Measures the card with its own clock, and keeps the program from getting ahead of it. All of it on the thread that draws.
class CardLoad {
public:
    static constexpr std::size_t most_on_their_way = 3; // fields whose work the card has not finished

    CardLoad();
    ~CardLoad();
    // Around each piece of work that is handed over at once: between two of them the card may have nothing to do, and that does not count.
    void work_begins(ID3D11Device *device);
    void work_ends();
    // The program has nothing more to do for the moment. The card gets everything that its driver still keeps, with the end of the last piece: else the card would wait
    // as well, and its clock would count that.
    void no_more_work();
    // Behind the last piece of a field, with everything but the seconds. Waits until not more than most_on_their_way fields are left. Throws renderer::DeviceLost
    // if the card is gone. What comes back is the last field that is finished, an earlier one, with its seconds.
    DrawnField field_ends(ID3D11Device *device, const DrawnField &field = {});
    void forget(); // before the device goes

private:
    struct Parts;
    std::unique_ptr<Parts> parts_;
};

// How fine the picture may be, in times the resolution of the game, so that the card needs less than 12 ms for it: 16.7 are there, and other programs want some as
// well. A European game has 20 ms for a field, and every time here is longer by as much. It is told about each field, twice. Knows neither card nor clock.
class Fineness {
public:
    static constexpr unsigned finest = 8;
    explicit Fineness(double field = 1001.0 / 60000); // seconds that a field lasts

    // An integrated card begins with the resolution of the game. When it has shown for some time that it can do more, the picture becomes as fine as that allows.
    // This takes as long as some fields, so it happens in one step, and while the game draws nothing. Such a card shares its memory, and in a laptop its power, with
    // the processor, and some drivers hold a finished picture back for a while. The card's own time knows nothing of that. So there it also counts whether pictures are
    // late: all have to be in time before it gets finer, and if they are not afterwards, it gets coarser. Another program can be the reason, so it may try again after
    // some minutes.
    void new_card(bool is_weak);
    // Reserve time for the extra pictures, which reuse work from the first.
    void pictures(unsigned count) { part_ = count >= 4 ? 0.35 : count == 3 ? 0.45 : count == 2 ? 0.62 : 1; }
    void done(const DrawnField &field); // the card has finished it
    void ends(unsigned draws, unsigned wanted, bool seen = true); // the game has asked for so many draws in it. wanted: what the window needs
    unsigned most() const { return most_; }

private:
    // What the card has to do grows with the number of points at most. So this is too much for a finer picture, and too little for a coarser one.
    double with(unsigned other, double time) const { return time * other * other / (static_cast<double>(scale_) * scale_); }
    unsigned finest_with(double time) const;
    // Below 4x, favour a clear picture at two refreshes per step over
    // shrinking it again for a third or fourth it may never have time for.
    double share(unsigned scale) const { return scale <= 4 && part_ < 0.62 ? 0.62 : part_; }
    double mean_of_scenes() const { return scenes_ ? scene_sum_ / scenes_ : 0; }
    void begin_second() { sum_ = scene_sum_ = 0, fields_ = late_ = scenes_ = scene_late_ = 0; }
    void prove_again() { proofs_ = 0, hardest_ = 0; }

    double too_long_, good_; // seconds: more than the first is too much, and with less than the second it may be finer
    double part_ = 1;        // so much of both
    unsigned second_;        // fields in one
    unsigned most_ = finest, ceiling_ = finest; // ceiling: more was too much for this card once
    bool weak_ = false;
    unsigned scale_ = 0, wanted_ = 1; // scale: of the last field that is done
    unsigned fields_ = 0, late_ = 0, scenes_ = 0, scene_late_ = 0; // in this second: all fields, and those of a scene
    double sum_ = 0, scene_sum_ = 0;
    unsigned slow_ = 0;   // seconds in a row in which the card needed too long
    unsigned trouble_ = 0; // late fields of the last seconds, without one for each of them
    unsigned proofs_ = 0; // seconds of stages and cutscenes that would all allow a finer picture
    double hardest_ = 0;  // the longest mean of one of them
    unsigned empty_ = 0;  // fields in a row in which the game has drawn nothing
    unsigned pause_ = 0, next_pause_ = 300; // seconds until it may be finer again, after the PC was late
    unsigned skip_ = 0;
};

} // namespace ae3
