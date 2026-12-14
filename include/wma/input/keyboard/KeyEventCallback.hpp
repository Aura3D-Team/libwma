#ifndef WMA_INPUT_KEY_EVENT_CALLBACK_HPP
#define WMA_INPUT_KEY_EVENT_CALLBACK_HPP

#include "wma/input/InputCallback.hpp"
#include "wma/input/keyboard/KeyTypes.hpp"

namespace wma
{

/**
 * @brief Receives every key event, rather than one bound key.
 *
 * The binding table (@ref KeyAction) is the right shape for gameplay, where a
 * handful of keys map to named actions. It is the wrong shape for a UI layer,
 * which needs Tab, the arrows, Home/End, Backspace, Delete, Enter and Escape
 * at once and must not evict whatever the application bound to them. One of
 * these covers all of it, and coexists with the binding table -- both fire.
 */
using KeyEventCallback = BasicInputCallback<const WMAKeyEvent &>;

} // namespace wma

#endif // WMA_INPUT_KEY_EVENT_CALLBACK_HPP
