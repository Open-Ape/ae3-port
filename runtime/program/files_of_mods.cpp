#include "files_of_mods.h"

#include "log.h"
#include "mods/json_text.h"
#include "waiting.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <exception>
#include <iterator>
#include <set>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace ae3 {
namespace {

constexpr std::uint32_t sector_size = DiscImage::sector_size;
constexpr std::uint64_t last_sector = 0x7FFFFFFF;
constexpr std::size_t new_ones_in_the_log = 50;
constexpr std::uint64_t packed_in_advance = 256 << 20; // bytes in memory. Only a mod that brings half the disc unpacked gets there
constexpr int usual_priority = THREAD_PRIORITY_BELOW_NORMAL; // of the thread that packs: a weak PC needs its time for the game
constexpr const char *for_the_drive = "The game waits for the drive with the files of a mod.";

enum class State {
    ready,
    waits,   // it has to be packed or looked through first, and nobody has begun with that
    at_work, // somebody does it, and only he uses the file and what is made of it
    broken
};

} // namespace

struct FilesOfMods::Contents {
    Contents(const mods::FileOfMod &file, std::string mod) : path(file.path), from(file.from), mod(std::move(mod)), pack(file.pack)
    {
        if (file.on_japanese.empty())
            open.emplace(file.from, mods::utf8(file.from), "A file of a mod", true);
    }

    std::string path; // in the archive, for sentences. The first one, if there are more
    std::filesystem::path from;
    std::string mod; // its id
    bool pack;
    std::optional<NeededFile> open;
    DiscImage *image = nullptr; // it lies there, and `open` is empty. Such a file never `waits`, so only the game's thread uses the image
    std::uint32_t in_image = 0; // sector
    std::uint64_t in_file = 0;            // bytes
    std::uint32_t unpacked = 0;           // bytes, without those that pack() may put behind them
    std::uint32_t first = 0, sectors = 0; // sectors
    std::size_t places = 0;               // in the archive
    bool is_wanted = false;               // the game has asked for it
    bool is_told = false;                 // that it is left out

    void read_from_image(std::uint32_t sector, std::uint32_t count, std::uint8_t *to) // waits as DiscImage does
    {
        constexpr std::uint32_t most = 16 * 1024; // sectors, for one read
        for (std::uint32_t done = 0; done < count; done += most)
            if (!image->read(sector + done, std::min(most, count - done), to + std::size_t{done} * sector_size))
                throw std::runtime_error("The image of the Japanese disc is not whole any more.");
    }

    State state = State::ready; // under the lock. What follows does not change any more once it is `ready`
    std::uint32_t size = 0;     // for the game
    mods::Bytes packed;         // empty: the game gets what is in the file
};

struct FilesOfMods::Shared {
    std::mutex lock;
    std::condition_variable news; // about a state
    std::atomic<bool> ends = false;
    std::deque<Contents> all; // in the order of their sectors. All are there before the thread begins

    auto at(std::uint32_t sector) // the last one that begins there or before
    {
        const auto behind = std::upper_bound(all.begin(), all.end(), sector, [](std::uint32_t wanted, const Contents &one) { return wanted < one.first; });
        return behind == all.begin() ? all.end() : std::prev(behind);
    }

    // Reads a file and prepares it. `waits`: it cannot be read now
    State read_and_prepare(Contents &contents) const
    {
        mods::Bytes bytes(contents.in_file);
        return !read(contents, bytes) ? State::waits : prepare(contents, std::move(bytes)) ? State::ready : State::broken;
    }
    // Packs a file, or looks through a packed one. False: it is broken
    static bool prepare(Contents &contents, mods::Bytes bytes)
    {
        if (!contents.pack)
            return prepare(contents, mods::unpack(bytes));
        contents.packed = mods::pack(std::move(bytes));
        return is_prepared(contents);
    }
    static bool prepare(Contents &contents, mods::Unpacked unpacked)
    {
        if (unpacked.contents.empty())
            return false;
        if (!unpacked.fits)
            contents.packed = mods::pack(std::move(unpacked.contents));
        return is_prepared(contents);
    }
    static bool is_prepared(Contents &contents)
    {
        if (contents.packed.size() > std::size_t{contents.sectors} * sector_size) // it does not say any more what it has said about its size
            return false;
        contents.size = static_cast<std::uint32_t>(contents.packed.empty() ? contents.in_file : contents.packed.size());
        return true;
    }
    void set(Contents &contents, State state)
    {
        {
            const std::lock_guard hold(lock);
            contents.state = state;
        }
        news.notify_all();
    }

    static void go(std::shared_ptr<Shared> shared)
    {
        SetThreadPriority(GetCurrentThread(), usual_priority);
        std::uint64_t in_memory = 0;
        for (Contents &contents : shared->all) {
            if (shared->ends)
                return;
            if (contents.pack && in_memory > packed_in_advance)
                continue; // the game's thread packs it, if the game ever wants it
            {
                const std::lock_guard hold(shared->lock);
                if (contents.state != State::waits)
                    continue;
                contents.state = State::at_work;
            }
            State then = State::waits; // a drive that is away, or no memory: the game's thread does it when the game needs it, and waits or says so
            try {
                then = shared->read_and_prepare(contents);
                in_memory += contents.packed.capacity();
            } catch (const std::exception &) {
            }
            shared->set(contents, then);
        }
    }

private:
    bool read(Contents &contents, mods::Bytes &to) const // in pieces, because the program does not wait for its end
    {
        constexpr std::size_t piece = 1 << 20;
        for (std::size_t at = 0; at < to.size(); at += piece)
            if (ends || !contents.open->read(at, static_cast<std::uint32_t>(std::min(piece, to.size() - at)), to.data() + at))
                return false;
        return true;
    }
};

FilesOfMods::Contents *FilesOfMods::open(const mods::FileOfMod &file, const std::string &mod, bool is_over_another)
{
    std::string why;
    try {
        Contents contents(file, mod);
        const auto stamp = contents.open->stamp();
        const std::uint64_t size = stamp ? stamp->size : 0;
        const bool is_packed = file.path.ends_with(".sz");
        std::uint64_t most = size; // bytes, for its sectors
        if (!stamp) {
            why = "it cannot be opened";
        } else if (is_packed && !file.pack) { // its first four bytes say how much comes out of it
            constexpr std::uint32_t head = sizeof contents.unpacked;
            if (size > head && !contents.open->read(0, head, &contents.unpacked))
                why = "it cannot be read";
            most = std::max(size, mods::most_packed(contents.unpacked));
        } else {
            contents.unpacked = static_cast<std::uint32_t>(std::clamp<std::uint64_t>(size, 1, UINT32_MAX)); // the disc has no empty file either, but one zero
            if (is_packed)
                most = mods::most_packed(size);
        }
        if (why.empty())
            why = mods::why_it_is_left_out(file.path, size, contents.unpacked);
        const std::uint64_t sectors = std::max<std::uint64_t>(1, (most + sector_size - 1) / sector_size);
        if (why.empty() && end_ + sectors > last_sector)
            why = "there is no place left behind the disc";
        if (why.empty()) {
            contents.open->has_to_stay_as_it_is();
            contents.in_file = size;
            contents.size = static_cast<std::uint32_t>(std::max<std::uint64_t>(1, size));
            contents.state = is_packed ? State::waits : State::ready;
            contents.sectors = static_cast<std::uint32_t>(sectors);
            // Where all files of a folder share one place, their sizes count from the start on. If this one is broken, the game gets that of the disc, which
            // has another size, so it has to be known now.
            if (is_packed && !file.pack && is_over_another && mods::place_for(file.path).is_for_folder) {
                contents.state = shared_->read_and_prepare(contents);
                if (contents.state != State::ready)
                    why = contents.state == State::broken ? "it is no packed file (.sz)" : "it cannot be read";
            }
        }
        if (why.empty())
            return place(std::move(contents));
    } catch (const std::exception &problem) {
        why = problem.what();
    }
    tell("Mod %s: %s is left out, because %s", mod.c_str(), file.path.c_str(), why.c_str());
    return nullptr;
}

FilesOfMods::Contents *FilesOfMods::place(Contents &&contents)
{
    contents.first = end_;
    end_ += contents.sectors;
    return &shared_->all.emplace_back(std::move(contents));
}

// It gets the same place, and the same size for the game, as a copy of this file in the folder of a mod: so the game goes the same way with both.
FilesOfMods::Contents *FilesOfMods::open_on_second(const mods::FileOfMod &file, const std::string &mod, const SecondDisc &second)
{
    const FileOnSecond *const there = second.file(file.on_japanese);
    Contents contents(file, mod);
    std::string why = there ? mods::why_it_is_left_out(file.path, there->place.size, there->unpacked) : "it is damaged";
    if (there) {
        contents.image = second.image, contents.in_image = there->place.sector;
        contents.in_file = there->place.size, contents.unpacked = there->unpacked;
        const std::uint64_t most = file.path.ends_with(".sz") ? std::max<std::uint64_t>(contents.in_file, mods::most_packed(contents.unpacked)) : contents.in_file;
        contents.sectors = static_cast<std::uint32_t>((most + sector_size - 1) / sector_size);
        if (why.empty() && std::uint64_t{end_} + contents.sectors > last_sector)
            why = "there is no place left behind the disc";
        contents.packed = there->packed_again;
        if (why.empty() && !Shared::is_prepared(contents))
            why = "the game cannot unpack it";
    }
    if (why.empty())
        return place(std::move(contents));
    tell("Mod %s: %s from the Japanese disc is left out, because %s", mod.c_str(), file.on_japanese.c_str(), why.c_str());
    return nullptr;
}

void FilesOfMods::leave_out_groups(There &files, const SizesOnDisc &on_disc)
{
    const auto folder_of = [](const std::string &path) { return path.substr(0, path.rfind('/') + 1); };
    std::set<std::string> gone; // files and folders
    std::map<std::string, std::map<std::string, std::uint64_t>> folders; // with the sizes of all that will be in them
    for (const auto &[file, contents] : files) {
        if (!contents) {
            gone.insert(file.path);
        } else if (mods::place_for(file.path).is_for_folder) {
            const auto [folder, is_first] = folders.try_emplace(folder_of(file.path));
            if (is_first)
                folder->second = on_disc(folder->first);
            folder->second[file.path] = file.path.ends_with(".sz") ? mods::most_unpacked(contents->unpacked) : contents->unpacked;
        }
    }
    for (const auto &[folder, sizes] : folders) {
        std::uint64_t all = 0;
        for (const auto &[path, size] : sizes)
            all += (size + 15) / 16 * 16;
        const std::uint32_t place = mods::place_for(folder).size;
        if (all <= place)
            continue;
        gone.insert(folder);
        tell("The files of mods in %s are left out, because with them this folder has up to %llu bytes unpacked and the game has a place for %u",
             folder.c_str(), static_cast<unsigned long long>(all), place);
    }
    // The two halves of a sound bank play wrong sounds without each other, and so does a melody with other instruments than its own
    constexpr std::array ends{".hd", ".bd", ".mid"};
    std::set<std::string> with_them;
    for (const auto &[file, contents] : files) {
        if (!contents || std::none_of(ends.begin(), ends.end(), [&](const char *end) { return file.path.ends_with(end); }))
            continue;
        const std::string without_end = file.path.substr(0, file.path.rfind('.'));
        const auto other = std::find_if(ends.begin(), ends.end(), [&](const char *end) { return gone.contains(without_end + end); });
        if (other == ends.end())
            continue;
        with_them.insert(file.path);
        if (!std::exchange(contents->is_told, true)) // once for all languages
            tell("Mod %s: %s is left out, because it belongs to the %s with the same name", contents->mod.c_str(), file.path.c_str(), *other);
    }
    gone.merge(with_them);
    std::erase_if(files, [&](const auto &one) { return gone.contains(one.first.path) || gone.contains(folder_of(one.first.path)); });
}

FilesOfMods::FilesOfMods(std::vector<mods::FileOfMod> files, const mods::List &list, std::uint32_t first, const SizesOnDisc &on_disc, const SecondDisc &second)
    : shared_(std::make_shared<Shared>()), end_(first)
{
    There of_mods, of_second;
    std::map<std::pair<std::wstring, bool>, Contents *> opened;
    std::map<std::string, Contents *> on_second;
    for (std::size_t i = 0; i < files.size(); i++) {
        mods::FileOfMod &file = files[i];
        const std::string &mod = list.on.at(file.mod).id;
        if (file.on_japanese.empty()) {
            const auto [at, is_first] = opened.try_emplace({file.from.native(), file.pack}, nullptr);
            if (is_first)
                at->second = open(file, mod, !file.is_new || (i + 1 < files.size() && files[i + 1].path == file.path));
            of_mods.emplace_back(std::move(file), at->second);
        } else {
            const auto [at, is_first] = on_second.try_emplace(file.on_japanese, nullptr);
            if (is_first)
                at->second = open_on_second(file, mod, second);
            of_second.emplace_back(std::move(file), at->second);
        }
    }
    // First what comes from the second disc by itself. For the files of mods it then counts as a part of the disc.
    leave_out_groups(of_second, on_disc);
    leave_out_groups(of_mods, [&](const std::string &folder) {
        auto sizes = on_disc(folder);
        for (const auto &[file, contents] : of_second)
            if (file.path.starts_with(folder) && file.path.find('/', folder.size()) == file.path.npos)
                sizes[file.path] = contents->unpacked;
        return sizes;
    });
    There there = std::move(of_mods);
    there.insert(there.end(), std::make_move_iterator(of_second.begin()), std::make_move_iterator(of_second.end()));
    std::stable_sort(there.begin(), there.end(), [](const auto &a, const auto &b) { return a.first.path < b.first.path; });

    struct Count {
        std::size_t replaced = 0, added = 0;
    };
    std::map<std::size_t, Count> counts; // by mod
    std::vector<Contents *> new_ones;
    for (auto &[file, contents] : there) {
        if (contents->places++ == 0) {
            contents->path = file.path;
            if (file.on_japanese.empty())
                ++(file.is_new ? counts[file.mod].added : counts[file.mod].replaced);
            if (file.is_new && file.on_japanese.empty())
                new_ones.push_back(contents);
        }
        if (!entries_.empty() && entries_.back().path == file.path) {
            entries_.back().below = contents;
            continue;
        }
        if (file.is_new)
            new_in_[file.path.substr(0, file.path.rfind('/'))].push_back(Outside::first_added_handle + static_cast<std::int32_t>(entries_.size()));
        entries_.push_back({std::move(file.path), contents, nullptr});
    }
    for (std::size_t i = 0; i < list.on.size(); i++) {
        const mods::Mod &mod = list.on[i];
        const Count count = counts.contains(i) ? counts[i] : Count{};
        if (count.replaced || count.added)
            tell("Mod %s: files in place of those of the disc: %zu, new files: %zu", mod.id.c_str(), count.replaced, count.added);
    }
    for (std::size_t i = 0; i < std::min(new_ones.size(), new_ones_in_the_log); i++)
        tell("Mod %s, new: %s%s", new_ones[i]->mod.c_str(), new_ones[i]->path.c_str(),
             new_ones[i]->places > 1 ? ", and the same for the other languages" : "");
    if (new_ones.size() > new_ones_in_the_log)
        tell("And %zu more new files of mods", new_ones.size() - new_ones_in_the_log);

    bool is_work = false;
    for (Contents &contents : shared_->all) {
        if (contents.places == 0) // it was left out after all
            contents.state = State::broken;
        is_work |= contents.state == State::waits;
    }
    if (is_work)
        try {
            thread_ = std::thread(Shared::go, shared_);
        } catch (const std::system_error &) { // then the game's thread does everything when it is needed
        }
}

FilesOfMods::~FilesOfMods()
{
    shared_->ends = true;
    if (thread_.joinable())
        let_end(thread_);
}

const FilesOfMods::Entry *FilesOfMods::entry(std::string_view path) const
{
    const auto at = std::lower_bound(entries_.begin(), entries_.end(), path, [](const Entry &one, std::string_view wanted) { return one.path < wanted; });
    return at != entries_.end() && at->path == path ? &*at : nullptr;
}

const FilesOfMods::Entry *FilesOfMods::entry(std::int32_t handle) const
{
    const auto place = static_cast<std::int64_t>(handle) - Outside::first_added_handle;
    return place >= 0 && place < static_cast<std::int64_t>(entries_.size()) ? &entries_[static_cast<std::size_t>(place)] : nullptr;
}

std::optional<Outside::AddedFile> FilesOfMods::file(std::string_view path)
{
    const Entry *const one = entry(path);
    if (!one)
        return {};
    Contents *const contents = ready(*one);
    if (!contents)
        return {};
    if (!std::exchange(contents->is_wanted, true))
        tell("Mod %s: the game wants %s, %u bytes%s", contents->mod.c_str(), one->path.c_str(), contents->unpacked, path.ends_with(".sz") ? " unpacked" : "");
    return Outside::AddedFile{Outside::first_added_handle + static_cast<std::int32_t>(one - entries_.data()), contents->first, contents->size};
}

bool FilesOfMods::has_ready(std::string_view path)
{
    const Entry *const one = entry(path);
    return one && ready(*one);
}

std::optional<Outside::AddedFile> FilesOfMods::file(std::int32_t handle)
{
    const Entry *const one = entry(handle);
    const Contents *const contents = one ? ready(*one) : nullptr;
    if (!contents)
        return {};
    return Outside::AddedFile{handle, contents->first, contents->size};
}

std::string_view FilesOfMods::name(std::int32_t handle) const
{
    const Entry *const one = entry(handle);
    return one ? std::string_view(one->path) : std::string_view();
}

std::span<const std::int32_t> FilesOfMods::in(std::string_view directory) const
{
    const auto found = new_in_.find(directory);
    return found == new_in_.end() ? std::span<const std::int32_t>() : found->second;
}

FilesOfMods::Contents *FilesOfMods::ready(const Entry &entry)
{
    return is_ready(*entry.contents) ? entry.contents : entry.below && is_ready(*entry.below) ? entry.below : nullptr;
}

bool FilesOfMods::is_ready(Contents &contents)
{
    using namespace std::chrono_literals;
    constexpr int patience = 120; // looks, in a minute: for a test
    std::unique_lock hold(shared_->lock);
    if (contents.state == State::at_work) {
        Waiting waiting("The game waits until a file of a mod is packed.");
        SetThreadPriority(thread_.native_handle(), THREAD_PRIORITY_NORMAL); // now the game needs what it does
        for (int looks = 0; !shared_->news.wait_for(hold, 500ms, [&] { return contents.state != State::at_work; }); looks++) {
            if (given_up_ && given_up_())
                throw std::runtime_error("the window has been closed");
            if (!given_up_ && looks == patience)
                throw std::runtime_error("A file of a mod cannot be read: " + mods::utf8(contents.from) + ".");
        }
        SetThreadPriority(thread_.native_handle(), usual_priority);
    }
    if (contents.state == State::waits) {
        contents.state = State::at_work;
        hold.unlock();
        State then = State::waits;
        try {
            Waiting waiting(for_the_drive);
            mods::Bytes bytes(contents.in_file);
            const auto size = static_cast<std::uint32_t>(bytes.size());
            if (size && !contents.open->read(0, size, bytes.data()))
                contents.open->read_when_it_is_back(0, size, bytes.data(), waiting, given_up_);
            then = Shared::prepare(contents, std::move(bytes)) ? State::ready : State::broken;
        } catch (...) {
            shared_->set(contents, State::waits);
            throw;
        }
        shared_->set(contents, then);
        hold.lock();
    }
    if (contents.state == State::broken && !std::exchange(contents.is_told, true))
        tell("Mod %s: %s is left out, because it is no packed file (.sz)", contents.mod.c_str(), contents.path.c_str());
    return contents.state == State::ready;
}

void FilesOfMods::read(std::uint32_t sector, std::uint32_t count, std::uint8_t *to)
{
    std::memset(to, 0, std::size_t{count} * sector_size);
    const std::uint64_t first = std::uint64_t{sector} * sector_size, end = first + std::uint64_t{count} * sector_size;
    for (auto one = shared_->at(sector); one != shared_->all.end() && std::uint64_t{one->first} * sector_size < end; ++one) {
        if (!is_ready(*one))
            continue;
        const std::uint64_t begin = std::uint64_t{one->first} * sector_size, size = one->packed.empty() ? one->in_file : one->packed.size();
        const std::uint64_t from = std::max(first, begin), stop = std::min(end, begin + size);
        if (from >= stop)
            continue;
        std::uint8_t *const there = to + (from - first);
        const auto bytes = static_cast<std::uint32_t>(stop - from);
        if (!one->packed.empty()) {
            std::memcpy(there, one->packed.data() + (from - begin), bytes);
            continue;
        }
        if (one->image) { // `from` is the begin of a sector
            const std::uint32_t whole = bytes / sector_size, rest = bytes % sector_size, at = one->in_image + static_cast<std::uint32_t>((from - begin) / sector_size);
            if (whole)
                one->read_from_image(at, whole, there);
            if (rest) { // behind its end the image has the next file, and the game gets zeros
                std::array<std::uint8_t, sector_size> last;
                one->read_from_image(at + whole, 1, last.data());
                std::memcpy(there + std::size_t{whole} * sector_size, last.data(), rest);
            }
            continue;
        }
        Waiting waiting(for_the_drive);
        if (!one->open->read(from - begin, bytes, there))
            one->open->read_when_it_is_back(from - begin, bytes, there, waiting, given_up_);
    }
}

void FilesOfMods::expect(std::uint32_t sector, std::uint32_t count)
{
    const auto one = shared_->at(sector);
    if (one == shared_->all.end())
        return;
    {
        const std::lock_guard hold(shared_->lock);
        if (one->state != State::ready || !one->packed.empty())
            return;
    }
    const std::uint64_t at = std::uint64_t{sector - one->first} * sector_size;
    if (at < one->in_file && one->image)
        one->image->expect(one->in_image + sector - one->first, count);
    else if (at < one->in_file)
        ahead_.begin(one->from, at, std::min(std::uint64_t{count + DiscImage::further} * sector_size, one->in_file - at));
}

} // namespace ae3
