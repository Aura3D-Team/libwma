#ifndef WMA_CORE_FRAME_TIMER_HPP
#define WMA_CORE_FRAME_TIMER_HPP

#include <algorithm>
#include <chrono>
#include <ink/ink_base.hpp>

#ifndef __EMSCRIPTEN__
#include <thread>
#endif

#include "WindowFlags.hpp"

namespace wma
{

namespace detail
{
//! The smallest frame time recorded, in milliseconds, so that 1000 / deltaTime never divides by zero.
inline constexpr f64 kMinFrameMilliseconds = 1e-5;
/**
 * The last stretch before a frame's deadline is spun rather than slept: sleep_for() wakes late (tens of microseconds
 * on Linux), and every late wake-up lengthens the frame. Measured at a 60 fps cap: no spin ran at 59.78 fps, 100 us
 * at 59.99 fps for 0.3% of a core, 2 ms at 60.00 fps for 11.7%. 100 us is that knee.
 * https://en.cppreference.com/w/cpp/thread/sleep_for
 */
inline constexpr std::chrono::duration<f64, std::milli> kSpinBeforeDeadline = std::chrono::microseconds{100};
} // namespace detail

/**
 * @brief Measures per-frame delta time / FPS and (on desktop) paces the loop.
 *
 * On WASM endFrame() only updates timing -- pacing is compiled out since the
 * browser already paces the loop via requestAnimationFrame and sleeping/spinning
 * the single browser thread would freeze the tab.
 */
class FrameTimer
{
  public:
    using clock = std::chrono::steady_clock;

    explicit FrameTimer(WindowFlags &wFlags) noexcept
        : windowFlags_(wFlags), lastFrameStart_(clock::now()), frameStart_(lastFrameStart_)
    {
    }

    void setTargetFPS(u32 fps) noexcept
    {
        targetFrameTime_ = std::chrono::duration<f64, std::milli>(fps > 0 ? 1000.0 / fps : 0.0);
    }

    //! When the current frame started: the last beginFrame().
    [[nodiscard]] clock::time_point frameStart() const noexcept
    {
        return frameStart_;
    }

    //! Mark the start of a frame. Call before polling/updating.
    void beginFrame() noexcept
    {
        frameStart_ = clock::now();
    }

    //! Close the frame: update deltaTime/fps and (off WASM) pace the loop.
    void endFrame()
    {
        std::chrono::duration<f64, std::milli> elapsed = frameStart_ - lastFrameStart_;

        // Instantaneous delta time (needed every frame for physics/movement)
        windowFlags_.deltaTime = std::max(elapsed.count(), detail::kMinFrameMilliseconds);
        lastFrameStart_ = frameStart_;

        // Accumulate for smoothed FPS (updates every 500ms)
        accumulatedTime_ += windowFlags_.deltaTime;
        frameCount_++;

        if (accumulatedTime_ >= 500.0)
        {
            windowFlags_.fps = (frameCount_ * 1000.0) / accumulatedTime_;

            // Reset for the next 0.5s window
            accumulatedTime_ = 0.0;
            frameCount_ = 0;
        }

        // Pacing logic
#ifdef __EMSCRIPTEN__
        return; // the browser paces via requestAnimationFrame
#else

        if (targetFrameTime_.count() <= 0.0)
            return;

        std::chrono::duration<f64, std::milli> remaining = targetFrameTime_ - (clock::now() - frameStart_);

        if (remaining > detail::kSpinBeforeDeadline)
            std::this_thread::sleep_for(remaining - detail::kSpinBeforeDeadline);

        while ((clock::now() - frameStart_) < targetFrameTime_)
        {
            //! Busy-wait the final sub-millisecond for frame-time accuracy.
        }
#endif
    }

  private:
    WindowFlags &windowFlags_;
    std::chrono::duration<f64, std::milli> targetFrameTime_{0.0}; //!< 0 => unlimited
    clock::time_point lastFrameStart_;
    clock::time_point frameStart_;

    // Smoothing metrics
    f64 accumulatedTime_{0.0};
    u32 frameCount_{0};
};

} // namespace wma

#endif // WMA_CORE_FRAME_TIMER_HPP
