/**
 * @file test_listener_reentrancy.cpp
 * @brief A handler may change the bindings of the listener that is calling it.
 *
 * Opening a menu from a key press is the common case: the handler creates the menu's context and binds keys in it,
 * which grows the listener's tables, or replaces the very callback that is running. Calling a handler in place would
 * then run it from storage that was just moved or freed. Run under AddressSanitizer, which turns that into a failure.
 */
#include <cstdio>
#include <string>

#include <wma/wma.hpp>

namespace
{

int g_failures = 0;

void expect(bool condition, const char *name)
{
    std::printf("%s %s\n", condition ? "ok  " : "FAIL", name);
    if (!condition)
        ++g_failures;
}

//! The listeners' dispatch functions are for backends; a test plays one.
struct Keyboard final : wma::KeyboardListener
{
    using KeyboardListener::dispatchKeyPress;
};
struct Mouse final : wma::MouseListener
{
    using MouseListener::dispatchButtonPress;
    using MouseListener::dispatchMove;
    void updateCursorState() override
    {
    }
};
struct Touch final : wma::TouchListener
{
    using TouchListener::dispatchDown;
};

void keyHandlersMayRebind()
{
    Keyboard keyboard;
    //! Its capture is large enough to live on the heap, so running it after it was freed is a report, not luck.
    const std::string text(256, 'k');
    usize seen = 0;
    keyboard.addKeyAction(wma::KEY_ESCAPE, wma::KeyAction(
                                               [&keyboard, &seen, text]
                                               {
                                                   //! A menu opens: a new context, with keys of its own. The tables
                                                   //! grow.
                                                   for (int i = 0; i < 8; ++i)
                                                   {
                                                       const wma::InputContextId menu = keyboard.createContext();
                                                       keyboard.addKeyAction(wma::KEY_ENTER,
                                                                             wma::KeyAction(
                                                                                 []
                                                                                 {
                                                                                 }),
                                                                             menu);
                                                   }
                                                   seen += text.size();
                                               }));
    keyboard.dispatchKeyPress(wma::KEY_ESCAPE);
    expect(seen == 256, "a key action that grows the listener's tables runs to its end");

    usize events = 0;
    keyboard.setKeyEventAction(wma::KeyEventCallback::from(
        [&keyboard, &events, text](const wma::WMAKeyEvent &)
        {
            //! Replaces itself: the callback running is no longer the one stored.
            keyboard.setKeyEventAction(wma::KeyEventCallback::from(
                [](const wma::WMAKeyEvent &)
                {
                }));
            events += text.size();
        }));
    keyboard.dispatchKeyPress(wma::KEY_A);
    expect(events == 256, "a key event callback that replaces itself runs to its end");
}

void mouseHandlersMayRebind()
{
    Mouse mouse;
    const std::string text(256, 'm');
    usize seen = 0;
    mouse.addButtonAction(0, wma::MouseAction(
                                 [&mouse, &seen, text]
                                 {
                                     mouse.addButtonAction(0, wma::MouseAction(
                                                                  []
                                                                  {
                                                                  }));
                                     seen += text.size();
                                 }));
    mouse.dispatchButtonPress(0);
    expect(seen == 256, "a button action that replaces itself runs to its end");
}

void touchHandlersMayRebind()
{
    Touch touch;
    const std::string text(256, 't');
    usize seen = 0;
    touch.setDownAction(wma::TouchInputCallback::from(
        [&touch, &seen, text](const wma::WMATouchPoint &)
        {
            touch.setDownAction(wma::TouchInputCallback::from(
                [](const wma::WMATouchPoint &)
                {
                }));
            seen += text.size();
        }));
    touch.dispatchDown(wma::WMATouchPoint{});
    expect(seen == 256, "a touch callback that replaces itself runs to its end");
}

} // namespace

int main()
{
    keyHandlersMayRebind();
    mouseHandlersMayRebind();
    touchHandlersMayRebind();
    return g_failures == 0 ? 0 : 1;
}
