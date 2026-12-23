#include "driver.h"

#include "oddities.h" // common/

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <string>

namespace sound {
namespace {

// Entries of the sound library (libsd.h). Voice entries also carry the core and the voice.
constexpr std::uint32_t volume_left = 0x000, volume_right = 0x100, pitch = 0x200, adsr1 = 0x300, adsr2 = 0x400,
                        envelope_now = 0x500, mixer = 0x800, master_left = 0x980, master_right = 0xA80,
                        effect_left = 0xB80, effect_right = 0xC80, input_left = 0xF80, input_right = 0x1080,
                        noise_on = 0x1400, start_voices = 0x1500, end_voices = 0x1600, effect_dry_left = 0x1900,
                        effect_dry_right = 0x1B00, effect_end = 0x1D00, start_address = 0x2040, position_now = 0x2240;

constexpr unsigned voices_per_core = 24;
constexpr unsigned transfer_channel = 1; // DMA channel for everything but the sound input
constexpr unsigned input_channel = 0;
constexpr std::uint32_t input_half = 0x400;
constexpr std::uint32_t refill_buffer_size = 0x4000;
constexpr std::uint32_t interleave_block = 0x800;

std::uint32_t voice_entry(std::int32_t voice) {
    const auto per_core = static_cast<std::int32_t>(voices_per_core);
    return static_cast<std::uint32_t>(voice / per_core | (voice % per_core) * 2) & 0xFFFF;
}

std::uint32_t core_of(std::int32_t number, const char* what) {
    if (number < 0 || number > 1) throw std::runtime_error(std::string(what) + ": there is no core " + std::to_string(number));
    return static_cast<std::uint32_t>(number);
}

std::uint32_t stream_of(std::uint32_t voice, const char* what) {
    if (voice >= Driver::voice_count)
        throw std::runtime_error(std::string(what) + ": there is no voice " + std::to_string(voice));
    return voice;
}

// Runs `body(core * 24 + voice)` for each voice whose bit is set.
template <typename Body>
void for_each_voice(std::uint32_t voices0, std::uint32_t voices1, Body body) {
    for (std::uint32_t core = 0; core < 2; ++core)
        for (std::uint32_t voice = 0; voice < voices_per_core; ++voice)
            if ((core ? voices1 : voices0) >> voice & 1) body(core * voices_per_core + voice);
}

// Pitch for one step of 1/192 octave each; entry 208 is 0x1000, the speed at which 48 kHz data plays as recorded.
class PitchTable {
public:
    static constexpr int size = 608;
    static constexpr int unchanged = 208;

    PitchTable() {
        for (int i = 0; i < size; ++i)
            values_[static_cast<std::size_t>(i)] = static_cast<std::uint16_t>(4096.0 * std::exp2((i - unchanged) / 192.0));
        // The original's table was not made with exactly this formula: here it is one off, which is far below hearing.
        for (const int i : {5,   13,  62,  121, 131, 141, 144, 156, 159, 170, 171, 173, 174, 175, 179,
                            187, 198, 201, 205, 444, 448, 490, 491, 528, 550, 552, 586, 587, 591})
            ++values_[static_cast<std::size_t>(i)];
        --values_[1];
        // Quirk: two entries are wrong, 2360 for 2435 and 3340 for 3596. A note that meets one is 54 or 128 cents flat.
        values_[64] = 2360;
        values_[172] = 3340;
    }

    // The original reads what lies beside its table. That is not known here, so such a note gets the pitch of the nearest end.
    // No sound on the disc has one.
    [[nodiscard]] std::uint32_t at(int index) const {
        if (index < 0 || index >= size)
            ae3::odd("command 4: the note is outside the pitch table (entry " + std::to_string(index) + ")");
        return values_[static_cast<std::size_t>(std::clamp(index, 0, size - 1))];
    }

private:
    std::array<std::uint16_t, size> values_{};
};

} // namespace

Driver::Driver(Machine& machine)
    : machine_(machine), library_(machine), refill_buffer_(refill_buffer_size), input_buffer_(input_half * 2) {
    transfers_ = work_off_transfers();
    transfers_.start();
}

void Driver::call(std::uint32_t function, std::span<const std::uint8_t> data) {
    if (calling()) throw std::logic_error("sound::Driver: a call came before the last one was finished");
    if (function != 0) return;
    // The original puts the commands into a ring of 1024 entries and then empties it.
    // Quirk: exactly 1024 commands fill the ring so that it looks empty, and none of them is executed.
    constexpr std::size_t ring = 1024;
    std::vector<Command> commands(data.size() / sizeof(Command) % ring);
    if (data.size() / sizeof(Command) > ring) throw std::runtime_error("a call with more than 1024 commands");
    if (!commands.empty()) std::memcpy(commands.data(), data.data(), commands.size() * sizeof(Command));
    call_ = execute_call(std::move(commands));
    call_.start();
    if (call_.failed()) call_.result();
}

bool Driver::run_waiting() {
    // The thread of the calls has the higher priority.
    if (call_waiter_.ready) {
        call_waiter_.ready = false;
        call_waiter_.at.resume();
        if (call_.failed()) call_.result();
        return true;
    }
    if (transfer_waiter_.ready) {
        transfer_waiter_.ready = false;
        transfer_waiter_.at.resume();
        if (transfers_.failed()) transfers_.result();
        return true;
    }
    return false;
}

Task<void> Driver::execute_call(std::vector<Command> commands) {
    for (const Command& command : commands) {
        machine_.interruption_point();
        try {
            co_await execute(command);
        } catch (const std::runtime_error& problem) { // one sound that is not right is no reason to end a game
            ae3::odd(problem.what());
        }
    }
    machine_.interruption_point();
    after_commands();
}

// The part of a call that happens even without commands: the engine sends an empty call each frame to get it.
void Driver::after_commands() {
    answer_.input_position = static_cast<std::uint32_t>(input_.position);
    answer_.transferring = transfer_state_ == Transfer::running;
    if (transfer_state_ == Transfer::finished) transfer_state_ = Transfer::idle;
    for (std::uint32_t voice = 0; voice < voice_count; ++voice)
        answer_.envelope[voice] = library_.get_register(voice_entry(static_cast<std::int32_t>(voice)) | envelope_now);
    for (std::uint32_t voice = 0; voice < voice_count; ++voice) answer_.stream_position[voice] = streams_[voice].position;
    look_at_streams();
    work_off_streams();
    static_assert(sizeof(Stream) == 9 * sizeof(std::uint32_t));
    std::memcpy(answer_.behind.data(), streams_.data(), sizeof(answer_.behind));
}

Task<void> Driver::execute(Command command) {
    switch (command.number) {
    case 0: break;
    case 1: set_volume(command); break;
    case 2: set_envelope(command); break;
    case 3: set_start_address(command); break;
    case 4: set_pitch(command); break;
    case 5: set_core_attribute(command); break;
    case 6: set_master_volume(command); break;
    case 7: key_on(command); break;
    case 8: key_off(command); break;
    case 9: set_effect_voices(command); break;
    case 10: set_noise_voices(command); break;
    case 11: set_effect_end(command); break;
    case 12:
        effect(command.a).mode = static_cast<std::uint32_t>(command.b);
        co_await change_effect(static_cast<std::uint32_t>(command.a), call_waiter_);
        break;
    case 13: set_effect_type_and_clear(command); break;
    // These three only take effect with the next change of the type.
    case 14:
        effect(command.a).depth_left = static_cast<std::uint16_t>(command.b);
        effect(command.a).depth_right = static_cast<std::uint16_t>(command.c);
        break;
    case 15: effect(command.a).delay = static_cast<std::uint32_t>(command.b); break;
    case 16: effect(command.a).feedback = static_cast<std::uint32_t>(command.b); break;
    case 17: init(command); break;
    case 18: quit(); break;
    case 19: send_or_receive(Job::send, command); break;
    case 20: send_or_receive(Job::receive, command); break;
    case 21: set_effect_volume(command); break;
    case 22: init_streams(); break;
    case 23: break;
    case 24: open_stream(command); break;
    case 25: close_stream(command); break;
    case 26: set_stream_volume(command); break;
    case 27: set_stream_pitch(command); break;
    case 28: play_streams(command); break;
    case 29: stop_streams(command); break;
    case 30: init_input(); break;
    case 31: stop_input(); break;
    case 32: start_input(command); break;
    case 33: stop_input(); break;
    case 34: set_input_volume(command); break;
    case 35: set_input_effect(command); break;
    default: throw std::runtime_error("there is no command " + std::to_string(command.number));
    }
}

// ---- Voices

void Driver::set_volume(const Command& c) {
    // A negative volume turns the wave upside down. The chip wants it as a 15-bit number, 0x4000 to 0x7FFF.
    // Quirk: 0x7FFF where 0x8000 would be right, so negative volumes are one step louder.
    const auto chip_volume = [](std::int32_t volume) {
        return static_cast<std::uint16_t>(volume < 0 ? 0x7FFF + volume : volume);
    };
    library_.set_register(voice_entry(c.a) | volume_left, chip_volume(c.b));
    library_.set_register(voice_entry(c.a) | volume_right, chip_volume(c.c));
}

void Driver::set_envelope(const Command& c) {
    library_.set_register(voice_entry(c.a) | adsr1, static_cast<std::uint16_t>(c.b));
    library_.set_register(voice_entry(c.a) | adsr2, static_cast<std::uint16_t>(c.c));
}

void Driver::set_start_address(const Command& c) {
    library_.set_address(voice_entry(c.a) | start_address, static_cast<std::uint32_t>(c.b));
}

void Driver::set_pitch(const Command& c) {
    static const PitchTable table;
    const auto b = static_cast<std::uint32_t>(c.b);
    const auto rate = static_cast<std::uint32_t>(c.c) & 0xFFFF;
    const int center = static_cast<int>(b >> 24); // the note at which the sound plays as recorded
    const int note = static_cast<int>(b >> 16 & 0xFF);
    const int fine = static_cast<std::int8_t>(b >> 8);
    const int bend = (static_cast<int>(b & 0xFF) - 0x40) * static_cast<int>(static_cast<std::uint32_t>(c.c) >> 24) >> 2;
    constexpr int steps_per_note = 16;
    const auto entry = [&](int notes) { return table.at(notes * steps_per_note + PitchTable::unchanged + bend + fine); };

    std::uint32_t value;
    if (note >= center) {
        const int distance = note - center;
        value = entry(distance % 12) << (distance / 12);
    } else {
        const int distance = center - note;
        value = entry(12 - distance % 12) >> (distance / 12 + 1);
    }
    value = value * 441 / 480; // sounds are recorded at 44.1 kHz
    value = value * rate >> 12;
    library_.set_register(voice_entry(c.a) | pitch, static_cast<std::uint16_t>(value));
}

void Driver::key_on(const Command& c) {
    library_.set_voices(start_voices, static_cast<std::uint32_t>(c.b));
    library_.set_voices(start_voices | 1, static_cast<std::uint32_t>(c.c));
}

void Driver::key_off(const Command& c) {
    library_.set_voices(end_voices, static_cast<std::uint32_t>(c.b));
    library_.set_voices(end_voices | 1, static_cast<std::uint32_t>(c.c));
}

void Driver::set_noise_voices(const Command& c) {
    library_.set_voices(noise_on, static_cast<std::uint32_t>(c.b));
    library_.set_voices(noise_on | 1, static_cast<std::uint32_t>(c.c));
}

// ---- Cores and their effects

void Driver::set_core_attribute(const Command& c) {
    if (c.a == 0) {
        const auto core = static_cast<std::uint32_t>(c.b / static_cast<std::int32_t>(voices_per_core));
        library_.set_core_attribute((core | 8) & 0xFFFF, static_cast<std::uint16_t>(c.c)); // the pitch of its noise
    } else if (c.a == 1) {
        library_.set_core_attribute(10, static_cast<std::uint16_t>(c.b)); // the digital output
    }
}

void Driver::set_master_volume(const Command& c) {
    const std::uint32_t core = static_cast<std::uint32_t>(c.a) & 0xFFFF;
    library_.set_register(core | master_left, static_cast<std::uint16_t>(c.b));
    library_.set_register(core | master_right, static_cast<std::uint16_t>(c.c));
}

void Driver::set_effect_volume(const Command& c) {
    const std::uint32_t core = static_cast<std::uint32_t>(c.a) & 0xFFFF;
    library_.set_register(core | effect_left, static_cast<std::uint16_t>(c.b));
    library_.set_register(core | effect_right, static_cast<std::uint16_t>(c.c));
}

void Driver::set_effect_voices(const Command& c) {
    for (const std::uint32_t core : {0u, 1u})
        for (const std::uint32_t side : {effect_dry_left, effect_dry_right})
            library_.set_voices(side | core, static_cast<std::uint32_t>(core ? c.c : c.b));
}

void Driver::set_effect_end(const Command& c) {
    library_.set_address((static_cast<std::uint32_t>(c.a) & 0xFFFF) | effect_end, static_cast<std::uint32_t>(c.b));
}

EffectAttributes& Driver::effect(std::int32_t core) { return effects_[core_of(core, "a command for an effect")]; }

void Driver::set_effect_type_and_clear(const Command& c) {
    EffectAttributes& attributes = effect(c.a);
    // Quirk: after the first time `mode` holds the flags as well, so the same type never counts as the same again.
    if (attributes.mode != static_cast<std::uint32_t>(c.b))
        attributes.mode = static_cast<std::uint32_t>(c.b) | EffectAttributes::clear_memory;
    add_job({Job::change_effect, static_cast<std::uint32_t>(c.a), 0, 0});
}

// With `clear_memory` the core is silent until the memory of the effect is.
Task<void> Driver::change_effect(std::uint32_t core, Libsd::Waiter& waiter) {
    EffectAttributes& attributes = effects_[core];
    machine_.interruption_point();
    if (!(attributes.mode & EffectAttributes::clear_memory)) {
        co_await library_.set_effect(core, attributes, waiter);
        co_return;
    }
    const std::uint16_t left = library_.get_register(core | master_left);
    const std::uint16_t right = library_.get_register(core | master_right);
    for (const std::uint32_t volume : {master_left, master_right, effect_left, effect_right})
        library_.set_register(core | volume, 0);
    machine_.interruption_point();
    attributes.mode |= EffectAttributes::clear_over_channel_1;
    co_await library_.set_effect(core, attributes, waiter); // also sets the effect's volume again
    library_.set_register(core | master_left, left);
    library_.set_register(core | master_right, right);
}

// ---- Start and end

void Driver::init(const Command& c) {
    if (c.a == 0) {
        library_.init(0);
        for (const std::uint32_t core : {0u, 1u})
            for (const std::uint32_t volume : {master_left, master_right, effect_left, effect_right, input_left, input_right})
                library_.set_register(core | volume, 0);
    } else if (c.a == 1) {
        library_.init(1);
    }
    library_.set_core_attribute(2, 1); // the effects of both cores on
    library_.set_core_attribute(3, 1);
}

void Driver::quit() { library_.set_transfer_handler(transfer_channel, nullptr); }

// ---- Memory transfers

void Driver::send_or_receive(Job::Kind kind, const Command& c) {
    transfer_state_ = Transfer::running;
    add_job({kind, static_cast<std::uint32_t>(c.a), static_cast<std::uint32_t>(c.b), static_cast<std::uint32_t>(c.c)});
}

// Quirk: nothing looks whether there is room. The 65th waiting job takes the place of the first.
void Driver::add_job(Job job) {
    jobs_[job_write_] = job;
    job_write_ = (job_write_ + 1) % jobs_.size();
    ++wake_ups_;
    if (sleeping_) {
        sleeping_ = false;
        transfer_waiter_.ready = true;
    }
}

bool Driver::Sleep::await_ready() const { return driver.wake_ups_ != 0; }

void Driver::Sleep::await_suspend(std::coroutine_handle<> thread) {
    driver.transfer_waiter_ = {thread, -1, false};
    driver.sleeping_ = true;
}

void Driver::Sleep::await_resume() { --driver.wake_ups_; }

// One job for each time it was woken, whatever the job is.
Task<void> Driver::work_off_transfers() {
    for (;;) {
        co_await Sleep{*this};
        Job& place = jobs_[job_read_];
        const Job job = place;
        const std::uint32_t size = whole_blocks(job.size);
        switch (job.kind) {
        case Job::none: continue;
        case Job::send:
            library_.send_to_voices(transfer_channel, machine_.memory(job.a, size), job.address);
            co_await library_.transfer_end(transfer_channel, transfer_waiter_);
            machine_.interruption_point();
            transfer_state_ = Transfer::finished;
            break;
        case Job::receive:
            library_.receive_from_voices(transfer_channel, machine_.memory(job.a, size), job.address);
            co_await library_.transfer_end(transfer_channel, transfer_waiter_);
            machine_.interruption_point();
            transfer_state_ = Transfer::finished;
            break;
        case Job::change_effect: co_await change_effect(job.a, transfer_waiter_); break;
        case Job::refill_stream:
            library_.send_to_voices(transfer_channel, std::span(refill_buffer_).first(size), job.address);
            co_await library_.transfer_end(transfer_channel, transfer_waiter_);
            machine_.interruption_point();
            stream_state_ = Transfer::finished;
            break;
        }
        place.kind = Job::none;
        job_read_ = (job_read_ + 1) % static_cast<std::uint32_t>(jobs_.size());
    }
}

// ---- Streams: a voice plays a loop in sound memory, and the half of the loop that it has left is filled again.

void Driver::init_streams() {
    streams_ = {};
    stream_jobs_ = {};
    stream_state_ = Transfer::idle;
    refilling_ = 0;
    stream_read_ = 0;
    stream_write_ = 0;
}

void Driver::open_stream(const Command& c) {
    const auto a = static_cast<std::uint32_t>(c.a), b = static_cast<std::uint32_t>(c.b), d = static_cast<std::uint32_t>(c.c);
    const std::uint32_t voice = stream_of(a >> 24, "command 24");
    Stream& s = stream(voice);
    s.channels = a >> 16 & 0xFF;
    s.buffer = d & 0xFFFFFF;
    s.buffer_size = (b & 0xFFFF) << 8 | d >> 24;
    s.address = (a & 0xFF) << 16 | b >> 16;
    s.loop_size = a & 0xFF00;
    const std::uint32_t entry = voice_entry(static_cast<std::int32_t>(voice));
    library_.set_address(entry | start_address, s.address);
    // Quirk: these start at full volume at once, but then the envelope falls to a sixteenth in about 30 ms and rises
    // again, before it stays at full volume until the key-off.
    library_.set_register(entry | adsr1, 0x8080);
    library_.set_register(entry | adsr2, 0x808A);
}

void Driver::close_stream(const Command& c) {
    const std::uint32_t voice = stream_of(static_cast<std::uint32_t>(c.a), "command 25");
    // Quirk: the core is forgotten here, so for a voice of core 1 the waiting jobs of core 0's voice are dropped.
    forget_stream_jobs(voice % voices_per_core);
    stream(voice) = {};
}

void Driver::set_stream_volume(const Command& c) {
    for_each_voice(static_cast<std::uint32_t>(c.a), static_cast<std::uint32_t>(c.b), [&](std::uint32_t voice) {
        const std::uint32_t entry = voice_entry(static_cast<std::int32_t>(voice));
        library_.set_register(entry | volume_left, static_cast<std::uint16_t>(static_cast<std::uint32_t>(c.c) >> 16));
        library_.set_register(entry | volume_right, static_cast<std::uint16_t>(c.c));
    });
}

void Driver::set_stream_pitch(const Command& c) {
    const std::int32_t rate = static_cast<std::int32_t>(static_cast<std::uint32_t>(c.c) << 12) / 48000; // from Hz
    for_each_voice(static_cast<std::uint32_t>(c.a), static_cast<std::uint32_t>(c.b), [&](std::uint32_t voice) {
        library_.set_register(voice_entry(static_cast<std::int32_t>(voice)) | pitch, static_cast<std::uint16_t>(rate));
    });
}

// Fills the first half of each loop, then keys the voices on together. The second half follows once they play.
void Driver::play_streams(const Command& c) {
    const auto voices0 = static_cast<std::uint32_t>(c.a), voices1 = static_cast<std::uint32_t>(c.b);
    for_each_voice(voices0, voices1, [&](std::uint32_t voice) {
        const Stream& s = stream(voice);
        add_stream_job({StreamJob::refill, voice, 2, s.channels, s.buffer, s.address, s.loop_size / 2});
    });
    add_stream_job({StreamJob::key_on, voices0, voices1, 0, 0, 0, 0});
}

void Driver::stop_streams(const Command& c) {
    if ((c.a | c.b) == 0) return;
    add_stream_job({StreamJob::key_off, static_cast<std::uint32_t>(c.a), static_cast<std::uint32_t>(c.b), 0, 0, 0, 0});
}

// Quirk: as in add_job, a full queue is not noticed. With 128 waiting jobs it looks empty.
void Driver::add_stream_job(const StreamJob& job) {
    stream_jobs_[stream_write_] = job;
    stream_write_ = (stream_write_ + 1) % static_cast<std::uint32_t>(stream_jobs_.size());
}

void Driver::forget_stream_jobs(std::uint32_t voice) {
    if ((refilling_ & 0xFF) == voice) refilling_ = 0;
    for (StreamJob& job : stream_jobs_) {
        if (job.kind == StreamJob::refill && (job.voice & 0xFF) == voice) job.kind = StreamJob::none;
        // Quirk: a key-on job has one list of voices for each core, and only the one of core 0 is looked at. Voice 32
        // and up (core 1) take bits from it that belong to voice 0 and up, because the processor shifts by voice % 32.
        if (job.kind == StreamJob::key_on) job.voice &= ~(1u << voice % 32);
    }
}

// Orders new data for each stream whose voice has gone into the other half of its loop since the last call.
void Driver::look_at_streams() {
    for (std::uint32_t voice = 0; voice < voice_count; ++voice) {
        Stream& s = stream(voice);
        if (s.playing == 0) continue;
        const std::uint32_t now = library_.get_address(voice_entry(static_cast<std::int32_t>(voice)) | position_now);
        const std::uint32_t half = s.loop_size / 2;
        std::uint32_t refill = s.address;
        // Exactly at the start of a half neither is true, and the voice counts as where it was.
        if (s.address < now && now < s.address + half) {
            s.half = 1;
            refill += half;
        }
        if (s.address + half < now && now < s.address + s.loop_size) s.half = 2;
        if (s.half == s.half_refilled) continue;
        add_stream_job({StreamJob::refill, voice, s.half, s.channels, s.buffer + s.position, refill, half});
        s.half_refilled = s.half;
    }
}

// One job per call, and none while a half is on its way to the chip. So two voices that sound together (a stereo pair)
// need two calls for their data, and one more to be keyed on.
void Driver::work_off_streams() {
    if (stream_state_ == Transfer::running) return;
    for (;;) {
        if (stream_state_ == Transfer::finished) stream_state_ = Transfer::idle;
        if (refilling_ != 0) count_refill();
        refilling_ = 0;
        if (stream_write_ == stream_read_) return;
        StreamJob& place = stream_jobs_[stream_read_];
        const StreamJob job = place;
        switch (job.kind) {
        case StreamJob::none: break;
        case StreamJob::refill: refill_stream(job); break;
        case StreamJob::key_on: key_on_streams(job); break;
        case StreamJob::key_off: key_off_streams(job); break;
        }
        place.kind = StreamJob::none;
        stream_read_ = (stream_read_ + 1) % static_cast<std::uint32_t>(stream_jobs_.size());
        if (job.kind != StreamJob::none) return;
    }
}

// The voices of a stereo pair share one buffer, so each moves on by the data of both.
void Driver::count_refill() {
    Stream& s = stream(refilling_ & 0xFF);
    s.position += s.loop_size / 2 * s.channels;
    if (s.position != 0 && s.buffer_size != 0) s.position %= s.buffer_size;
}

// Takes one channel out of the buffer, where the channels lie in turn, and sends it to the chip.
void Driver::refill_stream(const StreamJob& job) {
    if (job.channels == 0) return; // the original prints a message
    const std::uint32_t part = interleave_block / job.channels;
    const std::uint32_t parts = job.size / part;
    if (job.size > refill_buffer_.size())
        throw std::runtime_error("a stream with a loop of more than 0x8000 bytes: the original writes past its buffer");
    for (std::uint32_t i = 0; i < parts; ++i)
        std::ranges::copy(machine_.memory(job.source + i * interleave_block, part),
                          refill_buffer_.begin() + static_cast<std::ptrdiff_t>(i * part));

    // The flags of the first and last ADPCM block make the voice go round: the loop starts with the first half and ends
    // with the last block of the second, and the end of the first half does nothing.
    if (job.half != 1 && job.half != 2) return;
    if (job.size >= 0x10) {
        refill_buffer_[1] = job.half == 1 ? 2 : 6;
        refill_buffer_[job.size - 0x10 + 1] = job.half == 1 ? 3 : 2;
    }
    add_job({Job::refill_stream, 0, job.address, job.size});
    stream_state_ = Transfer::running;
    refilling_ = job.voice | 0x10000;
}

void Driver::key_on_streams(const StreamJob& job) {
    if (job.voice != 0) library_.set_voices(start_voices, job.voice);
    if (job.half != 0) library_.set_voices(start_voices | 1, job.half);
    for_each_voice(job.voice, job.half, [&](std::uint32_t voice) {
        stream(voice).playing = 2;
        stream(voice).half = 0;
        stream(voice).half_refilled = 0;
    });
}

void Driver::key_off_streams(const StreamJob& job) {
    if (job.voice != 0) library_.set_voices(end_voices, job.voice);
    if (job.half != 0) library_.set_voices(end_voices | 1, job.half);
    for_each_voice(job.voice, job.half, [&](std::uint32_t voice) {
        forget_stream_jobs(voice);
        stream(voice).playing = 0;
        stream(voice).half = 0;
        stream(voice).half_refilled = 0;
        stream(voice).position = 0;
    });
}

// ---- Sound input: plain samples that core 0 plays without a voice. Two halves of a small buffer go to the chip in turn.

void Driver::init_input() {
    std::ranges::fill(input_buffer_, std::uint8_t{0});
    input_ = {};
    library_.set_register(input_channel | input_left, 0);
    library_.set_register(input_channel | input_right, 0);
    library_.send_to_input(input_channel, input_buffer_, false);
}

void Driver::start_input(const Command& c) {
    // The input may be running already. Then its interrupt uses these variables while they change, so the order counts.
    const auto set = [this](auto& variable, auto value) {
        machine_.interruption_point();
        variable = value;
    };
    set(input_.buffer, static_cast<std::uint32_t>(c.a));
    set(input_.buffer_size, c.b);
    set(input_.position, 0);
    machine_.interruption_point();
    std::ranges::copy(machine_.memory(input_.buffer, input_half * 2), input_buffer_.begin());
    set(input_.first_block, true);
    library_.set_register(input_channel | input_left, input_.volume_left);
    library_.set_register(input_channel | input_right, input_.volume_right);
    library_.send_to_input(input_channel, input_buffer_, true);
    library_.set_transfer_handler(input_channel, [this](unsigned channel) { refill_input(channel); });
    set(input_.first_block, true); // Quirk: once more. If the input was running already, it skips a block here.
}

void Driver::stop_input() {
    library_.set_transfer_handler(input_channel, nullptr);
    library_.set_register(input_channel | input_left, 0);
    library_.set_register(input_channel | input_right, 0);
    library_.stop_input(input_channel);
}

// Runs when a half was sent and the other one is on its way.
void Driver::refill_input(unsigned channel) {
    const bool second_on_its_way = library_.block_transfer_status(channel) & Libsd::second_half;
    input_.position += static_cast<std::int32_t>(input_.first_block ? input_half * 2 : input_half);
    input_.first_block = false;
    if (input_.position >= input_.buffer_size) input_.position = 0;
    const auto from = machine_.memory(input_.buffer + static_cast<std::uint32_t>(input_.position), input_half);
    std::ranges::copy(from, input_buffer_.begin() + static_cast<std::ptrdiff_t>(second_on_its_way ? 0 : input_half));
}

void Driver::set_input_volume(const Command& c) {
    input_.volume_left = static_cast<std::uint16_t>(c.a);
    input_.volume_right = static_cast<std::uint16_t>(c.b);
    library_.set_register(input_channel | input_left, input_.volume_left);
    library_.set_register(input_channel | input_right, input_.volume_right);
}

// Whether the input goes to core 0's dry mix (0) or to its dry mix and its effect (1).
void Driver::set_input_effect(const Command& c) {
    if (c.a != 0 && c.a != 1) return;
    library_.set_register(mixer, c.a == 0 ? 0xFFC0 : 0xFFF0);
    library_.set_register(mixer | 1, c.a == 0 ? 0xFFCC : 0xFFFC);
}

} // namespace sound
