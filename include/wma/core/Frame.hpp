#ifndef WMA_CORE_FRAME_HPP
#define WMA_CORE_FRAME_HPP

#include <ink/ink_base.hpp>

#include "Types.hpp"

namespace wma
{

/// What IWindowManager::process() hands its callback each iteration.
struct Frame
{
    f32 dt = 0.0f;              //!< Seconds between this iteration's start and the previous one's; 0 on the first.
    f64 time = 0.0;             //!< Seconds since process() started.
    u64 index = 0;              //!< Iterations since process() started, from 0.
    FramebufferSize size{1, 1}; //!< getFramebufferSize() at the start of the iteration, in pixels.
    bool resized = true;        //!< A resize since the previous iteration; true on the first, so setup can use it.

    //! Width / height of the framebuffer.
    [[nodiscard]] constexpr f32 aspect() const noexcept
    {
        return static_cast<f32>(size.width) / static_cast<f32>(size.height);
    }
};

} // namespace wma

#endif // WMA_CORE_FRAME_HPP
