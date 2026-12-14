#ifndef WMA_INPUT_TOUCH_INPUT_CALLBACK_HPP
#define WMA_INPUT_TOUCH_INPUT_CALLBACK_HPP

#include "wma/input/InputCallback.hpp"
#include "wma/input/touch/TouchTypes.hpp"

namespace wma
{

using TouchInputCallback = BasicInputCallback<const WMATouchPoint &>;

} // namespace wma

#endif // WMA_INPUT_TOUCH_INPUT_CALLBACK_HPP
