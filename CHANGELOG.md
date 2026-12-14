# Changelog

All notable changes to libwma are documented in this file.

## [1.0.0-rc.1]

The first release candidate of 1.0. Code written against 0.12.0 compiles against it, save a forward declaration of an
input callback (see Changed). From 1.0.0 on it follows Semantic Versioning, as [docs/stability.md](docs/stability.md)
describes. Aura3D 1.0 requires it.

### Added

- `docs/stability.md`: what the version number promises, what is public API, and how deprecation works.
- `VERSION` may carry a pre-release part (`1.0.0-rc.1`); `WMA_VERSION_PRERELEASE` holds it (`"-rc.1"`, empty for a
  release) next to `WMA_VERSION_MAJOR`, `_MINOR` and `_PATCH`.

### Changed

- The version comes from `VERSION` alone; `CMakeLists.txt` no longer repeats it.
- `FrameTimer`'s constants are `wma::detail::kMinFrameMilliseconds` and `kSpinBeforeDeadline`; the `LIMIT_TARGET_FPS_TOLERANCE` and `LIMIT_SPIN_LOOP_DURATION` macros are gone, and the include guard is `WMA_CORE_FRAME_TIMER_HPP`.
- `WMA_VERSION_STRING_FULL` carries the pre-release part (`"1.0.0-rc.1"`).
- The six input callbacks were one struct written six times; they are now one template, `wma::BasicInputCallback<Args...>`,
  and `InputCallback`, `KeyEventCallback`, `TextInputCallback`, `MoveInputCallback`, `ScrollInputCallback` and
  `TouchInputCallback` are its aliases. `from()`, `valid()`, `Fn` and calling them are unchanged; a forward declaration
  such as `struct wma::KeyEventCallback;` no longer compiles.
- CI runs the tests under AddressSanitizer and UndefinedBehaviorSanitizer.

### Fixed

- A key, mouse, touch or text handler that replaced or cleared its own binding ran on freed memory (a menu opening on the key that opens it, say). A callback now holds its closure while it runs, wherever it is called from. `test_listener_reentrancy` covers it under AddressSanitizer.
- `FrameTimer` spun for 2 µs before a frame's deadline where 2 ms was meant, so every capped frame ended on a late `sleep_for()`: 59.78 fps for a 60 fps cap. It now spins the last 100 µs: 59.99 fps for 0.3% of a core, where 2 ms cost 11.7%.
- Wayland: a software framebuffer that could not be allocated during a resize threw through libwayland's dispatch. It is logged, and drawing waits for the next configure. Its size is computed in 64 bits, so a window too large for a `wl_shm` pool is refused instead of overflowing, and
  it is no longer cleared: the new memory reads as zeros already, and clearing wrote about 100 MB per resize at 4K.
- ALSA: a write that took part of a period dropped the rest of it.
- SDL3 audio: a request for part of a frame would start the next mix mid-frame and swap the channels from then on.

## [0.12.0]

### Added

- `process()` can hand its callback a `wma::Frame`: `dt` and `time` in seconds, the iteration `index`, the framebuffer `size` with `aspect()`, and `resized`, true on the first iteration and after a resize or size change. `process()` with a callback that takes nothing still works.
- `FrameTimer::frameStart()`.

## [0.11.0]

### Added

- `wma::ResizeWatch` and `wma::ExposeWatch`: each reader sees every resize or expose once.
- `WindowState::Occluded`, read with `WindowFlags::isOccluded()`: nothing of the window is on screen though it is not minimized. Set from Wayland's suspended state, SDL3's occlusion events and X11's `_NET_WM_STATE_HIDDEN`.
- `IWindowManager::readyToPresent()`: false while the last presented frame is not yet shown, or no buffer is free (on Wayland: vsynced OpenGL and Vulkan; software on Wayland and X11). A renderer draws nothing until it is true, and `waitEvents()` returns when it becomes so.
- `IWindowManager::framePresented(PresentPacing)`: a Vulkan or Metal renderer calls it after each present, saying whether that present waits for the display. Wayland paces on the mode the swapchain really has.

### Changed

- `process()` no longer calls `swapBuffers()`. The callback calls it, after a frame that drew.
- `swapBuffers()` is OpenGL's swap only, and never blocks. Pacing is `readyToPresent()`, and `basic_window` waits on it.
- **`WindowFlags::minimized` and `focused` are replaced by `WindowFlags::state`**, a `WindowState` bit set (`Minimized`, `Occluded`, `Focused`). Read it with `isMinimized()`, `isOccluded()` and `isFocused()`.
- `WindowFlags::resized` is replaced by `resizeCount`, which only grows. Read it through a `ResizeWatch`; backends raise it with `markResized()`.

### Fixed

- A hidden window no longer freezes a Wayland renderer whose present waits for the display. OpenGL now swaps with interval 0, and nothing is presented while a frame is still on its way. The headless test compositor covers it, as the Xvfb test covers X11's `readyToPresent()` and `_NET_WM_STATE_HIDDEN`.
- X11: an iconified window under XWayland was never reported, so Vulkan crawled at one frame a second.
- X11 never reported a minimized window. An unmapped window is now `minimized`.
- SDL3: a pixel-density change alone now counts as a resize.
- Android: the surface at creation is the `surfaceLost` baseline, so a renderer no longer rebuilds it at once.

## [0.10.0]

### Added

- `selectUsableBackend()`: the preferred backend if it can run here, else the first that can (SDL3, Wayland, X11, GLFW).
- `WMA_CPU_LEVEL`: x86-64 microarchitecture level for Release builds that are shipped. New `linux-dist` preset sets it.

### Changed

- **The X11, Wayland and ALSA backends bind their system libraries with `dlopen()`.** libwma no longer links libX11, libXext, libXi, libXrandr, libXpresent, libGLX, libwayland-client, libwayland-cursor, libwayland-egl, libxkbcommon, libEGL or libasound, so a program that uses it starts on a machine that lacks any of them. Their headers are still needed to build. A missing library costs only its feature: no X Present, XInput2 or RandR (the same fallbacks as a server without the extension), no OpenGL, no Wayland cursor theme or keyboard decoding, and for ALSA the audio chain moves on to the next backend.
- `isBackendAvailable()` also checks that libX11 (X11) or libwayland-client (Wayland) can be loaded.
- Wayland needs libwayland-client 1.20 or newer at run time (`wl_proxy_marshal_flags`). wma carries its own copies of wayland.xml's interface tables, named `wma_wl_*_interface`.
- The installed CMake package no longer asks for X11, Wayland, EGL, xkbcommon or ALSA packages, and links only libdl.
- `linux-dist` builds without LTO: an archive of LTO objects links only with the exact compiler that built it.

## [0.9.0]

### Added

- X11 CPU windows with `WindowDetails::vsync` are paced to the display. The present goes through the Present extension, so `swapBuffers()` waits for the vblank and the frame does not tear; a server without Present or shared pixmaps falls back to a loop cap at the refresh rate. `IWindowManager::presentWaitsForDisplay()` reports which one a window got, and `displayRefreshHz()` the rate of the display it is on. libXrandr and libXpresent are now dependencies of the X11 backend.
- `WindowFlags::textInputDismissed`: the platform closed the on-screen keyboard itself (Android's back gesture). SDL3 used to go on believing text input was on, so the keyboard could not be raised again.

### Changed

- **Licensing.** `LICENSE` is the full Apache-2.0 text (it was the short header). New `NOTICE` and `THIRD_PARTY_LICENSES.md`; `cmake --install` puts all three in `share/doc`.

### Fixed

- SDL3: `getWindowDetails()` kept the size the window was asked for until a resize event came. Android sends none for a window created at its surface's size, or for a surface that came back at another size, so an app started in portrait laid itself out for the landscape default and drew into part of the screen. The size is read from SDL itself.
- A CPU window with `WindowDetails::vsync` ran uncapped. Where the present cannot wait, `process()` now caps the loop at the display's refresh rate (60 Hz where unknown), and re-reads it when the window changes monitor or the mode changes.
  - **Wayland:** `swapBuffers()` of a vsynced CPU window waits (up to 100 ms, cut short by input; one refresh if nothing was presented) for the compositor's frame callback. The present refused frames but the loop around it spun.
  - **SDL3:** asks for a vsynced window surface and warns when it cannot get one.
- `SdlWindowManager::waitUntilWindowReady()` waited at least 200 ms for Android's surface to settle, all of it a blank screen on resume; it polls every 16 ms and settles after about 80 ms.
- SDL3: a finger the system cancelled (`SDL_EVENT_FINGER_CANCELED`: an Android edge swipe, a palm) was dropped, so no `TouchListener` up action came for it and anything tracking fingers kept it forever. It is reported as an up.

## [0.8.0]

### Added

- `IWindowManager::isClipboardSupported()`, `getClipboardText()` and `setClipboardText()`: the system clipboard as UTF-8 text. SDL3 and GLFW use the platform's own; native X11 owns and reads the `CLIPBOARD` selection, including text sent in chunks; native Wayland uses `wl_data_device`, taking the serial of the latest key or button press from the events it delivers. A custom `WaylandSurfaceRole` gets it too, since it shares the same window manager.

## [0.7.1]

### Fixed

- Android's Back button was not a key at all, so an application could not close a dialog with it. The SDL3 backend now reports it as `KEY_ESCAPE`.

## [0.7.0]

### Added

- `SystemCursor::Pointer`, `Text` and `Grabbing`: a hand, an I-beam and a closed hand, on the Wayland, X11, SDL3 and GLFW backends. GLFW has no closed hand and shows the open one.

### Changed

- `.gitignore` with some more stuff to not track

## [0.6.1]

### Changed

- `GlfwWindowManager` no longer asks GLFW for the framebuffer size and the content scale on every call. On X11 each of those is a round trip to the server, `getContentScale()` made three of them, and a UI asks for both every frame: about 30 µs a frame, against a few nanoseconds now. They are read when GLFW reports a resize or a scale change, and at window creation.

## [0.6.0]

### Added

- `IWindowManager::getContentScale()`: the display's own scale setting, which `getFramebufferSize()` leaves out. On Android the surface is as many pixels as the window, so a 2.625x phone looked 1x to a consumer comparing the two sizes. The SDL3 backend returns SDL's display scale divided by the pixel density; GLFW returns its content scale divided by the framebuffer ratio, so macOS does not count Retina twice. 1 on native X11, native Wayland and WASM.

## [0.5.5]

### Fixed

- `WindowBackend::X11` flickered black while resizing, with OpenGL and CPU. The window kept the default `ForgetGravity`, so a compositor dropped its contents on every resize step, and OpenGL windows also had a black background pixel the server painted over them before the next frame. Windows now use `NorthWestGravity` and no background.
- `WindowBackend::X11` with `GraphicsAPI::CPU` had no pacing: every frame was copied through the X socket with `XPutImage` and nothing waited for the server, so an uncapped rasterizer could flood it and resizing reallocated the image on every `ConfigureNotify`. It now presents through two MIT-SHM slots like the Wayland backend's `wl_shm` pool: `lockFramebuffer()` returns an invalid framebuffer while both are still being read, and the server's completion event frees one. Falls back to `XPutImage` when the server cannot attach a segment (remote display, separate IPC namespace). Needs libXext.
- `MouseListener::setCursorEnabled(false)` only hid the pointer on X11 and Wayland, so a camera stopped turning once it hit the screen edge or left the window. X11 now grabs the pointer and reads XInput2 raw motion, released when focus is lost; Wayland locks it with `zwp_pointer_constraints_v1` and reads `zwp_relative_pointer_v1`, falling back to hiding it on a compositor without them. Needs libXi on X11.

## [0.5.4]

### Fixed

- `WindowBackend::GLFW` on Wayland decided whether to disable `GLFW_WAYLAND_LIBDECOR` by checking only whether the compositor *advertises* `zxdg_decoration_manager_v1`, not whether it actually negotiates server-side decoration for a real window. wlroots-based compositors (Hyprland among them) commonly advertise the protocol and still hand windows client-side decoration, so wma left libdecor enabled expecting the server to draw the frame — and libdecor, lacking an installed plugin, silently drew nothing. `selectWaylandFrame()` now also checks whether libdecor actually has a plugin to draw with (`WaylandDecorationProbe::libdecorHasPlugin()`, resolved via `$LIBDECOR_PLUGIN_DIR` or the directory libdecor was built to use) and disables libdecor whenever one isn't installed, falling back to GLFW's own built-in frame, which needs no plugin.

## [0.5.3]

### Fixed

- `WindowBackend::GLFW` now asks for the X11 platform before `glfwInit()`, falling back to GLFW's own auto-selection only if X11 is genuinely unavailable. GLFW's default auto-selection can silently pick Wayland even on a system where X11 works fine, and wma's GLFW backend only has native move/resize (so `ClientSide` decoration, `setHitTest()`) on X11; on at least one driver/compositor combination GLFW's Wayland EGL path also failed outright where X11/GLX worked. Previously-reported "GLFW has no window decoration" and "GLFW doesn't work with OpenGL" were both this.
- `GlfwWindowManager` swallowed GLFW's own error description on failure, down to a generic "Failed to create GLFW window" with no reason. Both `glfwInit()` and `glfwCreateWindow()` failures now include GLFW's actual message via `glfwGetError()`.
- `GLFWMouseListener`/`GLFWKeyboardListener` cached their own copy of the raw `GLFWwindow*`; on window destruction their own destructors ran *after* `GlfwWindowManager::destroy()` had already called `glfwTerminate()`, each calling GLFW functions on a dangling handle post-termination (five harmless-but-spurious "GLFW library is not initialized" errors on every shutdown). The window manager now clears both listeners' cached handles before terminating.
- `docs/windowing.md`'s window-backend/graphics-API table claimed all four backends support all four graphics APIs; `GraphicsAPI::CPU` has always thrown on GLFW (no software-blit path). Corrected.

## [0.5.2]

### Fixed

- Native Wayland's `GraphicsAPI::CPU` path had no pacing and no release tracking: an uncapped rasterizer could flood the compositor with commits, and resizing destroyed the displayed buffer on the spot, flickering on every drag event. Now double-buffered and `wl_surface.frame`-paced.
- `WMA_ENABLE_SDL=ON` with `WMA_ENABLE_GLFW=ON` on Linux failed to link: both vendor their own copy of the same Wayland protocol tables, so an executable pulling in both static libraries hit a duplicate-symbol error. Now linked with `--allow-multiple-definition` in that case, since the two copies are identical.
- Two harmless `-Wmissing-field-initializers` warnings (Debug builds): `wl_pointer_listener` and `xdg_toplevel_listener` gained newer, optional callbacks this library has no use for; the aggregate initializers correctly leave them null and now say so instead of warning.

### Changed

- `linux-debug`/`linux-release` presets build with `WMA_ENABLE_GLFW=ON`, matching Windows and macOS.

## [0.5.1]

### Fixed

- SDL3 on a Wayland compositor without xdg-decoration (GNOME, Weston) falls back to `ClientSide`, as native Wayland does. SDL's frame there is libdecor's, which draws nothing without a plugin, so a `ServerSide` window had no frame and could not be moved.
- GLFW on such a compositor draws its built-in frame instead of libdecor's, for the same reason. GLFW exposes no `xdg_toplevel`, so it cannot take an application-drawn title bar there.

## [0.5.0]

### Added

- Window controls through `IWindowManager`: minimize, maximize, restore, title, close request, and maximized-state query.
- `IWindowManager::setHitTest()`: the application reports client, caption and border regions; every backend moves, resizes, shows resize cursors and maximizes on a caption double-click natively -- xdg-shell on Wayland, EWMH on X11 and GLFW-on-X11, `SDL_SetWindowHitTest` on SDL3 (SDL on Wayland moves through its own seat pointers). A title-bar press becomes a move only after 4 px of travel, so a drag never counts towards a double-click. Frame presses never reach the mouse listener. GLFW off X11, or older than 3.4, keeps its own frame, since GLFW exposes no native move there.
- `WindowDetails::decorationMode` and `getDecorationMode()` let applications own decoration rendering. Wayland negotiates with xdg-decoration and reports the compositor's choice.
- `MouseListener::setSystemCursor()` selects the default arrow or a resize cursor (`SystemCursor`) on every backend.

### Changed

- Custom `IWindowManager` implementations must implement `close() noexcept` to signal `shouldClose()` without destroying native resources. Rebuild consumers against the new interface.
- X11 and GLFW cache the maximized state from window-manager events, so `isMaximized()` costs no X server round trip per call.
- X11 interns its atoms in one round trip at window creation; `setTitle()` makes none.
- Wayland resolves each cursor image from the theme once instead of on every cursor change.
- Requires ink 0.6 (`std::max` replaces the removed `INK_MAX`).

### Fixed

- OpenGL windows request a 3.3 core context instead of 4.6, which Mesa (4.5) refused. NVIDIA then returns exactly 3.3 and Mesa 4.5, so clients must not assume more. Android requests OpenGL ES 3.0, as Emscripten does, instead of a desktop profile it cannot create.
- Wayland: a zero-size configure after maximize or fullscreen restores the last floating size instead of keeping the larger one.
- An explicit `-Dink_DIR` is honoured instead of being overwritten by the per-platform default.

## [0.4.0]

### Added

- C++ linting with `clang-tidy-21` and formatting with `clang-format-21`, matching Aura3D's rules, with local commands and CI checks for changed code
- `IWindowManager::waitEvents(timeoutMs)`: `pollEvents()` that first sleeps up to `timeoutMs` for an event, for a client that redraws only on change and so has no frame to block on. Wayland waits on the display fd, X11 on the connection, GLFW through `glfwWaitEventsTimeout`, SDL3 through `SDL_WaitEventTimeout`; under Emscripten it never waits, since the browser owns the loop

### Fixed

- ALSA: clear the running flag only after the writer thread is joined. `isRunning()` reported false during the join window, so a caller using it to decide that no mix callback could be executing -- the documented postcondition, and what the SDL and null backends already provided -- could free memory the callback was still reading

## [0.3.2]

### Changed

- `wma_docs`: a source-only custom target that lists `docs/*.md`, `README.md` and `CHANGELOG.md` so IDEs that build their project tree from CMake show the documentation. Not a build input; nothing depends on it

## [0.3.1]

### Fixed

- **Wayland: the compositor's keymap decides which key an event names.** The backend read the evdev keycode as a fixed QWERTY position, so it was correct only on a `us` layout: Dvorak, AZERTY and Colemak all reported the wrong key, and a virtual keyboard -- which assigns whatever keysyms it likes to whatever keycodes it likes -- produced nonsense. Anything typed through `wtype` began with keycode 1, which the position table calls Escape, so the first keystroke into a UI dismissed whatever had focus. Keys now resolve through `xkb_state_key_get_one_sym()` and the keysym table (`mapWaylandKeysym()`, the same mapping `mapX11Key()` uses, since xkbcommon reuses X11's keysym values). The position table is kept as `mapWaylandKey()` for the window before the compositor has sent a keymap, and for a keysym the table does not name -- a caller binding physical keys is better served by a position than by `KEY_UNKNOWN`
- `wma_test_wayland_keymap` covers it: xkbcommon compiles a keymap from a string, so the whole path is testable with no compositor and no seat

## [0.3.0]

### Added

- **Wayland: application-owned surface roles.** `createWaylandWindowManager(details, api, role)` takes an optional `WaylandSurfaceRole` -- a virtual interface a consumer implements to claim a fresh, uncommitted `wl_surface` for something other than an `xdg_toplevel`. libwma keeps the connection, the surface, seat input, event dispatch and native rendering handles; the role owns its own protocol objects, configure acknowledgement, logical dimensions, scale and close state (`attach()`/`rebind()`/`configured()`/`shouldClose()`), so a consumer such as libaurashell can build layer-shell surfaces (panels, overlays, lock screens) without libwma linking layer-shell protocol headers itself. `createWindow()` skips `xdg_wm_base`/`xdg_toplevel` entirely when a role is supplied and blocks on `role->configured()` in its place; that initial-configure wait now also throws a `WindowException` if the surface is asked to close before it ever configures, rather than spinning on `wl_display_dispatch` forever. New `IWindowManager::transparentFramebuffer()` (defaults `false`) and the Wayland backend's `getFramebufferSize()` defer to the role's own `transparentFramebuffer()`/`bufferScale()` -- the latter scales `WindowDetails`' logical width/height, since a role can run fractional-scale bookkeeping the base manager has no visibility into. Custom roles currently support `GraphicsAPI::Vulkan` only; any other API throws a `GraphicsException` at `createWindow()` rather than opening a surface nothing can draw into. Aura3D's `Engine` takes the factory through its own `(config, configPath, factory)` constructor, keeping layer-shell policy a consumer concern. Documented in `docs/wayland-surface-roles.md`

## [0.2.1]

### Changed

- **Breaking: `<wma/core/BuildConfig.hpp>` is gone.** `WMA_HAS_*` and
  `WMA_VERSION_*` are now PUBLIC compile definitions on `wma::wma` instead of
  a CMake-generated header. The header could not survive the single-prefix
  install below: one `include/` tree serves every platform, so a generated
  header could only hold one platform's answers -- a Linux consumer would
  have read `WMA_HAS_X11` off whichever build installed last. Delete the
  include; the macros arrive from the target, spelled and valued exactly as
  before (`#if WMA_HAS_X11` still works, all flags defined as 0 or 1).
  `<wma/wma.hpp>` now `#error`s if they are absent, so including it without
  linking `wma::wma` fails loudly instead of silently reporting every backend
  as unavailable
- Every platform now installs into **one prefix** instead of a per-platform
  directory: headers once in `<prefix>/include`, and the library ABI-tagged as
  `libwma_linux_x86_64.a`, `libwma_android_arm64_v8a.a`, `libwma_wasm32.a`.
  Each build contributes `wma-targets-<tag>.cmake` plus its own
  `wma-deps-<tag>.cmake` -- the per-platform `find_dependency()` calls had to
  move out of `wmaConfig.cmake` for the same reason as the header, since a
  shared config would carry whichever build ran last and a Linux consumer
  would skip `find_dependency(X11)`. The version file is `ARCH_INDEPENDENT`

### Fixed

- `AlsaAudioDevice`: periodic audible pops on a CPU-contended machine. The writer thread ran at ordinary priority with no core of its own, so a busy render thread could starve it past its ~21ms period; the underrun that followed was recovered (`snd_pcm_recover`) but still audible, and silently so — the recovery call passes ALSA's own `silent` flag, so nothing showed up in the log either. Three changes: `kPeriodsOfLatency` raised from 2 to 3, so a missed wakeup is absorbed as latency instead of a dropout; the writer thread now requests `SCHED_FIFO` (best-effort — silently a no-op without `CAP_SYS_NICE`, the common case in a container); and it pins itself to the last CPU via `pthread_setaffinity_np` (skipped below two cores) so unrelated CPU-bound work is scheduled onto a *different* core rather than merely outranked on the same one

## [0.2.0]

### Added
- Audio output (`wma::IAudioDevice`), a peer of `IWindowManager`: it owns the platform device and the thread that drives it, and hands the consumer one job — fill a buffer of interleaved floats through `setMixCallback()`. Decoding, mixing and 3D panning are platform-independent maths and deliberately stay above this layer (in Aura3D's `AudioEngine`). Three backends: `AlsaAudioDevice` (native Linux via `libasound`, lowest latency, gated by the new `WMA_ENABLE_ALSA` and forced off on Android/WASM/Windows/Apple), `SDLAudioDevice` (the universal path, and the only one on Android/WASM/Apple where SDL3 *is* the native route to AAudio/OpenSL ES/Web Audio/CoreAudio; uses `SDL_InitSubSystem` so it coexists with a window manager's video subsystem), and `NullAudioDevice` (always compiled, never fails to open, and exposes `renderFrames()` so tests can drive a mixer with no device and no clock — the audio analogue of the inert `TouchListener`). `openAudioDevice()` degrades through the chain until one opens, ending at Null, so a machine with no sound hardware yields a silent device rather than an error; `createAudioDevice()`/`getDefaultAudioBackend()`/`isAudioBackendAvailable()`/`audioBackendName()` mirror the windowing factory. **`AudioBackend` is a separate axis from `WindowBackend`** — GLFW/X11/Wayland are display protocols with no audio API of their own, so any window backend pairs with any audio backend, and audio backends accordingly live in their own `audio/backends/<name>/` tree rather than under the windowing one
- Apple support (macOS & iOS): `GraphicsAPI::Metal` opens a window whose drawing surface is a `CAMetalLayer`, reached through the new `IWindowManager::getMetalLayer()`; SDL3 supplies it via `SDL_Metal_CreateView` (macOS and iOS), GLFW via `src/platform/apple/AppleMetalLayer.mm`, which hosts a layer in the window's `NSView` (macOS only — GLFW has no iOS port). `cmake/Platform.cmake` forces `WMA_ENABLE_X11`/`WMA_ENABLE_WAYLAND` off on Apple (neither can host a Metal layer) and GLFW off on iOS; `cmake/Dependencies.cmake` resolves `ink` from a `macos/debug|release` or `ios` prefix; `WMA_HAS_METAL` in `BuildConfig.hpp` reports whether a build can honour the request at all; new `macos-debug`/`macos-release`/`ios` CMake presets and `macos-build`/`ios-build` CI jobs. X11, Wayland and non-Apple SDL3/GLFW builds reject the request with a `GraphicsException` naming the reason rather than opening a window nothing can draw into. This extends 0.1.0's graphics-API support (OpenGL, Vulkan, software/CPU) with Metal, and its cross-platform support (Linux, Windows, macOS, Android, WebAssembly) with iOS
- Text input (`KeyboardListener::setTextInputAction()`), delivering the *characters* a keystroke produced rather than the physical key that moved — which is the only thing a text field can correctly consume, since Shift+2 is `@` or `"` depending on layout and a compose sequence is several keys and one character. Implemented on all four backends: SDL3 (`SDL_EVENT_TEXT_INPUT`), GLFW (`glfwSetCharCallback`), X11 (`Xutf8LookupString` against a per-window XIM/XIC, falling back to `XLookupString` where no input method is running) and Wayland (xkbcommon built from the compositor's keymap — which the backend previously discarded outright, `close(fd)` — plus `xkb_compose_state` so dead keys and Compose work). Characters arrive as decoded `wma::Codepoint` scalar values, not borrowed byte buffers, so a callback never has to reason about the lifetime of the platform's string; the three backends that hand over UTF-8 decode through the new `wma::utf8::decode()`, which drops malformed bytes while preserving the well-formed characters around them (covered by the new `tests/test_utf8.cpp`, and `enable_testing()` now actually registers the suite with CTest)
- `IWindowManager::setTextInputEnabled()`/`isTextInputEnabled()`: gates the platform's text machinery, and on Android/iOS is what raises and dismisses the on-screen keyboard — hence a request rather than always-on, since a soft keyboard must not cover the screen until a field wants typing. Backends with nothing to gate record the request and deliver text regardless, so a caller behaves identically everywhere
- `KeyboardListener::setKeyEventAction()`: one subscription to *every* key, alongside (not instead of) the per-key binding table. An overlay needs Tab, the arrows, Home/End, Backspace, Delete, Enter and Escape at once, and claiming a binding slot for each would evict whatever the application bound to them; both fire. Events carry `KeyState` (`Pressed`/`Repeat`/`Released`) and `KeyModifiers` — auto-repeat is reported to this stream but deliberately *not* to the binding table, so a held key keeps a text field deleting without re-firing a bound jump. `isKeyDown()`, `modifiers()` and `releaseAllKeys()` round it out; modifiers are derived from the tracked press/release stream rather than each backend's own mask, which the four disagree on in both layout and sampling time. X11 enables detectable auto-repeat so a held key stops arriving as synthetic release/press pairs, and focus loss clears held keys on SDL/X11/Wayland so a modifier held through an Alt-Tab does not stick
- `MouseListener::consumeScrollDelta()`: polls accumulated wheel movement and resets it. A context holds exactly one scroll action, so a second subscriber would displace the first — this is the non-displacing route an overlay needs, mirroring what `getCurrentPosition()` already provides for cursor motion, and it accumulates so a fast flick reads as many notches rather than one
- `IWindowManager::getFramebufferSize()`: the window's drawable size in *pixels*, as opposed to `WindowDetails`' logical width/height — the two differ by the backing scale factor, and a renderer that sizes its surface from the logical value draws a quarter of a Retina window stretched over the whole of it. SDL3 and GLFW override it (`SDL_GetWindowSizeInPixels`/`glfwGetFramebufferSize`); X11 and Wayland inherit a default that returns the logical size, which is correct where there is no separate backing-store scaling

### Changed
- Dropped the explicit `ink::threading` link: `ThreadPool`/`WorkerThread` are back in `ink::ink` as of ink 0.3.0, so linking `ink::ink` is sufficient again on every platform. The `if(NOT EMSCRIPTEN)` guard around that link is gone with it — ink now carries `-pthread` on Emscripten unconditionally, so **a page serving a WASM build of wma must send COOP/COEP** (`Cross-Origin-Opener-Policy: same-origin`, `Cross-Origin-Embedder-Policy: require-corp`) or the module will not instantiate. Requires ink >= 0.3.0; `ink::threading` no longer exists to link against

## [0.1.0]

### Added
- Multiple window-management backends: GLFW, SDL3, X11, Wayland
- Multiple graphics API support: OpenGL, Vulkan, and software (CPU) rendering
- Cross-platform support: Linux, Windows, macOS, Android (SDL3) and WebAssembly (SDL3)
- Parallel software rendering (`parallelFill()`) spreading CPU pixel work across hardware threads, falling back to a single-threaded row dispatch on WebAssembly (so the WASM build needs neither `ink::threading` nor `-pthread`/SharedArrayBuffer/COOP-COEP)
- Keyboard, mouse and touch input listeners with zero-alloc, layered input contexts
- Wayland server-side decorations via `xdg-decoration-unstable-v1`
- CMake presets for desktop (Linux/Windows debug & release), Android and WASM builds
- `find_package(wma)` CMake package config with runtime/compile-time backend querying (`BuildConfig.hpp`), linking `ink::ink` and `ink::threading` explicitly
- Windows support: `cmake/Platform.cmake` sets `NOMINMAX`/`WIN32_LEAN_AND_MEAN` and, under MSVC, `/EHsc`/`/utf-8`/`/Zc:__cplusplus`; `cmake/Dependencies.cmake` forces `WMA_ENABLE_X11`/`WMA_ENABLE_WAYLAND` off there (only SDL3/GLFW exist on Windows); the `windows-debug`/`windows-release` CMake presets enable `WMA_ENABLE_SDL`/`WMA_ENABLE_GLFW`
- Release pipeline: tagging `vX.Y.Z` runs `.github/workflows/release.yml`, packaging `libwma.a`/`wma.lib` (+ public headers + CMake package config) for Linux, Android, WebAssembly and Windows, attaching one archive per platform to a draft GitHub Release
- Windows CI: a `windows-build` job (`.github/workflows/ci.yml`) builds wma on `windows-latest` via Ninja + `ilammy/msvc-dev-cmd`/`seanmiddleditch/gha-setup-ninja`, building its `ink` dependency from source since the `vulkan-dev` container image (used for Linux/Android/WASM) has no Windows equivalent
