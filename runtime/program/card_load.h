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
// well. It is told about each field. Knows neither card nor clock.
class Fineness {
public:
    static constexpr unsigned finest = 8;

    struct Field {
        double seconds = -1; // that the card has worked for it; less than 0 if it does not say
        unsigned scale = 1;  // with which it was drawn
        unsigned wanted = 1; // what the window needs
        unsigned draws = 0;  // how many draws the game has asked for
        bool late = false;   // the PC has needed too long for a field, for whatever reason
    };

    // An integrated card begins with the resolution of the game. When it has shown for some time that it can do more, the picture becomes as fine as that allows.
    // This takes as long as some fields, so it happens in one step, and while the game draws nothing. Such a card shares its memory, and in a laptop its power, with
    // the processor. So there it also counts whether the whole PC is in time. If it is not, another program can be the reason: after some minutes it may try again.
    void new_card(bool is_weak);
    void field(const Field &field);
    unsigned most() const { return most_; }

private:
    void begin_second() { sum_ = 0, fields_ = scenes_ = late_ = 0; }
    void prove_again() { proofs_ = 0, hardest_ = 0; }

    unsigned most_ = finest, ceiling_ = finest; // ceiling: more was too much for this card once
    bool weak_ = false;
    unsigned scale_ = 0, fields_ = 0, scenes_ = 0, late_ = 0; // the last three: in this second
    unsigned slow_ = 0;   // seconds in a row
    unsigned proofs_ = 0; // seconds of stages and cutscenes that would all allow a finer picture
    double hardest_ = 0;  // the longest mean of one of them
    unsigned empty_ = 0;  // fields in a row in which the game has drawn nothing
    unsigned pause_ = 0, next_pause_ = 300; // seconds until it may be finer again, after the PC was late
    int skip_ = 0;
    double sum_ = 0;
};

} // namespace ae3
