#ifndef WMA_MANAGERS_IWINDOW_MANAGER_HPP
#define WMA_MANAGERS_IWINDOW_MANAGER_HPP

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../core/Frame.hpp"
#include "../core/Types.hpp"
#include "../core/WindowDetails.hpp"
#include "../core/WindowFlags.hpp"
#include "../input/keyboard/KeyboardListener.hpp"
#include "../input/mouse/MouseListener.hpp"
#include "../input/touch/TouchListener.hpp"

namespace wma
{

/**
 * @brief Abstract base interface for window managers.
 *
 * Provides a common interface across windowing backends (GLFW, SDL3, X11,
 * Wayland) and graphics APIs (OpenGL, Vulkan, Metal, software/CPU).
 *
 * Two ways to drive the window:
 *   - process(): a managed blocking run-loop. On Emscripten/WASM it hands the
 *     loop to the browser (via emscripten_set_main_loop) and returns
 *     immediately, because a blocking while-loop cannot run there.
 *   - Manual stepping: call pollEvents() and render yourself.
 *     Works identically on every platform.
 *
 * Either way presenting is the caller's: see swapBuffers().
 */
class IWindowManager
{
  public:
    virtual ~IWindowManager() = default;

    virtual void createWindow(const char *windowName) = 0;

    //! Panels and other custom surface roles must not receive a title bar.
    [[nodiscard]] virtual bool isToplevel() const noexcept
    {
        return true;
    }

    //! Call on the event thread after creation. True means submitted, not
    //! accepted by the window manager; false means unavailable or invalid.
    virtual bool minimize() noexcept
    {
        return false;
    }
    virtual bool maximize() noexcept
    {
        return false;
    }
    //! Undo maximization. Wayland cannot programmatically undo minimization.
    virtual bool restore() noexcept
    {
        return false;
    }
    [[nodiscard]] virtual bool isMaximized() const noexcept
    {
        return false;
    }

    //! Signal shouldClose(); native resources remain valid until destroy().
    virtual void close() noexcept = 0;

    /**
     * @brief Lets client-side decorations move and resize the window natively.
     *
     * Asked on the event thread as the pointer moves and on every primary-button
     * press, so it must be cheap and side-effect free. A Caption press moves the
     * window and a Caption double-click toggles maximize; an edge press resizes
     * and edges show a resize cursor. Those presses never reach the mouse
     * listener -- the window manager takes the release -- so no input state is
     * left half-pressed. Client presses are delivered as usual. Empty clears it.
     *
     * @return False when the backend cannot honour it; draw no title bar then.
     */
    //! By value because every override moves it into place.
    virtual bool setHitTest(HitTest /*hitTest*/) // NOLINT(performance-unnecessary-value-param)
    {
        return false;
    }
    virtual bool setTitle(const char * /*title*/) noexcept
    {
        return false;
    }

    //! WMA never draws decorations. The application paints them in ClientSide mode.
    [[nodiscard]] virtual DecorationMode getDecorationMode() const noexcept
    {
        return DecorationMode::ServerSide;
    }

    [[nodiscard]] virtual bool transparentFramebuffer() const noexcept
    {
        return false;
    }

    /**
     * @brief Run the managed main loop, invoking @p actions once per iteration.
     *
     * Each iteration polls events, calls @p actions and holds the loop to the
     * configured frame rate. It does not present: only @p actions knows whether
     * it drew, and a swap after an iteration that drew nothing would present an
     * OpenGL back buffer nothing was drawn into. Call swapBuffers() from
     * @p actions as it describes. An iteration that does not present, because
     * nothing changed or readyToPresent() is false, keeps the window showing
     * its last frame and should wait for input (waitEvents()) or the loop spins.
     *
     * Desktop: blocks until the window closes. WASM: registers the browser
     * animation-frame loop and returns immediately (the callable and window
     * must outlive the loop). Implemented in terms of pollEvents()/
     * shouldClose(), so backends do not reimplement it.
     *
     * @code
     * window->process([&](const wma::Frame &frame) {
     *     if (frame.resized)
     *         camera.setAspect(frame.aspect());
     *     world.update(frame.dt);
     * });
     * @endcode
     */
    void process(std::function<void(const Frame &)> &&actions);

    //! process() for a callback that needs no Frame.
    void process(std::function<void()> &&actions);

    //! Pump the OS event queue once (non-blocking). Safe to call every frame.
    virtual void pollEvents() = 0;

    /**
     * @brief Pump the queue, sleeping up to @p timeoutMs for an event.
     *
     * For a client that only redraws when something changes: without a
     * frame to block on, its loop has nothing else to wait on and would
     * spin. Returns early the moment an event arrives; a zero timeout is
     * exactly pollEvents().
     *
     * An upper bound, not a sleep guarantee: under Emscripten the browser
     * owns the loop and this never waits, so a caller must tolerate an
     * immediate return.
     */
    virtual void waitEvents(int timeoutMs)
    {
        (void)timeoutMs;
        pollEvents();
    }

    //! OpenGL's buffer swap, called by whoever drew the frame and only after a frame that drew; never by process().
    //! A no-op for every other API. Never blocks: pacing is readyToPresent().
    virtual void swapBuffers()
    {
    }

    //! A renderer that presents through its own API (Vulkan, Metal) calls this after each present the driver took,
    //! saying whether that present waits for the display. A window that paces frames (Wayland) then knows one is on
    //! its way, and readyToPresent() follows the mode the swapchain really has, not the one asked for. Never blocks.
    virtual void framePresented(PresentPacing /*pacing*/) noexcept
    {
    }

    /**
     * @brief Whether a frame presented now would not have to wait for the display, or be refused.
     *
     * False while the platform has not yet shown the last frame this window presented (on Wayland: a vsynced OpenGL
     * window, or a Vulkan present that waits for the display; a software window on Wayland or X11), or has no buffer
     * to draw into until it has. That is
     * the whole of a hidden window's wait: the platform shows nothing then, a present that waits for the display
     * waits inside the driver without a bound, and the event loop stops with it. A renderer starts no window frame
     * until this is true; waitEvents() returns when it becomes so, and nothing blocks, polls or times out.
     *
     * Always true where the platform paces inside its own present (SDL, GLFW) or does not (a window without vsync).
     */
    [[nodiscard]] virtual bool readyToPresent() const noexcept
    {
        return true;
    }

    //! Native window handle (SDL_Window*, GLFWwindow*, X11 Window, wl_surface*).
    virtual void *getWindowInstance() = 0;

    /**
     * @brief Cheap, non-blocking check: is the platform's native surface
     * currently attached to getWindowInstance()'s handle?
     *
     * Unlike waitUntilWindowReady() (which can block for seconds riding
     * out startup/resume churn), this is meant to be polled every frame
     * to decide whether to skip rendering entirely -- e.g. while an
     * Android app is backgrounded and has no surface at all, there is
     * nothing to wait for yet, so a renderer should check this first and
     * only call waitUntilWindowReady() once it comes back.
     *
     * Always true on platforms without this failure mode (default).
     */
    [[nodiscard]] virtual bool isSurfaceAvailable() const
    {
        return true;
    }

    /**
     * @brief Blocks until getWindowInstance()'s handle is safe to build a
     * graphics surface from, returning false if it never becomes so.
     *
     * On most platforms a created window is immediately usable and this is
     * a no-op. Android is the exception: the OS destroys and re-creates the
     * underlying native window around Activity lifecycle changes (and
     * during the orientation settle at startup), on a *different* thread
     * from the one running the app's main loop. A handle that looks valid
     * can therefore already be released -- and platform Vulkan drivers
     * dereference that freed window rather than failing cleanly, so
     * creating a surface from it is a hard crash, not a recoverable error.
     *
     * Call this before creating a Vulkan/GL surface from
     * getWindowInstance(). It narrows the race rather than eliminating it:
     * the window can still be torn down immediately afterwards, so a
     * renderer that must survive backgrounding still needs to handle
     * surface loss and re-create its surface/swapchain.
     *
     * @return true when the window is present and has held a stable size
     *         long enough to be trusted; false on timeout.
     */
    virtual bool waitUntilWindowReady()
    {
        return getWindowInstance() != nullptr;
    }

    //! Native display/connection handle (X11 Display*, wl_display*) or nullptr
    //! when the backend has no separate display object (SDL, GLFW).
    virtual void *getNativeDisplayHandle() const noexcept
    {
        return nullptr;
    }

    //! Load an OpenGL function pointer. Returns nullptr when the window is not
    //! an OpenGL window or the backend cannot resolve it.
    virtual void *getGLProcAddress(const char * /*name*/) const
    {
        return nullptr;
    }

    /**
     * @brief The CAMetalLayer backing this window (GraphicsAPI::Metal only).
     *
     * The Metal counterpart of getGLProcAddress()/lockFramebuffer(): the one
     * handle a renderer needs from the window in order to draw. Cast the
     * result to `CAMetalLayer*` (or metal-cpp's `CA::MetalLayer*`, which is
     * the same object) and set its device and pixel format; the layer's size
     * is kept in step with the window by the backend, so a renderer only has
     * to react to WindowFlags::resizeCount.
     *
     * Returned as void* deliberately. A CAMetalLayer* in this signature would
     * drag QuartzCore — and therefore Objective-C — into every consumer's
     * translation unit, on every platform, for a handle that is null on all
     * but two backends. That is the same reasoning getWindowInstance() and
     * getNativeDisplayHandle() follow.
     *
     * Ownership stays with the backend: do not release the layer, and do not
     * use it past destroy().
     *
     * @return The layer, or nullptr when this window is not a Metal window —
     *         which is every window on every non-Apple platform (default).
     */
    [[nodiscard]] virtual void *getMetalLayer() const noexcept
    {
        return nullptr;
    }

    //! Acquire a CPU-writable framebuffer (GraphicsAPI::CPU only). Returns an
    //! invalid framebuffer (pixels == nullptr) when unsupported.
    virtual SoftwareFramebuffer lockFramebuffer()
    {
        return {};
    }

    //! Blit the framebuffer previously obtained from lockFramebuffer().
    virtual void presentFramebuffer()
    {
    }

    //! CPU windows with WindowDetails::vsync set: true only if the loop is held to the display's refresh, by the
    //! present blocking or by readyToPresent() withholding frames the loop then sleeps through: a backend that merely
    //! refuses them would spin.
    //! When false, process() caps the loop at 60 Hz instead of running it uncapped.
    [[nodiscard]] virtual bool presentWaitsForDisplay() const noexcept;

    //! The refresh rate of the display the window is on, in whole Hz; 0 when the backend cannot tell. process() caps
    //! at it, instead of 60, when the present does not wait.
    [[nodiscard]] virtual u32 displayRefreshHz() const noexcept;

    //! True once after the window changed display or the display changed mode, i.e. displayRefreshHz() may differ.
    [[nodiscard]] bool takeDisplayChanged() noexcept
    {
        return std::exchange(displayChanged_, false);
    }

    /**
     * @brief The window's drawable size in pixels.
     *
     * What a renderer must size its surface from — a Vulkan swapchain extent,
     * a glViewport, a CAMetalLayer's drawableSize — as opposed to
     * getWindowDetails()'s logical width/height. See FramebufferSize for why
     * the two are not interchangeable.
     *
     * The default returns the logical size, which is correct for every
     * backend that has no separate backing-store scaling (X11, Wayland). SDL3
     * and GLFW override it, since both run on platforms that do.
     *
     * @return The size in pixels, clamped to at least 1x1 so a minimised
     *         window (which several platforms report as 0x0) never yields a
     *         zero-sized surface.
     */
    [[nodiscard]] virtual FramebufferSize getFramebufferSize() noexcept
    {
        const WindowDetails *details = getWindowDetails();
        if (!details)
            return FramebufferSize{1, 1};

        return FramebufferSize{
            details->width > 0 ? details->width : 1,
            details->height > 0 ? details->height : 1,
        };
    }

    /**
     * @brief How much larger than one pixel per unit the platform wants UI drawn.
     *
     * The display's own scale setting: 2.625 on an Android phone, 1.5 on a Windows
     * display set to 150%. It is what getFramebufferSize() leaves out. That one is
     * the backing-store ratio (a Retina window is twice as many pixels as points);
     * this is the part left over, and the two multiply. A window that is 1080 px wide
     * with a content scale of 2.625 is 411 units of UI wide.
     *
     * 1 where the backend has no such setting (native X11 and Wayland, WASM).
     * Query it every frame: moving the window to another display changes it.
     */
    [[nodiscard]] virtual f32 getContentScale() noexcept
    {
        return 1.0f;
    }

    virtual WindowFlags *getWindowFlags() noexcept = 0;
    virtual const WindowDetails *getWindowDetails() noexcept = 0;
    virtual const std::vector<const char *> getVulkanExtensions() const = 0;
    virtual KeyboardListener &getKeyboardListener() noexcept = 0;
    virtual MouseListener &getMouseListener() noexcept = 0;

    //! Per-finger touch input. Distinct from getMouseListener(): SDL can
    //! synthesize mouse events from touch, but that collapses every finger
    //! into one cursor -- see TouchListener's doc comment.
    //!
    //! Not pure virtual: only the SDL backend delivers touch today, and the
    //! desktop-only X11/Wayland backends would otherwise be forced to
    //! implement it for hardware they never see. They inherit this default,
    //! whose listener simply never fires -- bindings on it are harmless
    //! no-ops rather than a compile error or a null dereference.
    virtual TouchListener &getTouchListener() noexcept
    {
        return inertTouchListener_;
    }

    /**
     * @brief Turns the platform's text-input machinery on or off.
     *
     * Must be enabled before KeyboardListener::setTextInputAction() will
     * see anything on backends that gate it -- and on Android and iOS this
     * is also what raises and dismisses the on-screen keyboard, which is
     * why it is a request rather than something always-on: a soft keyboard
     * must not cover the screen until a field actually wants typing.
     *
     * Backends with nothing to gate (GLFW, X11, Wayland) record the
     * request and deliver text regardless, so a caller that enables this
     * around its text fields behaves identically everywhere.
     */
    virtual void setTextInputEnabled(bool /*enabled*/) noexcept
    {
    }

    //! Whether setTextInputEnabled(true) is in effect.
    [[nodiscard]] virtual bool isTextInputEnabled() const noexcept
    {
        return false;
    }

    /**
     * @brief The system clipboard, as UTF-8 text.
     *
     * Call on the event thread, from the handler of the input that asked for it: a Wayland selection is only accepted
     * with the serial of a recent key or button press, which the backend takes from the events it has delivered.
     *
     * Where the backend has no clipboard (the default) this is false, getClipboardText() is empty and
     * setClipboardText() returns false -- the cue for a caller to keep a clipboard of its own.
     */
    [[nodiscard]] virtual bool isClipboardSupported() const noexcept;

    //! Empty when the clipboard holds no text, or its owner did not answer within a fraction of a second.
    [[nodiscard]] virtual std::string getClipboardText();

    //! True when the platform took the text. It stays readable by other applications while this one runs.
    virtual bool setClipboardText(std::string_view text);

  protected:
    TouchListener inertTouchListener_;

  public:
    virtual bool shouldClose() const = 0;
    virtual WindowBackend getBackendType() const = 0;
    virtual GraphicsAPI getGraphicsAPI() const = 0;
    virtual WmaCode destroy() = 0;

  protected:
    IWindowManager() = default;

    //! Backends call this from their event handler; process() re-reads the refresh rate on the next frame.
    void markDisplayChanged() noexcept
    {
        displayChanged_ = true;
    }

  private:
    bool displayChanged_ = false;
};

using WindowManagerFactory = std::function<std::unique_ptr<IWindowManager>(const WindowDetails &)>;

} // namespace wma

#endif // WMA_MANAGERS_IWINDOW_MANAGER_HPP
