#include "hardware.h"

#include "clock.h"
#include "faults.h"
#include "graphics.h"
#include "instruction.h"
#include "kernel.h"
#include "log.h"
#include "loops.h"
#include "sif.h"
#include "timers.h"

#include "oddities.h" // common/

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <stdexcept>

namespace ae3 {

Hardware hardware;
Clock console_time;

namespace {

constexpr std::uint64_t access_time = 64; // an access to a register takes about 30 cycles of the bus
constexpr std::uint32_t vertical_blank_start = 2, vertical_blank_end = 3, first_timer = 9; // causes of interrupts
constexpr std::uint32_t graphics_interrupt = 0;
// CSR: events in the lowest 5 bits; which of the two fields is shown; an empty FIFO; the version of the chip
constexpr std::uint64_t signal_event = 1 << 0, finish_event = 1 << 1, vertical_sync = 1 << 3, events = 0x1F, second_field = 1 << 13, graphics_chip = 0x551B4000;

struct Name {
    Address address;
    const char *name;
};
constexpr Name names[] = {
    {0x10002000, "IPU_CMD"},    {0x10002010, "IPU_CTRL"},  {0x10002020, "IPU_BP"},     {0x10002030, "IPU_TOP"},
    {0x10003000, "GIF_CTRL"},   {0x10003010, "GIF_MODE"},  {0x10003020, "GIF_STAT"},   {0x10003800, "VIF0_STAT"},
    {0x10003810, "VIF0_FBRST"}, {0x10003820, "VIF0_ERR"},  {0x10003C00, "VIF1_STAT"},  {0x10003C10, "VIF1_FBRST"},
    {0x10003C20, "VIF1_ERR"},   {0x10003C30, "VIF1_MARK"}, {0x10004000, "VIF0_FIFO"},  {0x10005000, "VIF1_FIFO"},
    {0x10006000, "GIF_FIFO"},   {0x10007000, "IPU_out_FIFO"}, {0x10007010, "IPU_in_FIFO"}, {0x1000E000, "D_CTRL"},
    {0x1000E010, "D_STAT"},     {0x1000E020, "D_PCR"},     {0x1000E030, "D_SQWC"},     {0x1000E040, "D_RBSR"},
    {0x1000E050, "D_RBOR"},     {0x1000E060, "D_STADR"},   {0x1000F000, "I_STAT"},     {0x1000F010, "I_MASK"},
    {0x1000F200, "SB_MSCOM"},   {0x1000F210, "SB_SMCOM"},  {0x1000F220, "SB_MSFLG"},   {0x1000F230, "SB_SMFLG"},
    {0x1000F520, "D_ENABLER"},  {0x1000F590, "D_ENABLEW"}, {0x12000000, "GS_PMODE"},   {0x12000010, "GS_SMODE1"},
    {0x12000020, "GS_SMODE2"},  {0x12000030, "GS_SRFSH"},  {0x12000040, "GS_SYNCH1"},  {0x12000050, "GS_SYNCH2"},
    {0x12000060, "GS_SYNCV"},   {0x12000070, "GS_DISPFB1"}, {0x12000080, "GS_DISPLAY1"}, {0x12000090, "GS_DISPFB2"},
    {0x120000A0, "GS_DISPLAY2"}, {0x120000B0, "GS_EXTBUF"}, {0x120000C0, "GS_EXTDATA"}, {0x120000D0, "GS_EXTWRITE"},
    {0x120000E0, "GS_BGCOLOR"}, {0x12001000, "GS_CSR"},    {0x12001010, "GS_IMR"},     {0x12001040, "GS_BUSDIR"},
    {0x12001080, "GS_SIGLBLID"},
};

Timer timers[4];

bool timer_register(Address a) { return a >= 0x10000000 && a < 0x10002000 && (a & 0x7FF) < 0x40; }

// The registers of a DMA channel: which one, or -1
int channel_of(Address a)
{
    static constexpr int first[] = {0, 1, 2, 3, 5, 8}, there[] = {1, 1, 1, 2, 3, 2}; // in each 4 KB from 0x10008000 on
    if (a < 0x10008000 || a >= 0x1000E000)
        return -1;
    const Address block = (a - 0x10008000) >> 12, inside = (a & 0xFFF) >> 10;
    return static_cast<int>(inside) < there[block] && (a & 0x3FF) <= 0x80 ? first[block] + static_cast<int>(inside) : -1;
}

} // namespace

std::string Hardware::name(Address address)
{
    char text[40];
    const Address start = address & ~0xFu;
    for (const Name &n : names)
        if (n.address == start)
            return n.name;
    if (timer_register(address)) {
        static constexpr const char *parts[] = {"COUNT", "MODE", "COMP", "HOLD"};
        std::snprintf(text, sizeof text, "T%u_%s", (address >> 11) & 3, parts[(address >> 4) & 3]);
        return text;
    }
    if (const int channel = channel_of(address); channel >= 0) {
        static constexpr const char *parts[] = {"CHCR", "MADR", "QWC", "TADR", "ASR0", "ASR1", "?", "?", "SADR"};
        std::snprintf(text, sizeof text, "D%d_%s", channel, parts[(address & 0x3FF) >> 4]);
        return text;
    }
    std::snprintf(text, sizeof text, "register %08X", address);
    return text;
}

void Hardware::set_picture_mode(PictureMode mode)
{
    if (mode.standard != static_cast<std::uint32_t>(PictureClock::standard())) // the console changes to it. The game never asks, and its picture goes on here
        odd("asks for the picture mode " + std::to_string(mode.standard) + ", which is not there yet");
    mode_ = mode;
    tell("Picture: %s, %s, %s", PictureClock::standard() == PictureClock::Standard::pal ? "PAL" : "NTSC", mode.interlaced ? "interlaced" : "not interlaced",
         mode.whole_frames ? "a picture for each field" : "a picture for two fields");
}

void Hardware::happens(std::uint64_t event) // the interrupt comes when the bit is set, not while it is
{
    if (!(graphics_status_ & event) && !(graphics_mask_ >> 8 & event))
        raise(graphics_interrupt);
    graphics_status_ |= event;
}

void Hardware::take_messages()
{
    for (const auto &[number, value] : graphics.take_messages()) {
        const std::uint64_t mask = value >> 32, bits = value & mask;
        if (number == Graphics::signal)
            labels_ = (labels_ & ~mask) | bits;
        else if (number == Graphics::label)
            labels_ = (labels_ & ~(mask << 32)) | bits << 32;
        if (number != Graphics::label)
            happens(number == Graphics::signal ? signal_event : finish_event);
    }
}

bool Hardware::allow_interrupt(bool dma, std::uint32_t number, bool allowed)
{
    std::uint32_t &mask = dma ? dma_status_ : interrupt_mask_;
    const std::uint32_t bit = dma ? 0x10000u << number : 1u << number;
    if (number > 15 || !(mask & bit) == !allowed)
        return false;
    mask ^= bit;
    return true;
}

void Hardware::run_to(std::uint64_t cycle)
{
    for (std::uint32_t i = 0; i < 4; i++)
        if (timers[i].run_to(cycle))
            raise(first_timer + i);
    while (true) {
        const std::uint64_t next = blank_ends_ ? PictureClock::field_start(field_ + 1) : PictureClock::field_start(field_) + PictureClock::blank();
        if (next > cycle)
            break;
        blank_ends_ = !blank_ends_;
        if (blank_ends_) {
            raise(vertical_blank_end);
        } else {
            field_++;
            published_field_.store(field_, std::memory_order_relaxed);
            publish_log_time();
            happens(vertical_sync);
            raise(vertical_blank_start);
            sif.pass_sound_on();
            kernel.look_at_first_thread();
            if (field_starts_)
                field_starts_();
            if (field_ == last_field_)
                throw std::runtime_error("this is the field at which the run was to end");
        }
    }
    dma_status_ |= dma_.run_to(cycle);
    sif.run_to(cycle);
}

std::uint64_t Hardware::next_event() const
{
    std::uint64_t next = blank_ends_ ? PictureClock::field_start(field_ + 1) : PictureClock::field_start(field_) + PictureClock::blank();
    for (const Timer &t : timers)
        next = std::min(next, t.next_event());
    return std::min({next, dma_.next_event(), sif.next_event()});
}

std::uint64_t Hardware::value(Address a)
{
    if (timer_register(a)) {
        return timers[(a >> 11) & 3].read((a >> 4) & 3);
    }
    if (ipu::Chip::has(a))
        return movies_.read(a) | std::uint64_t{movies_.read(a + 4)} << 32;
    if (const int channel = channel_of(a); channel >= 0)
        return dma_.read(static_cast<std::uint32_t>(channel), (a & 0x3FF) >> 4);
    switch (a) {
    case 0x1000F000: return interrupts_;
    case 0x1000F010: return interrupt_mask_;
    case 0x1000E010: return dma_status_;
    case 0x1000E000: case 0x1000E020: case 0x1000E030: case 0x1000E040: case 0x1000E050: case 0x1000E060: return dma_.read_common(a & 0xFF);
    case 0x1000F520: return dma_.enabled();
    case 0x10003020: return 0; // GIF_STAT: idle, because every transfer is carried out at once
    case 0x10003C00: return dma_.vif1_status(); // idle as well, unless a list waits for the processor
    case 0x10003C30: return dma_.mark();
    case 0x12001000: return graphics_chip | graphics_status_ | (field_ & 1 ? second_field : 0);
    case 0x12001080: return labels_;
    case 0x1000F130: return 0; // the serial line: ready for the next letter (bit 15: busy)
    case 0x1000F180: return 0; // and the place for it, which can only be written
    default: // what the console gives for a register that is not modelled here is not known in general
        odd("reads " + name(a) + ", which is not there yet");
        return 0;
    }
}

// A console has a serial line inside, for the people who repair it. Sony's kernel library writes its messages there (kprintf), and nobody listens.
void Hardware::serial_letter(char letter)
{
    if (letter == '\n' || serial_line_.size() == 200) {
        if (!serial_line_.empty())
            tell("The game says on the serial line: %s", serial_line_.c_str());
        serial_line_.clear();
    }
    if (static_cast<unsigned char>(letter) >= ' ')
        serial_line_ += letter;
}

void Hardware::set(Address a, std::uint64_t v)
{
    const auto word = static_cast<std::uint32_t>(v);
    if (timer_register(a)) {
        timers[(a >> 11) & 3].write((a >> 4) & 3, word, console_time.now());
        return;
    }
    if (ipu::Chip::has(a)) {
        movies_.write(a, word);
        return take_movie_interrupts();
    }
    if (const int channel = channel_of(a); channel >= 0)
        return dma_.write(static_cast<std::uint32_t>(channel), (a & 0x3FF) >> 4, word);
    if (a >= 0x12000000 && a <= 0x120000E0) {
        picture_[(a & 0xFF) >> 4] = v;
        return;
    }
    switch (a) {
    case 0x1000E000: case 0x1000E020: case 0x1000E030: case 0x1000E040: case 0x1000E050: case 0x1000E060: return dma_.write_common(a & 0xFF, word);
    case 0x1000F590: return dma_.hold(word & 0x10000);
    // Stopping a transfer comes too late here, because each one is carried out at the moment it starts. So the program sees one that has ended.
    case 0x10003000: // GIF_CTRL: 1 starts it again, and it is never in the middle of something; 8 stops it
        if (word & ~1u)
            odd("stops the transfers to the GS (GIF_CTRL), which is not there yet");
        return;
    case 0x10003010: // GIF_MODE: 1 holds channel 2 back; 4 lets others go first, which makes no difference here
        if (word & 1)
            odd("holds DMA channel 2 back (GIF_MODE), which is not there yet");
        return;
    case 0x10003C00: { // VIF1_STAT: only the direction can be written, and the console ignores the rest
        constexpr std::uint32_t direction = 0x800000;
        if (word & ~direction)
            odd("writes a value to VIF1_STAT that is not known");
        return graphics.turn((word & direction) != 0);
    }
    case 0x12001040: // GS_BUSDIR: the same for the way of the GS to the bus. The direction of VIF1 decides here
        if (v > 1)
            odd("writes a value to GS_BUSDIR that is not known");
        return;
    case 0x1000F180: return serial_letter(static_cast<char>(word));
    case 0x10003C20: return; // VIF1_ERR: what is done about mistakes in a list; here the rest of the list is left out
    case 0x10003C10: // VIF1_FBRST: 1 starts VIF1 again, 8 lets it go on after an interrupt, 2 and 4 stop it
        if (word & 6)
            odd("stops VIF1 in the middle of a list (VIF1_FBRST), which is not there yet");
        if (word & 1)
            dma_.reset_vif1();
        if (word & 8)
            dma_.go_on_after_interrupt();
        return;
    case 0x10003C30: return dma_.set_mark(word);
    case 0x12001000: // CSR: a set bit takes the event back; 8 and 9 reset the chip
        graphics_status_ &= ~(v & events);
        if (v & 0x200)
            graphics_status_ = 0;
        return;
    case 0x12001010: graphics_mask_ = v; return;
    case 0x12001080: labels_ = v; return;
    case 0x1000F000: interrupts_ &= ~word; return;       // a set bit takes the request back
    case 0x1000F010: interrupt_mask_ ^= word & 0x7FFF; return; // a set bit changes the mask
    case 0x1000E010: // both at once
        dma_status_ &= ~(word & 0xFFFF);
        dma_status_ ^= word & 0x63FF0000;
        return;
    default: { // for a register that is not modelled here: nothing happens
        char text[40];
        std::snprintf(text, sizeof text, "%llX", static_cast<unsigned long long>(v));
        odd("writes " + std::string(text) + " to " + name(a) + ", which is not there yet");
    }
    }
}

// Registers are 32 or 64 bits wide and lie 16 bytes apart. A wider access gets zeros for the rest.
void Hardware::read(Address address, void *to, std::uint32_t size)
{
    run_to(console_time.now());
    std::memset(to, 0, size);
    if ((address & ~0xFu) == 0x10007000 && size >= 8) { // the FIFO behind the picture chip, the lower half first
        if ((address & 0xF) == 0) {
            const auto quadword = movies_.pop();
            if (!quadword) // the console's processor waits for it, and nothing here would bring it
                odd("reads a picture that is not there yet");
            movie_data_ = quadword.value_or(std::array<std::uint8_t, 16>{});
            halfway_ = size == 8;
        }
        std::memcpy(to, movie_data_.data() + (address & 8), size);
        return take_movie_interrupts();
    }
    if ((address & ~0xFu) == 0x10005000 && size >= 8) { // the FIFO of VIF1, turned round: a picture from the GS
        if ((address & 0xF) == 0) {
            if (!graphics.turned())
                odd("reads VIF1_FIFO without turning VIF1 round");
            graphics.read_picture(picture_data_.data(), 16);
            halfway_ = size == 8;
        }
        std::memcpy(to, picture_data_.data() + (address & 8), size);
        return;
    }
    const std::uint32_t inside = address & 0xF;
    const std::uint64_t v = inside < 8 ? value(address & ~0xFu) >> (inside * 8) : 0;
    std::memcpy(to, &v, std::min(size, 8u));
}

// A loop that waits reads the same register with the same result, again and again, without using another one in between. Each time takes
// twice as long as the one before, up to the next event: before that, nothing can change. So a wait of a whole picture takes 16
// accesses, and code that only happens to read a register a few times loses some millionths of a second.
//
// Sony's library counts its rounds in such loops, 0x1000000 at the most (sceGsSyncPath, WaitDma, sceGsExecStoreImage). Then it says so and goes on without what
// it has waited for. On the console that takes some seconds. So after ten seconds of the console's time a player's game goes on reading without a leap in the time, and
// after some seconds of this PC the library gives up as it does there. Whoever reads for longer than that would do so for ever.
void Hardware::shorten_waiting(Address address)
{
    constexpr Address dma_status = 0x1000E010, dma_channels = 0x1000E020;
    if (address == dma_channels) // D_PCR, which only the program changes: a wait for the DMA controller reads it beside D_STAT
        return;
    const auto waits = [&] { return "has read " + name(address) + " for ten seconds, and it does not change"; };
    if (still_reads_) {
        constexpr std::uint32_t rounds_of_the_library = 0x1100000;
        if (kernel.in_interrupt())
            return;
        if (kernel.still_waits(address)) {
            if (++still_reads_ > rounds_of_the_library)
                throw std::runtime_error(waits());
            return;
        }
        still_reads_ = 0;
    }
    const std::uint64_t now = value(address & ~0xFu);
    repeated_ = address == last_address_ && now == last_value_ ? std::min(repeated_ + 1, 40u) : 0;
    last_address_ = address;
    last_value_ = now;
    const std::uint32_t wanted = dma_.read_common(dma_channels & 0xFF) & 0x3FF;
    if (repeated_ && address == dma_status && (dma_status_ & wanted) != wanted) // it waits for a channel, and nothing but an event changes that
        console_time.go_to(next_event());
    else if (repeated_)
        console_time.go_to(std::min(next_event(), console_time.now() + (access_time << repeated_)));
    if (kernel.waits_too_long(address, now)) { // the register and not the instruction: a compiler can have made two rounds of the loop into one
        odd(waits());
        still_reads_ = 1;
    }
}

// The FIFOs take 16 bytes at a time. The compiler may write them in two halves, in any order.
void Hardware::write_fifo(Address address, const void *from, std::uint32_t size)
{
    const Address start = address & ~0xFu;
    const std::uint32_t inside = address & 0xF;
    if (size == 16) {
        std::memcpy(fifo_.data(), from, 16);
    } else if (size == 8 && inside % 8 == 0 && (!fifo_half_ || fifo_half_ == (start | (8 - inside)))) {
        std::memcpy(fifo_.data() + inside, from, 8);
        if (!fifo_half_) {
            fifo_half_ = address;
            halfway_ = true;
            return;
        }
    } else { // what the console makes of it is not known
        return odd("writes a part of 16 bytes to " + name(address));
    }
    fifo_half_ = 0;
    switch (start) {
    case 0x10005000:
        graphics.write_list(fifo_);
        return take_messages();
    case 0x10006000:
        graphics.write_packets(fifo_);
        return take_messages();
    case 0x10007010:
        movies_.push(fifo_);
        return take_movie_interrupts();
    default: odd("writes to " + name(address) + ", which is not there yet");
    }
}

void Hardware::write(Address address, const void *from, std::uint32_t size)
{
    run_to(console_time.now());
    if (address >= 0x10004000 && address < 0x10008000) // a FIFO
        return write_fifo(address, from, size);
    // Where the original reads a register, changes some bits and writes it back, the compiler may touch only the bytes that change.
    const std::uint32_t inside = address & 0xF;
    std::uint64_t v = size < 4 || inside ? value(address & ~0xFu) : 0;
    if (inside + size <= 8)
        std::memcpy(reinterpret_cast<std::uint8_t *>(&v) + inside, from, size);
    else if (inside == 0)
        std::memcpy(&v, from, 8);
    else
        return odd("writes behind " + name(address)); // where nothing is
    set(address & ~0xFu, v);
}

void Hardware::extra_model(bool on)
{
    extra_thread_ = on ? kernel.current_thread() : -1;
    extra_budget_ = on ? 1024 : 0;
}

bool Hardware::extra_scratchpad() const
{
    return extra_budget_ && !kernel.in_interrupt() && kernel.current_thread() == extra_thread_;
}

// False: the game has stopped.
bool Hardware::access(GameCall &call, Place &place, Address address, bool writes)
{
    auto &registers = *at<Interrupted>(call.integers[0]);
    // D_STAT and D_PCR are the two halves of the COP0 ready check.
    // Never stall a real wait indefinitely, even for a modified drawing routine.
    const bool extra = hardware.extra_scratchpad() &&
        (address == 0x1000e010 || address == 0x1000e020 || (address >= 0x1000d000 && address < 0x1000d500)) &&
        --hardware.extra_budget_;
    if (!extra) {
        hardware.accesses_++;
        console_time.spend(access_time);
    }
    try {
        carry_out(place, registers, at<Vector>(call.integers[1]),
                  [address](void *to, std::uint32_t size) { hardware.read(address, to, size); },
                  [address](const void *from, std::uint32_t size) { hardware.write(address, from, size); });
        if (extra) return true;
        if (writes)
            hardware.last_address_ = 0; // no waiting any more
        else
            hardware.shorten_waiting(address);
        return true;
    } catch (const std::runtime_error &problem) {
        stop_interrupted(call, writes ? Fault::Kind::write : Fault::Kind::read, problem.what());
        return false;
    }
}

void Hardware::enter_replaced(GameCall &call)
{
    Place &place = replaced_place();
    Address address = place.fixed & 0x1FFFFFFF;
    if (place.base) {
        const auto pointer = static_cast<Address>(at<const Interrupted>(call.integers[0])->*place.base);
        if (!is_hardware(pointer))
            return restore(place); // rip has not moved: the processor carries it out now, and what is wrong with the pointer comes up there
        address = pointer & 0x1FFFFFFF;
        hardware.uses_[{place.address, address}]++; // one test waits for several channels
    } else {
        place.uses++;
    }
    hardware.halfway_ = false;
    if (access(call, place, address, place.instruction.stores) && !hardware.halfway_)
        kernel.go_on(call, false);
}

void Hardware::enter(GameCall &call)
{
    constexpr std::uint64_t often = 16; // replacing an instruction is worth it from here on
    const HardwareAccess access_now = hardware_access();
    auto &registers = *at<Interrupted>(call.integers[0]);
    hardware.halfway_ = false;
    if (access_now.address) {
        const auto where = static_cast<Address>(registers.rip);
        Place *place = place_of(where);
        if (!place)
            return stop_interrupted(call, access_now.writes ? Fault::Kind::write : Fault::Kind::read,
                                    "uses " + name(access_now.address) + " with an instruction that is not known here");
        if (++hardware.uses_[{where, access_now.address}] == often)
            replace(*place);
        if (!access(call, *place, access_now.address, access_now.writes))
            return;
    } else { // a loop that waits for an interrupt
        if (kernel.in_interrupt())
            return stop_interrupted(call, Fault::Kind::service, "waits in an interrupt handler for something that only another interrupt could change");
        if (kernel.waits_too_long(registers.rip, writes_on_the_way()))
            return stop_interrupted(call, Fault::Kind::service, "has waited here for ten seconds, and nothing has changed what it waits for");
        console_time.go_to(hardware.next_event());
        follow_again(registers);
    }
    if (hardware.halfway_)
        return; // on the console, one instruction moves all 16 bytes
    kernel.go_on(call, false);
}

void Hardware::install()
{
    // The chip wants main memory from address 0 on: the second view, which has the first megabyte missing as well.
    movies_.set_memory({{at(ram_second.start - ram.start), ram.end}, {at(scratchpad.start), scratchpad.size()}});
    on_hardware(enter);
    on_replaced(enter_replaced);
}

void Hardware::take_movie_interrupts()
{
    const unsigned raised = movies_.take_interrupts();
    if (raised & ipu::command_ended)
        raise(8);
    if (raised & ipu::from_chip_ended)
        raise_dma(Dma::from_ipu);
    if (raised & ipu::to_chip_ended)
        raise_dma(Dma::to_ipu);
}

std::vector<Hardware::Use> Hardware::uses() const
{
    std::vector<Use> result;
    for (const auto &[where, count] : uses_)
        result.push_back({where.first, where.second, count});
    for (Use &use : result)
        for (const Place *place : places())
            if (place->address == use.instruction)
                use.count += place->uses;
    std::stable_sort(result.begin(), result.end(), [](const Use &a, const Use &b) { return a.count > b.count; });
    return result;
}

} // namespace ae3
