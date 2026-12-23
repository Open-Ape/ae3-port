#pragma once
// How far the graphics card is behind, how long it needs, and how fine a picture it can draw in that time. A card is slower than the game's own calculations
// on many PCs. Without a limit its work would pile up, until Windows takes the card away from the program and starts its driver anew.
#include <cstdint>
#include <memory>

struct ID3D11Device;

namespace ae3 {

// Measures the card with its own clock, and keeps the program from getting ahead of it. All of it on the thread that draws.
class CardLoad {
public:
    static constexpr std::size_t most_on_their_way = 3; // fields whose work the card has not finished

    CardLoad();
    ~CardLoad();
    // Around each piece of work that is handed over at once: between two of them the card may have nothing to do, and that does not count.
    void work_begins(ID3D11Device *device);
    void work_ends();
    // Behind the last piece of a field. Waits until not more than most_on_their_way fields are left. Throws renderer::DeviceLost if the card is gone.
    // Seconds that the card has worked for the last field that is finished; less than 0 if it does not say.
    double field_ends(ID3D11Device *device);
    void forget(); // before the device goes

private:
    struct Parts;
    std::unique_ptr<Parts> parts_;
};

// How fine the picture may be, in times the resolution of the game, so that the card needs less than 12 ms for it: 16.7 are there, and other programs want some as
// well. It is told how long each field took. Knows neither card nor clock.
class Fineness {
public:
    static constexpr unsigned finest = 8;

    // An integrated card begins with the resolution of the game, and gets a finer picture as soon as it has shown that it can do that.
    void new_card(bool is_weak);
    // `scale`: with which the field was drawn. `wanted`: what the window needs.
    void field(double seconds, unsigned scale, unsigned wanted);
    unsigned most() const { return most_; }

private:
    void begin_second() { sum_ = 0, fields_ = 0; }

    unsigned most_ = finest, ceiling_ = finest; // ceiling: more was too much for this card once
    unsigned scale_ = 0, fields_ = 0, slow_ = 0, quick_ = 0; // the last two: seconds in a row
    int skip_ = 0;
    double sum_ = 0;
};

} // namespace ae3
