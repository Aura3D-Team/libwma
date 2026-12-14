#ifndef WMA_INPUT_MOUSE_INPUT_CALLBACK_HPP
#define WMA_INPUT_MOUSE_INPUT_CALLBACK_HPP

#include "wma/input/InputCallback.hpp"
#include "wma/input/mouse/MouseTypes.hpp"

namespace wma
{

using MoveInputCallback = BasicInputCallback<const WMAMousePosition &>;
using ScrollInputCallback = BasicInputCallback<const WMAMouseScroll &>;

} // namespace wma

#endif // WMA_INPUT_MOUSE_INPUT_CALLBACK_HPP
