#include "kernel.h"

#include "clock.h"
#include "faults.h"
#include "hardware.h"
#include "log.h"

#include "oddities.h" // common/

#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace ae3 {

Kernel kernel;

namespace {

constexpr std::uint32_t interrupts_allowed = 0x10001; // Status: IE and EIE
constexpr std::uint64_t longest_wait = 10 * Clock::cycles_per_second; // the disc and the memory card need some seconds
constexpr std::uint32_t own_registers_at = 616, state_size = 720; // in ee_state (game/ee/ee_state.h)

// As in the kernel's calls, all words of 4 bytes
struct ThreadParameters {
    std::int32_t status;
    Address function, stack;
    std::uint32_t stack_size;
    Address global;
    std::int32_t first_priority, priority;
    std::uint32_t attributes, option;
    std::int32_t wait, wait_for, wakeups;
};
struct SemaphoreParameters {
    std::int32_t count, most, first, waiting;
    std::uint32_t attributes, option;
};

// Compiled code needs more room than on the PS2: whole registers of 8 bytes, and vectors that are kept in memory.
constexpr std::uint32_t least_stack = 0x40000;

std::uint32_t stack_for(std::uint32_t wanted) { return std::max(least_stack, wanted * 2); }

// The function of a thread or of a handler. A mod can have made it, and its functions have no address on the PS2.
std::string name_of(Address function, const GameMap &map)
{
    const Function *const of_a_mod = mods_range.contains(function) ? map.containing(function) : nullptr;
    return of_a_mod ? of_a_mod->name + " (" + of_a_mod->source + ")" : map.describe_start(function);
}

} // namespace

void Kernel::install(const GameMap &map)
{
    map_ = &map;
    const auto state = std::find_if(map.symbols.begin(), map.symbols.end(), [](const auto &s) { return s.name == "ee_state"; });
    if (state == map.symbols.end())
        throw std::runtime_error("The game image has no ee_state, the registers that belong to a thread.");
    if (state->size != state_size)
        throw std::runtime_error("The game image has another ee_state than this program knows: " + std::to_string(state->size) + " bytes.");
    own_registers_ = at(state->start + own_registers_at);
    for (std::int32_t i = 1; i < thread_count; i++) { // 0 is the thread that runs when no other can: there is nothing to run here
        threads_[static_cast<std::size_t>(i)].id = i;
        free_threads_.push_back(i);
    }
    for (std::int32_t i = semaphore_count; i--;)
        free_semaphores_.push_back(i);
    thread_ends_ = add_entry([](GameCall &call) { // the function of a thread has returned: _root of the start-up code calls ExitThread
        kernel.exit_thread(false);
        kernel.go_on(call, true);
    });
    step_ends_ = add_entry([](GameCall &call) { kernel.next_step(call); });
}

// ---- Threads

Thread *Kernel::find(std::int32_t id)
{
    if (id < 0 || id >= thread_count || threads_[static_cast<std::size_t>(id)].status == Thread::unused)
        return nullptr;
    return &threads_[static_cast<std::size_t>(id)];
}

void Kernel::make_ready(Thread &thread)
{
    thread.status = Thread::ready;
    ready_[static_cast<std::size_t>(thread.priority)].push_back(thread.id);
}

void Kernel::leave_queue(Thread &thread)
{
    std::erase(ready_[static_cast<std::size_t>(thread.priority)], thread.id);
}

void Kernel::stop_waiting(Thread &thread, std::int64_t result)
{
    thread.goes_on->rax = static_cast<std::uint64_t>(result);
    thread.wait = Thread::nothing;
    thread.wait_for = 0;
    if (thread.status == Thread::waiting_suspended)
        thread.status = Thread::suspended;
    else
        make_ready(thread);
}

std::int32_t Kernel::create_thread(Address parameters)
{
    const auto &p = *at<const ThreadParameters>(parameters);
    if (free_threads_.empty() || p.first_priority < 0 || p.first_priority >= priority_count)
        return -1;
    Thread &t = threads_[static_cast<std::size_t>(free_threads_.front())];
    free_threads_.pop_front();
    t = {.id = t.id, .status = Thread::dormant, .first_priority = p.first_priority, .priority = p.first_priority,
         .function = p.function, .stack = p.stack, .stack_size = p.stack_size, .global = p.global, .attributes = p.attributes,
         .option = p.option};
    tell("Thread %d is made: %s, priority %d", t.id, name_of(p.function, *map_).c_str(), p.first_priority);
    return t.id;
}

std::int32_t Kernel::start_thread(std::int32_t id, std::uint64_t argument)
{
    Thread *t = find(id);
    if (!t || t->status != Thread::dormant || t->id == current_)
        return -1;
    const std::uint32_t size = stack_for(t->stack_size);
    const auto fits = std::find_if(free_stacks_.begin(), free_stacks_.end(), [&](const GameStack *s) {
        return reinterpret_cast<std::uint64_t>(s) - s->bottom >= size;
    });
    if (fits != free_stacks_.end()) {
        t->game_stack = *fits;
        free_stacks_.erase(fits);
    } else {
        t->game_stack = &make_stack(size);
    }
    t->goes_on = &prepare_call(*t->game_stack, t->function, {argument}, thread_ends_);
    t->registers = {};
    *reinterpret_cast<std::uint32_t *>(t->registers.data() + 40) = interrupts_allowed;
    make_ready(*t);
    return id;
}

void Kernel::end_thread(Thread &t)
{
    if (t.status == Thread::running || t.status == Thread::ready)
        leave_queue(t);
    if (t.wait == Thread::semaphore)
        std::erase(semaphores_[static_cast<std::size_t>(t.wait_for)].waiting, t.id);
    t.status = Thread::dormant;
    t.wait = Thread::nothing;
    t.wait_for = t.wakeups = 0;
    t.priority = t.first_priority;
    t.goes_on = nullptr;
    if (t.game_stack)
        free_stacks_.push_back(t.game_stack);
    t.game_stack = nullptr;
}

std::int32_t Kernel::delete_thread(std::int32_t id)
{
    Thread *t = find(id);
    if (!t || t->status != Thread::dormant || t->id == current_)
        return -1;
    t->status = Thread::unused;
    free_threads_.push_back(id);
    return id;
}

std::int32_t Kernel::terminate_thread(std::int32_t id)
{
    Thread *t = find(id);
    if (!t || t->id == current_ || t->status == Thread::dormant)
        return -1;
    end_thread(*t);
    return id;
}

void Kernel::exit_thread(bool deletes)
{
    Thread &t = threads_[static_cast<std::size_t>(current_)];
    tell("Thread %d ends", t.id);
    end_thread(t);
    current_ = 0;
    if (deletes)
        delete_thread(t.id);
}

std::int32_t Kernel::change_priority(std::int32_t id, std::int32_t priority)
{
    Thread *t = find(id ? id : current_);
    if (!t || t->status == Thread::dormant || priority < 0 || priority >= priority_count)
        return -1;
    const std::int32_t before = t->priority;
    const bool queued = t->status == Thread::running || t->status == Thread::ready;
    if (queued)
        leave_queue(*t);
    t->priority = priority;
    if (queued)
        ready_[static_cast<std::size_t>(priority)].push_back(t->id);
    return before;
}

std::int32_t Kernel::rotate_ready_queue(std::int32_t priority)
{
    if (priority < 0 || priority >= priority_count)
        return -1;
    auto &queue = ready_[static_cast<std::size_t>(priority)];
    if (!queue.empty())
        std::rotate(queue.begin(), queue.begin() + 1, queue.end());
    return priority;
}

std::int32_t Kernel::release_wait(std::int32_t id)
{
    Thread *t = find(id);
    if (!t || t->id == current_ || t->wait == Thread::nothing)
        return -1;
    if (t->wait == Thread::semaphore)
        std::erase(semaphores_[static_cast<std::size_t>(t->wait_for)].waiting, t->id);
    stop_waiting(*t, -1);
    return id;
}

std::int32_t Kernel::refer_thread(std::int32_t id, Address to)
{
    if (id < 0 || id >= thread_count)
        return -1;
    const Thread *t = &threads_[static_cast<std::size_t>(id ? id : current_)]; // also one that does not exist: its status is 0
    if (to)
        *at<ThreadParameters>(to) = {t->status, t->function, t->stack, t->stack_size, t->global, t->first_priority, t->priority,
                                     t->attributes, t->option, t->wait, t->wait_for, t->wakeups};
    return t->status;
}

std::int32_t Kernel::sleep_thread()
{
    Thread &t = threads_[static_cast<std::size_t>(current_)];
    if (t.wakeups > 0) {
        t.wakeups--;
        return t.id;
    }
    leave_queue(t);
    t.status = Thread::waiting;
    t.wait = Thread::sleep;
    return t.id;
}

std::int32_t Kernel::wake_thread(std::int32_t id)
{
    Thread *t = find(id);
    if (!t || t->id == current_ || t->status == Thread::dormant)
        return -1;
    if (t->wait == Thread::sleep)
        stop_waiting(*t, t->id);
    else
        t->wakeups++;
    return id;
}

std::int32_t Kernel::cancel_wakeups(std::int32_t id)
{
    Thread *t = find(id ? id : current_);
    if (!t || t->status == Thread::dormant)
        return -1;
    return std::exchange(t->wakeups, 0);
}

std::int32_t Kernel::suspend_thread(std::int32_t id)
{
    Thread *t = find(id);
    if (!t)
        return -1;
    if (t->status == Thread::running || t->status == Thread::ready) {
        leave_queue(*t); // the current one runs on until the next switch
        t->status = Thread::suspended;
    } else if (t->status == Thread::waiting) {
        t->status = Thread::waiting_suspended;
    } else {
        return -1;
    }
    return id;
}

std::int32_t Kernel::resume_thread(std::int32_t id)
{
    Thread *t = find(id);
    if (!t || t->id == current_)
        return -1;
    if (t->status == Thread::suspended)
        make_ready(*t);
    else if (t->status == Thread::waiting_suspended)
        t->status = Thread::waiting;
    else
        return -1;
    return id;
}

// ---- Semaphores

std::int32_t Kernel::create_semaphore(Address parameters)
{
    const auto &p = *at<const SemaphoreParameters>(parameters);
    if (free_semaphores_.empty() || p.first < 0)
        return -1;
    const std::int32_t id = free_semaphores_.back();
    free_semaphores_.pop_back();
    semaphores_[static_cast<std::size_t>(id)] = {.used = true, .count = p.first, .most = p.most, .first = p.first, .attributes = p.attributes,
                                                 .option = p.option, .waiting = {}};
    return id;
}

static Semaphore *find_semaphore(std::array<Semaphore, Kernel::semaphore_count> &all, std::int32_t id)
{
    return id >= 0 && id < Kernel::semaphore_count && all[static_cast<std::size_t>(id)].used ? &all[static_cast<std::size_t>(id)] : nullptr;
}

std::int32_t Kernel::delete_semaphore(std::int32_t id)
{
    Semaphore *s = find_semaphore(semaphores_, id);
    if (!s)
        return -1;
    for (std::int32_t thread : std::exchange(s->waiting, {}))
        stop_waiting(threads_[static_cast<std::size_t>(thread)], -1);
    s->used = false;
    free_semaphores_.push_back(id);
    return id;
}

std::int32_t Kernel::signal_semaphore(std::int32_t id)
{
    Semaphore *s = find_semaphore(semaphores_, id);
    if (!s)
        return -1;
    if (s->waiting.empty()) {
        s->count++;
        return id;
    }
    Thread &t = threads_[static_cast<std::size_t>(s->waiting.front())];
    s->waiting.pop_front();
    stop_waiting(t, id);
    return id;
}

std::int32_t Kernel::wait_semaphore(std::int32_t id)
{
    Semaphore *s = find_semaphore(semaphores_, id);
    if (!s)
        return -1;
    if (s->count > 0) {
        s->count--;
        return id;
    }
    Thread &t = threads_[static_cast<std::size_t>(current_)];
    leave_queue(t);
    t.status = Thread::waiting;
    t.wait = Thread::semaphore;
    t.wait_for = id;
    t.semaphore_since = console_time.now();
    s->waiting.push_back(t.id);
    return id;
}

std::int32_t Kernel::poll_semaphore(std::int32_t id)
{
    Semaphore *s = find_semaphore(semaphores_, id);
    if (!s || s->count <= 0)
        return -1;
    s->count--;
    return id;
}

std::int32_t Kernel::refer_semaphore(std::int32_t id, Address to)
{
    const Semaphore *s = find_semaphore(semaphores_, id);
    if (!s)
        return -1;
    *at<SemaphoreParameters>(to) = {s->count, s->most, s->first, static_cast<std::int32_t>(s->waiting.size()), s->attributes, s->option};
    return id;
}

// ---- Interrupts

std::int32_t Kernel::add_handler(bool dma, std::uint32_t number, Address function, std::int32_t next, Address argument)
{
    if (number > 15)
        return -1;
    auto &all = handlers_[dma][number];
    auto place = all.end();
    if (next == 0)
        place = all.begin();
    else if (next > 0)
        place = std::find_if(all.begin(), all.end(), [&](const Handler &h) { return h.id == next; });
    const std::int32_t id = ++next_handler_; // never 0, because that means "the front"
    all.insert(place, Handler{id, function, argument});
    tell("%s %u calls %s", dma ? "DMA channel" : "Interrupt", number, name_of(function, *map_).c_str());
    return id;
}

std::int32_t Kernel::remove_handler(bool dma, std::uint32_t number, std::int32_t id)
{
    if (number > 15)
        return -1;
    auto &all = handlers_[dma][number];
    if (!std::erase_if(all, [&](const Handler &h) { return h.id == id; }))
        return -1;
    return static_cast<std::int32_t>(all.size());
}

void Kernel::call_handlers(std::vector<Handler> &handlers, std::uint32_t number)
{
    const std::vector<Handler> now = handlers; // one of them may change the list: one that it has removed is not called any more
    for (const Handler &h : now) {
        if (std::none_of(handlers.begin(), handlers.end(), [&](const Handler &other) { return other.id == h.id; }))
            continue;
        Registers registers;
        registers.integers[0] = number;
        registers.integers[1] = h.argument;
        if (!call_game(h.function, registers, *interrupt_stack_)) {
            stopped_ = true;
            return;
        }
        if (static_cast<std::int32_t>(registers.rax) < 0) // a negative result: the others do not get it
            break;
    }
}

bool Kernel::take_interrupts()
{
    std::array<std::uint8_t, 44> before;
    bool any = false;
    while (!stopped_) {
        bool dma = false;
        std::uint32_t waiting = hardware.interrupts_waiting();
        if (!waiting) {
            waiting = hardware.dma_interrupts_waiting();
            dma = true;
        }
        if (!waiting || (current_ && (system_status() & interrupts_allowed) != interrupts_allowed && !any))
            break;
        if (!any)
            std::memcpy(before.data(), own_registers_, before.size());
        any = in_interrupt_ = true;
        const auto number = static_cast<std::uint32_t>(__builtin_ctz(waiting));
        hardware.interrupt_taken(dma, number);
        system_status() = interrupts_allowed & ~1u; // a handler knows from the bit IE that it is one
        call_handlers(handlers_[dma][number], number);
    }
    in_interrupt_ = false;
    if (any)
        std::memcpy(own_registers_, before.data(), before.size());
    return any;
}

// ---- Who runs

Thread *Kernel::best()
{
    for (auto &queue : ready_)
        if (!queue.empty())
            return &threads_[static_cast<std::size_t>(queue.front())];
    return nullptr;
}

void Kernel::keep_registers(Thread &thread) { std::memcpy(thread.registers.data(), own_registers_, thread.registers.size()); }
void Kernel::give_registers(const Thread &thread) { std::memcpy(own_registers_, thread.registers.data(), thread.registers.size()); }

void Kernel::go_on(GameCall &call, bool switches)
{
    if (in_interrupt_)
        return; // back to the handler
    Thread *const before = current_ ? &threads_[static_cast<std::size_t>(current_)] : nullptr;
    if (before)
        before->ways_out++;
    hardware.run_to(console_time.now());
    // A thread that starts to wait keeps its registers now, because a handler can already make it ready again.
    const bool stays = before && before->status == Thread::running;
    if (before)
        before->goes_on = &call;
    if (before && !stays && switches) {
        keep_registers(*before);
        current_ = 0;
    }
    if (!take_interrupts() && !switches)
        return;
    Thread *next = best();
    const std::uint64_t began = console_time.now();
    std::uint64_t event = began;
    while (!next && !stopped_) { // all wait: time goes to the next event. There always is one, because the picture's clock goes on.
        event = std::max(event, hardware.next_event()); // one can be late: a packet has to wait until the handler has taken the one before it
        if (event - began > longest_wait)
            throw std::runtime_error("all threads have waited for ten seconds, and nothing has woken one");
        console_time.go_to(event);
        hardware.run_to(event);
        take_interrupts();
        next = best();
    }
    if (stopped_)
        return call.leave();
    if (next == before && current_)
        return;
    if (before && current_) {
        keep_registers(*before);
        if (before->status == Thread::running) // not if a handler has suspended it
            before->status = Thread::ready;    // it stays at the front of its queue
    }
    give_registers(*next);
    next->status = Thread::running;
    current_ = next->id;
    continue_with(*next->goes_on);
}

bool Kernel::waits_too_long(std::uint64_t place, std::uint64_t value)
{
    if (in_interrupt_ || !current_)
        return false;
    Thread &t = threads_[static_cast<std::size_t>(current_)];
    if (t.ways_out != t.last_way_out || t.waits_at != place || t.waits_with != value) {
        t.waits_since = console_time.now();
        t.waits_at = place;
        t.waits_with = value;
    }
    t.last_way_out = t.ways_out + 1; // go_on() counts this one
    return console_time.now() - t.waits_since > longest_wait;
}

bool Kernel::still_waits(std::uint64_t place)
{
    Thread &t = threads_[static_cast<std::size_t>(current_)];
    const bool only_here = t.ways_out == t.last_way_out && t.waits_at == place;
    t.last_way_out = t.ways_out + 1;
    return only_here;
}

void Kernel::look_at_first_thread()
{
    constexpr std::uint64_t worth_a_line = 3 * longest_wait, hopeless = 6 * longest_wait;
    const Thread &t = threads_[1];
    if (t.wait != Thread::semaphore)
        return;
    const std::uint64_t waited = console_time.now() - t.semaphore_since;
    if (waited > worth_a_line && long_wait_told_ != t.semaphore_since) {
        long_wait_told_ = t.semaphore_since;
        tell("The first thread has waited for semaphore %d for half a minute. Threads:\n%s", t.wait_for, describe_threads().c_str());
        odd("has waited for semaphore " + std::to_string(t.wait_for) + " for half a minute in the thread that draws the pictures");
    }
    if (waited > hopeless)
        throw std::runtime_error("it has waited for a signal for a minute, and that does not come");
}

// A game that is all right never ends itself: its main() goes round for ever. What leads here is exit(1), when a model is not there or a script has a
// mistake, and exit(6) out of abort(), when there is no memory left or nobody has caught an exception. The console goes back to its browser then.
void Kernel::end(GameCall &call, std::int32_t result)
{
    tell("The game ends itself with %d. Functions on the stack, the last call first:\n%s", result, functions_on_stack(call).c_str());
    ended_ = true;
    ended_with_ = result;
    call.leave();
}

// ---- The first thread

bool Kernel::run(std::vector<Step> steps, std::uint32_t stack_size)
{
    steps_ = std::move(steps);
    interrupt_stack_ = &make_stack(least_stack);
    Thread &t = threads_[1];
    std::erase(free_threads_, 1);
    t.game_stack = &make_stack(stack_for(stack_size));
    t.stack_size = stack_size;
    make_ready(t);
    current_ = 1;
    t.status = Thread::running;
    // The first way into the game is a call to an entry point, which goes on with the first step.
    GameStack &start = make_stack(0x1000);
    Registers registers;
    call_game(step_ends_, registers, start);
    return ended_;
}

void Kernel::next_step(GameCall &call)
{
    const std::uint64_t result = call.return_address; // see return_door
    if (step_ && step_done_)
        step_done_(steps_[step_ - 1]);
    if (step_ == steps_.size())
        throw std::runtime_error("the first thread has nothing to do any more");
    const Step &step = steps_[step_++];
    Thread &t = threads_[1];
    GameCall &next = prepare_call(*t.game_stack, step.function, {}, step_ends_);
    std::copy(step.arguments.begin(), step.arguments.end(), next.integers);
    if (step.takes_result)
        next.integers[0] = result;
    continue_with(next);
}

std::string Kernel::describe_threads() const
{
    static constexpr const char *waits[] = {"", ", sleeps", ", waits for semaphore "};
    std::string text;
    for (const Thread &t : threads_) {
        if (t.status == Thread::unused)
            continue;
        text += "  Thread " + std::to_string(t.id) + ", priority " + std::to_string(t.priority) + ", status " + std::to_string(t.status) +
                ": " + (t.function ? name_of(t.function, *map_) : "the first one");
        if (t.wait)
            text += waits[t.wait] + (t.wait == Thread::semaphore ? std::to_string(t.wait_for) : "");
        text += "\n";
        if (t.goes_on && t.status != Thread::running)
            text += functions_on_stack(*t.goes_on);
    }
    return text;
}

} // namespace ae3
