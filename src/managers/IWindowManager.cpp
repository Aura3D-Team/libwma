#include "wma/managers/IWindowManager.hpp"
#include "wma/core/FramePacing.hpp"
#include "wma/core/FrameTimer.hpp"

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#include <memory>
#endif

namespace wma
{

bool IWindowManager::presentWaitsForDisplay() const noexcept
{
    return false;
}

u32 IWindowManager::displayRefreshHz() const noexcept
{
    return 0;
}

void IWindowManager::process(std::function<void()> &&actions)
{
    process(
        [actions = std::move(actions)](const Frame &)
        {
            actions();
        });
}

namespace
{

//! The Frame each iteration hands its callback, advanced at the iteration's start.
class FrameState
{
  public:
    explicit FrameState(IWindowManager &manager) noexcept : manager_(manager), resizes_(*manager.getWindowFlags())
    {
    }

    const Frame &advance(FrameTimer::clock::time_point start) noexcept
    {
        if (count_ == 0)
            first_ = start;
        else
            frame_.dt = std::chrono::duration<f32>(start - last_).count();
        last_ = start;
        frame_.time = std::chrono::duration<f64>(start - first_).count();
        frame_.index = count_++;

        const FramebufferSize size = manager_.getFramebufferSize();
        const bool resized = resizes_.consume(*manager_.getWindowFlags());
        frame_.resized =
            frame_.index == 0 || resized || size.width != frame_.size.width || size.height != frame_.size.height;
        frame_.size = size;
        return frame_;
    }

  private:
    IWindowManager &manager_;
    ResizeWatch resizes_;
    Frame frame_;
    u64 count_ = 0;
    FrameTimer::clock::time_point first_{}, last_{};
};

} // namespace

#ifdef __EMSCRIPTEN__

//! On the web a blocking while-loop starves the browser event loop; instead the
//! per-frame body is handed to requestAnimationFrame via emscripten_set_main_loop.
//! The heap-allocated context outlives the call and is freed when the window
//! signals it should close.
namespace
{

struct WebLoopContext
{
    IWindowManager *manager;
    std::function<void(const Frame &)> actions;
    FrameTimer timer;
    FrameState frame;

    WebLoopContext(IWindowManager *m, std::function<void(const Frame &)> &&a)
        : manager(m), actions(std::move(a)), timer(*m->getWindowFlags()), frame(*m)
    {
    }
};

void webLoopTick(void *userData)
{
    auto *ctx = static_cast<WebLoopContext *>(userData);

    if (ctx->manager->shouldClose())
    {
        emscripten_cancel_main_loop();
        delete ctx;
        return;
    }

    ctx->timer.beginFrame();
    ctx->manager->pollEvents();
    ctx->actions(ctx->frame.advance(ctx->timer.frameStart()));
    ctx->timer.endFrame();
}

} // namespace

void IWindowManager::process(std::function<void(const Frame &)> &&actions)
{
    //! Heap-allocated so it outlives this call. simulate_infinite_loop=true keeps
    //! process() from returning (matching desktop's blocking semantics) so the
    //! caller's window and callback stay alive while the browser drives the loop.
    auto *ctx = new WebLoopContext(this, std::move(actions));
    //! fps = 0 => use requestAnimationFrame (respects the display refresh rate).
    emscripten_set_main_loop_arg(webLoopTick, ctx, 0, /*simulate_infinite_loop=*/true);
}

#else

void IWindowManager::process(std::function<void(const Frame &)> &&actions)
{
    FrameTimer timer(*getWindowFlags());
    FrameState frame(*this);
    const WindowDetails &details = *getWindowDetails();

    //! The rate is read once and again only when the display changes. The rest is re-decided every frame: a
    //! present that stops waiting (Present lost mid-run) or a details change must take effect without a restart.
    u32 refreshHz = 0;
    bool haveRefreshHz = false;

    while (!shouldClose())
    {
        timer.beginFrame();
        pollEvents();

        const GraphicsAPI api = getGraphicsAPI();
        const bool waits = presentWaitsForDisplay();
        const bool displayChanged = takeDisplayChanged();
        if (detail::capsAtDisplayRate(details, api, waits) && (displayChanged || !haveRefreshHz))
        {
            refreshHz = displayRefreshHz();
            haveRefreshHz = true;
        }
        timer.setTargetFPS(detail::effectiveTargetFPS(details, api, waits, refreshHz));

        actions(frame.advance(timer.frameStart()));
        timer.endFrame();
    }
}

#endif

} // namespace wma
