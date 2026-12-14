#ifndef WMA_INPUT_INPUT_CALLBACK_HPP
#define WMA_INPUT_INPUT_CALLBACK_HPP

#include <memory>
#include <utility>

#include "wma/core/Types.hpp"

namespace wma
{

/**
 * @brief Fast callable: raw function pointer + void* userdata for the zero-cost path
 * (free functions, static methods). Capturing lambdas are heap-allocated via
 * std::move_only_function and kept alive by storage_. The callable is always
 * invoked through fn(data, args...) regardless of which path was used, so the
 * hot-path cost is a single null-check + one indirect call.
 *
 * Every input callback is this template under its own name: InputCallback here,
 * KeyEventCallback, TextInputCallback, MoveInputCallback, ScrollInputCallback and
 * TouchInputCallback next to the events they carry.
 */
template <typename... Args> struct BasicInputCallback
{
    using Fn = void (*)(void *, Args...);

    Fn fn = nullptr;
    void *data = nullptr;
    std::shared_ptr<void> storage_;

    constexpr BasicInputCallback() = default;

    BasicInputCallback(Fn callback, void *userData) noexcept : fn(callback), data(userData)
    {
    }

    //! The handler may replace or clear the binding that holds this callback (a menu opening on the very key that
    //! opens it), which destroys *this while it runs. The local reference keeps the closure alive until it returns,
    //! and nothing of *this is read after the call.
    void operator()(Args... args) const
    {
        if (!fn) [[unlikely]]
            return;
        const std::shared_ptr<void> keepAlive = storage_;
        fn(data, std::forward<Args>(args)...);
    }

    [[nodiscard]] bool valid() const noexcept
    {
        return fn != nullptr;
    }

    //! Wraps any callable (including move-only capturing lambdas) into the
    //! fast fn+data representation. Uses std::move_only_function to avoid
    //! requiring copyability of the callable.
    static BasicInputCallback from(wma::move_only_function<void(Args...)> callback)
    {
        if (!callback)
            return {};

        using Holder = wma::move_only_function<void(Args...)>;
        auto holder = std::make_shared<Holder>(std::move(callback));
        BasicInputCallback result{[](void *held, Args... args)
                                  {
                                      (*static_cast<Holder *>(held))(std::forward<Args>(args)...);
                                  },
                                  holder.get()};
        result.storage_ = std::move(holder);
        return result;
    }
};

using InputCallback = BasicInputCallback<>;

} // namespace wma

#endif // WMA_INPUT_INPUT_CALLBACK_HPP
