# Windowing

## Link it

```cmake
find_package(wma REQUIRED)
target_link_libraries(your_target PRIVATE wma::wma)
```

## Open a window

```cpp
#include <wma/wma.hpp>

wma::WindowDetails config{
    .width = 1280, .height = 720,
    .resizable = true,
    .targetFPS = 60,        // 0 = unlimited
    .fullscreen = false,
};

auto window = wma::createWindowManager(
    wma::getDefaultBackend(), config, wma::GraphicsAPI::CPU);

window->createWindow("My Game");
```

`getDefaultBackend()` picks what the build actually has, so this line needs no
`#ifdef` on desktop, Android or WASM. To fall back when a library is missing at run
time, see [portability.md](portability.md).

## Frame loop

```cpp
window->process([&](const wma::Frame &frame) {
    if (frame.resized)                        // the first iteration, and after each resize
        resize(frame.size.width, frame.size.height);
    update(frame.dt);                         // seconds since the previous iteration
});
```

| `wma::Frame` | |
|---|---|
| `dt` | Seconds between this iteration's start and the previous one's; 0 on the first. |
| `time` | Seconds since `process()` started. |
| `index` | Iterations since `process()` started, from 0. |
| `size`, `aspect()` | `getFramebufferSize()` in pixels, and its width / height. |
| `resized` | A resize since the previous iteration; true on the first. |

A callback that takes nothing works too. Outside the callback, keep a
`ResizeWatch`, this reader's own view of the resize count:

```cpp
wma::ResizeWatch resizes;
if (resizes.consume(*window->getWindowFlags()))
    relayout();
```

`WindowFlags::resizeCount` only grows: a resize, maximize, restore, fullscreen
toggle, decoration drag or change of pixel density each adds one. Every reader
(renderer, UI, app) keeps its own `ResizeWatch`, so none can hide a resize from
another. A burst between two checks reads as one.

`process()` polls events, calls your callback and holds the loop to the frame rate. It does not call `swapBuffers()`.
The callback does:

| API | `swapBuffers()` |
|---|---|
| OpenGL | the buffer swap: only after a frame that drew, or an undrawn back buffer is shown |
| CPU | nothing: `presentFramebuffer()` presents, and pacing is `readyToPresent()` |
| Vulkan | no-op; after each `vkQueuePresentKHR` the driver took, call `framePresented()` with whether it waits for the display (Fifo) |
| Metal | no-op; call `framePresented()` after each present |

An iteration that presents nothing, because nothing changed or `readyToPresent()` is false, should `waitEvents()` instead of spinning.

`process()` runs until `shouldClose()`. Call `window->close()` to request exit;
destroy the native window after releasing its rendering resources.

> On WASM `process()` drives `requestAnimationFrame` and never returns — put
> shutdown work in the loop, not after it.

## Application-drawn decorations

```cpp
#include <wma/wma.hpp>

auto makeDecoratedWindow()
{
    wma::WindowDetails details{
        .width = 1280, .height = 720,
        .decorationMode = wma::DecorationMode::ClientSide,
    };
    auto window = wma::createWindowManager(
        wma::WindowBackend::SDL3, details, wma::GraphicsAPI::Vulkan);
    window->createWindow("Aura3D");

    // Window-local logical coordinates; cheap and side-effect free.
    const bool native = window->setHitTest([](f64 x, f64 y) {
        if (y < 4) return wma::WindowHit::Top;
        if (y < 34 && x < 1100) return wma::WindowHit::Caption;
        return wma::WindowHit::Client;
    });
    (void)native; // false: draw no title bar, nothing could move the window
    return window;
}
```

WMA never draws decorations; it acts on the regions the application reports.

| Region | Press | Hover |
|---|---|---|
| `Client` | Delivered to the mouse listener | Application cursor |
| `Caption` | Native move once the pointer travels 4 px; a click-click toggles maximize | Application cursor |
| Edges and corners | Native resize (resizable windows) | Resize cursor |

`Caption` and edge presses never reach the mouse listener, and neither do their
releases: the window manager takes the grab, so no input state is left
half-pressed. Buttons drawn in the title bar must report `Client`.

| Backend | Move/resize | Notes |
|---|---|---|
| Native Wayland | `xdg_toplevel.move/resize` with the press serial | |
| Native X11 | EWMH `_NET_WM_MOVERESIZE` | Motif hints remove the frame |
| SDL3 | `SDL_SetWindowHitTest` | `false` in the browser and on Android |
| GLFW on X11 | EWMH through GLFW's native handles | GLFW 3.4 or newer; wma prefers X11 for exactly this reason -- see below |
| GLFW elsewhere | `false` | `ClientSide` falls back to GLFW's own frame; on Wayland wma disables libdecor unless a plugin is actually installed, so GLFW draws its own frame rather than nothing |

| UI action | WMA call |
|---|---|
| Minimize button | `window.minimize()` |
| Maximize/restore button | `window.isMaximized() ? window.restore() : window.maximize()` |
| Close button | `window.close()` |
| Application title changes | `window.setTitle("New title")` |
| Decide whether to paint decorations | `isToplevel()`, `getDecorationMode() == ClientSide` and `setHitTest()` succeeded |

Call controls on the event thread after window creation. Boolean results mean
a request was submitted; `false` means unsupported or invalid. Maximize state
is reported by the platform, so continue pumping events after requests.

The Wayland compositor chooses the final decoration mode. Query
`getDecorationMode()` after `createWindow()` and subsequent event dispatches;
without xdg-decoration it is `ClientSide`, on native Wayland and SDL3 alike. `restore()` unsets maximization;
Wayland provides no request to undo minimization. Custom Wayland surface roles
reject toplevel controls, but `close()` still signals the local event loop.

GLFW's own platform auto-selection can silently pick Wayland even on a system
where X11 works fine, which loses ClientSide decoration (GLFW has no
`xdg_toplevel` access at all) and, on some driver/compositor combinations, GL
context creation itself. `WindowBackend::GLFW` asks for X11 first, falling back
to GLFW's normal auto-selection only if X11 is genuinely unavailable.

## Backends and graphics APIs

Two mostly-independent axes.

| `WindowBackend` | `GraphicsAPI` |
|---|---|
| `SDL3` `X11` `WAYLAND` | `OpenGL` `Vulkan` `CPU` `Metal` (platform-dependent) |
| `GLFW` | `OpenGL` `Vulkan` `Metal` -- **no `CPU`**, GLFW has no software-blit path |

```cpp
if (wma::isBackendAvailable(wma::WindowBackend::WAYLAND)) { ... }
```

`createWindowManager` throws `WindowException` for a backend that was not
compiled in — check first, or take the default.

## Graphics interop

```cpp
window->getVulkanExtensions();      // required instance extensions
window->getGLProcAddress("glClear");
window->getMetalLayer();            // CAMetalLayer*
window->getWindowInstance();        // SDL_Window* / GLFWwindow* / X11 Window / wl_surface*
window->getNativeDisplayHandle();   // X11/Wayland only, else nullptr
```

## Size, pixels and scale

```cpp
const wma::WindowDetails* logical = window->getWindowDetails();   // window units: what input is reported in
const wma::FramebufferSize pixels = window->getFramebufferSize(); // what a swapchain is sized from
const f32 scale = window->getContentScale();                      // the display's scale setting
```

| Platform | `pixels / logical` | `getContentScale()` |
|---|---|---|
| macOS (SDL3, GLFW) | 2 on Retina | 1 |
| Windows at 150% (SDL3, GLFW) | 1 | 1.5 |
| Android (SDL3) | 1 | The display density, e.g. 2.625 |
| Native X11, native Wayland, WASM | The buffer scale | 1 |

UI that should look the same size on every display is `logical / getContentScale()` units wide, drawn
`pixels / logical * getContentScale()` pixels to the unit.

## Clipboard

```cpp
if (window->isClipboardSupported()) {
    window->setClipboardText("copied");              // false: not taken
    const std::string text = window->getClipboardText();  // "" when empty or unreadable
}
```

Call both on the event thread, from the handler of the key or button press that asked for it.

| Backend | Notes |
|---|---|
| SDL3, GLFW | The platform's own clipboard. |
| Native X11 | `CLIPBOARD`: `UTF8_STRING`, `text/plain`, `TEXT`, and Latin-1 `STRING` for old clients. Reads large text in chunks (INCR); sends one reply, so text over what one request carries is not offered. |
| Native Wayland | `wl_data_device`. `setClipboardText()` is `false` until the seat has delivered a key or button press: the compositor only accepts a selection with that event's serial. |

Text over 16 MiB is not read. Reading waits about half a second for another application to answer and gives up on a transfer that takes over two seconds. The
window must keep calling `pollEvents()` for as long as the text it set should stay available to other applications.
Where `isClipboardSupported()` is `false`, keep a clipboard of your own.

## Software rendering

With `GraphicsAPI::CPU`:

```cpp
wma::SoftwareFramebuffer fb = window->lockFramebuffer();
if (fb.valid()) {
    for (i32 y = 0; y < fb.height; ++y) {
        auto* row = reinterpret_cast<u32*>(
            static_cast<u8*>(fb.pixels) + static_cast<size_t>(y) * fb.pitch);
        for (i32 x = 0; x < fb.width; ++x)
            row[x] = 0x00FF8000;      // XRGB8888
    }
    window->presentFramebuffer();
}
```

Pixels are 32-bit; channel order is backend-defined. Always go through `pitch`,
never `width * 4`.

With `WindowDetails::vsync` and `targetFPS = 0`, `presentWaitsForDisplay()` says whether the loop is held to the refresh
by blocking:

| Backend | Present (`swapBuffers()`) | `process()` |
|---|---|---|
| Wayland | `readyToPresent()` is false until the frame callback | no cap |
| X11 + X Present | `readyToPresent()` is false until the vblank-synchronised copy completes; no tearing | no cap |
| SDL3 | vsynced window surface, if the driver accepts it | no cap |
| X11 server without Present or MIT-SHM pixmaps, SDL3 without surface vsync | does not wait; can tear | caps at `displayRefreshHz()` (60 where unknown) |

Set `targetFPS` for another rate. A software loop is paced by `readyToPresent()` instead of a wait: a frame is drawn only once the platform has shown the last one, and the loop sleeps in `waitEvents()` until it has, whether it runs in `process()` or not. A stalled or hidden output therefore stops the loop at no cost, rather than ticking.
X11 reads `vsync` when the window is created.

## Errors

Everything derives from `wma::WMAException`. Catch most-derived first:
`WindowException`, `GraphicsException`, `InputException`, `AudioException`.
