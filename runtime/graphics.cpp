#include "graphics.h"

#include "memory.h"

#include "list.h"
#include "packets.h"
#include "worker.h"

#include "oddities.h" // common/

#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace ae3 {
namespace {

class Nothing final : public renderer::Backend {
public:
    void draw(const renderer::Draw &) override {}
    void upload(const renderer::Upload &) override {}
    void copy(const renderer::Copy &) override {}
    std::vector<std::uint8_t> download(const renderer::Area &from) override
    {
        // With --draw none a fade or a save still reads the picture back. Give it a black one in the format it asked for.
        using enum renderer::Format;
        const unsigned bits = renderer::has_4bit_index(from.format) ? 4 : renderer::is_indexed(from.format) ? 8 :
                              renderer::is_16bit(from.format) ? 16 : from.format == C24 || from.format == Z24 ? 24 : 32;
        return std::vector<std::uint8_t>((std::size_t{from.width} * from.height * bits + 7) / 8);
    }
    void load_palette(const renderer::PaletteLoad &) override {}
    void flush_textures() override {}
};

// The programs of the second vector unit only make packets for the GS, which nobody draws.
class NoPrograms final : public renderer::Vu1 {
public:
    void start(std::uint32_t, std::uint32_t, std::uint32_t) override {}
    void resume(std::uint32_t, std::uint32_t) override {}
    void upload(std::uint32_t, std::span<const std::uint8_t>) override {}
};

// The first vector unit gets programs through its channel; the processor starts them itself.
class FirstUnit final : public renderer::Vu1 {
public:
    std::array<std::uint8_t, 0x1000> code{};

    void start(std::uint32_t, std::uint32_t, std::uint32_t) override { fail(); }
    void resume(std::uint32_t, std::uint32_t) override { fail(); }
    void upload(std::uint32_t address, std::span<const std::uint8_t> program) override
    {
        for (std::size_t i = 0; i < program.size(); i++)
            code[(address + i) % code.size()] = program[i];
    }

private:
    static void fail() { odd("starts a program of the first vector unit from a list, which is not there yet"); } // it does not run
};

// Addresses in a list count from 0 on. Main memory is not all that a list can lie in: variables of a function are on the game's
// stacks here, and a mod can ask for more room for drawing commands. The DMA mask spans all three.
static_assert(drawing_range.end <= 0x08000000);
std::span<const std::uint8_t> main_memory() { return {at<const std::uint8_t>(0), 0x08000000}; }
std::span<const std::uint8_t> scratchpad_memory() { return {at<const std::uint8_t>(scratchpad.start), scratchpad.size()}; }

bool is_memory(const renderer::List::Place &place) // asked before anything is read there
{
    return place.in_scratchpad || ram.contains(place.offset, place.size) || stack_range.contains(place.offset, place.size) ||
           drawing_memory().contains(place.offset, place.size);
}

constexpr std::uint64_t no_message = 0x9E3779B97F4A7C15; // a value that no packet writes

template <class Sum> class Stopwatch {
public:
    explicit Stopwatch(Sum &to) : to_(to), began_(now()) {}
    ~Stopwatch() { to_ += now() - began_; }

private:
    static std::int64_t now()
    {
        LARGE_INTEGER count;
        QueryPerformanceCounter(&count);
        return count.QuadPart;
    }
    Sum &to_;
    std::int64_t began_;
};

bool asks(const std::vector<std::uint32_t> &noticed) // for an interrupt
{
    return std::any_of(noticed.begin(), noticed.end(), [](std::uint32_t command) { return command >> 31 != 0; });
}

renderer::Worker::Options options_for(bool at_once)
{
    renderer::Worker::Options options;
    options.at_once = at_once;
    return options;
}

renderer::Kick kick_from(const DmaStart &s) { return {s.control, s.address, s.count, s.tag, s.stack[0], s.stack[1]}; }

// A list that leads out of the memory, or in a circle. On the console the channel stops there; here nothing of it is drawn.
template <class Collect> void collect(renderer::ListData &data, const Collect &from_memory)
{
    try {
        from_memory();
    } catch (const std::runtime_error &problem) {
        odd(problem.what());
        data.stream.clear();
        data.bytes = 0;
        data.notes.reset(); // they are about places in the stream
    }
}

} // namespace

struct Graphics::Work { // what the drawing thread gets. It comes back and is filled again
    enum class Kind { list, packets, loose_packets } kind;
    renderer::ListData data;
    std::array<std::optional<std::uint64_t>, 3> messages; // in the list's own packets, which the game knows already
    bool has_a_mistake = false; // that was told already
    Ticket ticket;
};

struct Graphics::Parts {
    Done start(renderer::Pool<Work>::Taken work, Work::Kind kind, Graphics &game);
    void draw(const Work &work);
    void no_open_tag() // as in packets that have just been made, or that have dropped theirs. The list's own registers stay
    {
        renderer::LookAhead next;
        next.cycle_length = ahead.cycle_length;
        next.write_length = ahead.write_length;
        ahead = next;
    }

    // The game's thread
    renderer::LookAhead ahead;
    std::array<Ticket, 3> told_by{}; // the last list whose own packets wrote SIGNAL, FINISH, LABEL
    FirstUnit first_unit;
    renderer::List first_list;
    std::vector<std::uint8_t> picture; // that goes back to the processor
    std::size_t picture_read = 0;

    // The drawing thread; the game's only after a wait
    Nothing nothing;
    std::optional<renderer::Packets> packets{nothing};
    std::unique_ptr<renderer::Vu1> programs = std::make_unique<NoPrograms>();
    renderer::List list;

    // Both
    std::atomic<std::int64_t> drawing_time{0};
    std::mutex lock;
    std::vector<std::pair<Ticket, Message>> late_messages; // from vector programs
    renderer::Pool<Work> pool;
    bool at_once = true; // until there is something that draws
    std::optional<renderer::Worker> worker{std::in_place, options_for(at_once)}; // the last here, because it has to end first
};

Graphics graphics;

Graphics::Graphics() : parts_(std::make_unique<Parts>()) {}
Graphics::~Graphics() = default;

void Graphics::use(renderer::Backend &backend, const MakePrograms &make, bool at_once)
{
    Parts &p = *parts_;
    reach(posted());
    p.packets.emplace(backend);
    p.no_open_tag();
    p.programs = make(p.list.vu1_data(), *p.packets);
    p.at_once = at_once;
    p.worker.emplace(options_for(at_once));
    p.told_by = {}; // the tickets begin again
}

Graphics::Ticket Graphics::post(std::function<void()> job) { return parts_->worker->post(std::move(job)); }
Graphics::Ticket Graphics::posted() const { return parts_->worker->posted(); }
void Graphics::wait() { parts_->worker->wait(); }

void Graphics::reach(Ticket ticket)
{
    Parts &p = *parts_;
    p.worker->wait(ticket);
    const std::lock_guard hold(p.lock);
    auto &late = p.late_messages;
    std::size_t count = 0;
    for (; count < late.size() && late[count].first <= ticket; count++) {
        const auto &[from, message] = late[count];
        if (from >= p.told_by[message.number - signal]) // else a later list has written the register, and the game knows that already
            messages_[message.number - signal] = message.value;
    }
    late.erase(late.begin(), late.begin() + static_cast<std::ptrdiff_t>(count));
}

std::exception_ptr Graphics::settle() noexcept
{
    std::exception_ptr first;
    for (;;) {
        try {
            wait();
            return first;
        } catch (...) { // the jobs behind this one go on now
            if (!first)
                first = std::current_exception();
        }
    }
}

// The first vector unit draws nothing, so its lists need not wait for the others.
Graphics::Done Graphics::run_first_unit(const DmaStart &start)
{
    Nothing nothing;
    renderer::Packets no_packets(nothing);
    renderer::ListData data;
    collect(data, [&] { renderer::List::collect(kick_from(start), main_memory(), scratchpad_memory(), data, is_memory); });
    if (asks(parts_->first_list.run(data, parts_->first_unit, no_packets))) // it does not come
        odd("asks for an interrupt of VIF0, which is not there yet");
    return {data.bytes, {}};
}

std::span<const std::uint8_t> Graphics::first_unit_code() const { return parts_->first_unit.code; }

// Finds what the game has to know, and hands the list to the drawing thread.
Graphics::Done Graphics::Parts::start(renderer::Pool<Work>::Taken work, Work::Kind kind, Graphics &game)
{
    const auto before = ahead;
    bool mistake = false;
    renderer::LookAhead::Found found;
    try {
        found = kind == Work::Kind::list ? ahead.list(work->data) : ahead.packets(work->data.stream);
    } catch (const std::runtime_error &problem) {
        if (oddities.strict()) {
            ahead = before; // nobody will run this list
            throw;
        }
        // The drawing thread will come to the same place. What stands before it is drawn, the rest is left out. On the console VIF1 stops there.
        odd(problem.what());
        no_open_tag();
        found = {};
        mistake = true;
    }
    work->kind = kind;
    work->messages = {};
    work->has_a_mistake = mistake;
    work->ticket = worker->posted() + 1;
    for (const auto &message : found.messages) {
        game.messages_[message.number - signal] = work->messages[message.number - signal] = message.value;
        told_by[message.number - signal] = work->ticket;
    }
    const std::uint64_t bytes = work->data.bytes;
    worker->post([this, given = work.get()] { draw(*pool.hold(given)); }, work->data.stream.size());
    (void)work.release(); // the job gives it back
    if (at_once)
        worker->wait(); // for the exception of this list
    return {bytes, std::move(found.noticed)};
}

void Graphics::Parts::draw(const Work &work)
{
    const Stopwatch watch(drawing_time);
    // Only these three registers, which draw nothing. Packets::restore() would touch the next vertex as well.
    auto &registers = const_cast<renderer::Registers &>(packets->registers());
    registers[signal] = registers[finish] = registers[label] = no_message;
    try {
        switch (work.kind) {
        case Work::Kind::list: (void)list.run(work.data, *programs, *packets); break; // the game knows the interrupts
        case Work::Kind::packets: list.run_packets(work.data, *packets); break;
        case Work::Kind::loose_packets: packets->feed(renderer::Path::list, work.data.stream); break;
        }
    } catch (const renderer::CannotDraw &) { // not the list's fault
        throw;
    } catch (const std::runtime_error &problem) { // something is missing in one picture: no reason to end a game. The next list can run
        if (!work.has_a_mistake)
            odd(std::string("draws something that is not possible: ") + problem.what());
        packets->drop();
    }
    for (const std::uint32_t number : {signal, finish, label}) // only a vector program can have changed what the list has left there
        if (registers[number] != work.messages[number - signal].value_or(no_message)) {
            const std::lock_guard hold(lock);
            late_messages.push_back({work.ticket, {number, registers[number]}});
        }
}

Graphics::Done Graphics::run_list(const DmaStart &start)
{
    const Stopwatch watch(time_);
    auto work = parts_->pool.take();
    collect(work->data, [&] { renderer::List::collect(kick_from(start), main_memory(), scratchpad_memory(), work->data, is_memory); });
    lists_++;
    return parts_->start(std::move(work), Work::Kind::list, *this);
}

Graphics::Done Graphics::run_packets(const DmaStart &start)
{
    const Stopwatch watch(time_);
    auto work = parts_->pool.take();
    const auto kick = kick_from(start);
    collect(work->data, [&] { renderer::List::collect_packets(kick, main_memory(), scratchpad_memory(), work->data, is_memory); });
    const bool possible = work->data.bytes != 0;
    Done done = parts_->start(std::move(work), Work::Kind::packets, *this);
    if (constexpr std::uint32_t sends_tags = 0x40; possible && (start.control & sends_tags)) { // this channel ignores it, but the time has always been counted with it
        done.bytes = 0;
        for (const auto &place : renderer::List::places(kick, main_memory(), scratchpad_memory()))
            done.bytes += place.size;
    }
    return done;
}

void Graphics::write_list(std::span<const std::uint8_t> quadword)
{
    constexpr std::uint32_t from_memory = 0x101;
    auto work = parts_->pool.take();
    renderer::List::collect({from_memory, 0, 1}, quadword, quadword, work->data);
    if (asks(parts_->start(std::move(work), Work::Kind::list, *this).noticed)) // it does not come
        odd("asks for an interrupt of VIF1 without a list, which is not there yet");
}

void Graphics::write_packets(std::span<const std::uint8_t> quadword)
{
    constexpr std::uint32_t from_memory = 0x101;
    auto work = parts_->pool.take();
    renderer::List::collect_packets({from_memory, 0, 1}, quadword, quadword, work->data);
    parts_->start(std::move(work), Work::Kind::loose_packets, *this);
}

void Graphics::turn(bool from_graphics)
{
    turned_ = from_graphics;
    parts_->picture.clear();
    parts_->picture_read = 0;
    if (!from_graphics)
        return;
    const Stopwatch watch(time_);
    reach(posted());
    parts_->picture = parts_->packets->take_download();
}

std::size_t Graphics::picture_left() const { return parts_->picture.size() - parts_->picture_read; }

void Graphics::read_picture(void *to, std::size_t size)
{
    if (size > picture_left()) { // the console's processor waits for the rest, which nothing here would bring
        odd("reads more of a picture than the GS has sent");
        std::memset(to, 0, size);
        return;
    }
    std::memcpy(to, parts_->picture.data() + parts_->picture_read, size);
    parts_->picture_read += size;
}

std::vector<Graphics::Message> Graphics::take_messages()
{
    std::vector<Message> result;
    for (const std::uint32_t number : {signal, finish, label})
        if (const auto value = std::exchange(messages_[number - signal], {}))
            result.push_back({number, *value});
    return result;
}

std::int64_t Graphics::drawing_time() const { return parts_->drawing_time; }

} // namespace ae3
