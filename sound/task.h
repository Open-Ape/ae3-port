// The original runs in two threads of the IOP: one executes the commands of an RPC call, the other works off a queue of
// memory transfers and sleeps while the DMA runs. Here each is a coroutine: it runs until it has to wait, and goes on
// when transfer_done or a new job wakes it. So everything happens on the caller's thread, in an order that repeats.
#pragma once

#include <coroutine>
#include <exception>
#include <optional>
#include <utility>

namespace sound {

template <typename T>
class Task;

namespace detail {

struct PromiseBase {
    std::coroutine_handle<> caller = std::noop_coroutine();
    std::exception_ptr error;

    struct Return {
        [[nodiscard]] bool await_ready() const noexcept { return false; }
        template <typename Promise>
        std::coroutine_handle<> await_suspend(std::coroutine_handle<Promise> done) const noexcept {
            return done.promise().caller;
        }
        void await_resume() const noexcept {}
    };
    [[nodiscard]] std::suspend_always initial_suspend() const noexcept { return {}; }
    [[nodiscard]] Return final_suspend() const noexcept { return {}; }
    void unhandled_exception() noexcept { error = std::current_exception(); }
};

template <typename T>
struct Promise : PromiseBase {
    std::optional<T> value;
    Task<T> get_return_object();
    void return_value(T result) { value = std::move(result); }
    T take() { return std::move(*value); }
};

template <>
struct Promise<void> : PromiseBase {
    Task<void> get_return_object();
    void return_void() const noexcept {}
    void take() const noexcept {}
};

} // namespace detail

// Starts when it is awaited, or with start(). Owns the coroutine.
template <typename T>
class [[nodiscard]] Task {
public:
    using promise_type = detail::Promise<T>;

    Task() = default;
    explicit Task(std::coroutine_handle<promise_type> handle) : handle_(handle) {}
    Task(Task&& other) noexcept : handle_(std::exchange(other.handle_, {})) {}
    Task& operator=(Task&& other) noexcept {
        std::swap(handle_, other.handle_);
        return *this;
    }
    ~Task() {
        if (handle_) handle_.destroy();
    }

    [[nodiscard]] bool running() const { return handle_ && !handle_.done(); }
    void start() { handle_.resume(); }
    // The result of a task that is done, or the exception that ended it.
    T result() {
        if (handle_.promise().error) std::rethrow_exception(std::exchange(handle_.promise().error, {}));
        return handle_.promise().take();
    }
    // True if the task has ended with an exception; result() throws it.
    [[nodiscard]] bool failed() const { return handle_ && handle_.promise().error != nullptr; }

    [[nodiscard]] bool await_ready() const noexcept { return false; }
    std::coroutine_handle<> await_suspend(std::coroutine_handle<> caller) {
        handle_.promise().caller = caller;
        return handle_;
    }
    T await_resume() { return result(); }

private:
    std::coroutine_handle<promise_type> handle_;
};

template <typename T>
Task<T> detail::Promise<T>::get_return_object() {
    return Task<T>(std::coroutine_handle<Promise<T>>::from_promise(*this));
}
inline Task<void> detail::Promise<void>::get_return_object() {
    return Task<void>(std::coroutine_handle<Promise<void>>::from_promise(*this));
}

} // namespace sound
