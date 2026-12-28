#pragma once

#include "disc_image.h"

#include <functional>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace platform { struct Settings; }

namespace ae3 {

// A second disc that cannot be used. The sentence is for a player whose settings need it now. `why` says only which image it is and what is wrong with it.
struct NoSecondDisc : std::runtime_error {
    NoSecondDisc(const std::string &sentence, std::string why) : std::runtime_error(sentence), why(std::move(why)) {}
    std::string why;
};

// The player's disc as the game's disc service sees it. With the American disc, some files can come from a second one, the European or the Japanese:
// they occupy virtual sectors after the American disc. Only the archive index and the selected
// fixed-size Monkey Book records overlap original sectors, which can also contain neighbouring records.
class RegionalDisc {
public:
    explicit RegionalDisc(DiscImage &base) : base_(base), end_(base.sectors()) {} // as it is
    RegionalDisc(DiscImage &base, const platform::Settings &settings, const std::filesystem::path &folder); // with what the settings choose
    std::uint32_t sectors() const { return end_; }
    bool read(std::uint32_t sector, std::uint32_t count, std::uint8_t *to);
    void expect(std::uint32_t sector, std::uint32_t count);
    void tell_choices() const; // into the log: what comes from the second disc
    void wait_until_it_is_back(const std::function<bool()> &given_up); // for all images: DiscImage::wait_until_it_is_back

private:
    using Bytes = std::vector<std::uint8_t>;
    struct Source {
        DiscImage *disc;
        std::uint32_t start, count;
        Bytes memory;
    };
    DiscImage &base_;
    std::unique_ptr<DiscImage> europe_, japan_;
    std::uint32_t end_;
    std::map<std::uint32_t, Source> files_;
    std::map<std::uint64_t, Bytes> patches_;
    std::vector<std::string> notes_;
};

// Sets the choices as an earlier start had them. `selection` is what Settings::regional_selection() has said then. False if it is not understood: nothing has
// changed in that case.
bool choose_again(platform::Settings &settings, const std::string &selection);

} // namespace ae3
