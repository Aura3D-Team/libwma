#ifndef WMA_INPUT_TEXT_INPUT_CALLBACK_HPP
#define WMA_INPUT_TEXT_INPUT_CALLBACK_HPP

#include "wma/input/InputCallback.hpp"
#include "wma/input/keyboard/KeyTypes.hpp"

namespace wma
{

/**
 * @brief Receives one Unicode scalar value of committed text.
 *
 * Distinct from a key binding, and deliberately so: a key event reports which
 * *physical* key moved, while this reports the *character* the platform's
 * keyboard layout, dead keys and IME decided that keystroke produced. Shift+2
 * is one key event and one of '@' or '"' depending on layout; a compose
 * sequence is several key events and one character. A text field must consume
 * this stream, never the key stream, or it would be wrong on every non-US
 * layout.
 */
using TextInputCallback = BasicInputCallback<Codepoint>;

} // namespace wma

#endif // WMA_INPUT_TEXT_INPUT_CALLBACK_HPP
