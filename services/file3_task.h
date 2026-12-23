// A piece of work that can stop in the middle and go on later. FILE3 is a thread that sleeps while the drive reads and
// goes on where it was; written this way its functions keep the shape of the original's, with co_await where that one
// sleeps.
#pragma once

#include <coroutine>
#include <exception>
#include <optional>
#include <utility>

namespace services {

template <typename T>
class Task;

namespace task_detail {

struct PromiseBase {
    std::coroutine_handle<> waiting; // who asked for this work
    std::exception_ptr error;

    struct End {
        [[nodiscard]] bool await_ready() const noexcept { return false; }
        template <typename Promise>
        std::coroutine_handle<> await_suspend(std::coroutine_handle<Promise> self) const noexcept {
            const auto caller = self.promise().waiting;
            return caller ? caller : std::noop_coroutine();
        }
        void await_resume() const noexcept {}
    };
    // Work begins at once. What never has to sleep is done when the caller looks, and costs no detour.
    [[nodiscard]] std::suspend_never initial_suspend() const noexcept { return {}; }
    [[nodiscard]] End final_suspend() const noexcept { return {}; }
    void unhandled_exception() noexcept { error = std::current_exception(); }
};

template <typename T>
struct Promise : PromiseBase {
    std::optional<T> value;
    Task<T> get_return_object() noexcept;
    void return_value(T result) { value = std::move(result); }
    T take() { return std::move(*value); }
};

template <>
struct Promise<void> : PromiseBase {
    Task<void> get_return_object() noexcept;
    void return_void() const noexcept {}
    void take() const noexcept {}
};

} // namespace task_detail

template <typename T>
class Task {
public:
    using promise_type = task_detail::Promise<T>;

    Task() = default;
    explicit Task(std::coroutine_handle<promise_type> work) noexcept : work_(work) {}
    Task(Task&& other) noexcept : work_(std::exchange(other.work_, {})) {}
    Task& operator=(Task&& other) noexcept {
        std::swap(work_, other.work_);
        return *this;
    }
    Task(const Task&) = delete;
    Task& operator=(const Task&) = delete;
    ~Task() { if (work_) work_.destroy(); }

    [[nodiscard]] bool done() const noexcept { return !work_ || work_.done(); }
    // An error inside comes out here.
    T result() {
        if (work_.promise().error) std::rethrow_exception(work_.promise().error);
        return work_.promise().take();
    }

    [[nodiscard]] bool await_ready() const noexcept { return work_.done(); }
    void await_suspend(std::coroutine_handle<> waiting) noexcept { work_.promise().waiting = waiting; }
    T await_resume() { return result(); }

private:
    std::coroutine_handle<promise_type> work_;
};

namespace task_detail {

template <typename T>
Task<T> Promise<T>::get_return_object() noexcept {
    return Task<T>(std::coroutine_handle<Promise<T>>::from_promise(*this));
}
inline Task<void> Promise<void>::get_return_object() noexcept {
    return Task<void>(std::coroutine_handle<Promise<void>>::from_promise(*this));
}

} // namespace task_detail

} // namespace services
