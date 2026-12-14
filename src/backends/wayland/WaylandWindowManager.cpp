#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

// clang-format off
// Must precede every Wayland header: it redirects libwayland's inline wrappers to the run-time loader.
#include "backends/wayland/WaylandApi.hpp"
// clang-format on
#include "wma/backends/wayland/WaylandWindowManager.hpp"
#include "backends/wayland/WaylandClipboard.hpp"
#include "wma/backends/wayland/protocols/pointer-constraints-unstable-v1-client-protocol.h"
#include "wma/backends/wayland/protocols/relative-pointer-unstable-v1-client-protocol.h"
#include "wma/exceptions/WMAException.hpp"

#include <ink/Inkogger.h>

#include <chrono>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <limits>
#include <poll.h>
#include <span>
#include <sys/mman.h>
#include <unistd.h>
#include <utility>

#ifdef WMA_WAYLAND_HAS_GL
#include <EGL/egl.h>
#include <wayland-egl.h>
#endif

namespace wma
{

namespace
{

//! Create an anonymous, sized, CLOEXEC file suitable for wl_shm.
int createAnonymousFile(off_t size)
{
    int fd = memfd_create("wma-shm", MFD_CLOEXEC);
    if (fd < 0)
        return -1;
    if (ftruncate(fd, size) < 0)
    {
        ::close(fd);
        return -1;
    }
    return fd;
}

} // namespace

const wl_registry_listener WaylandWindowManager::registryListener_ = {handleRegistryGlobal, handleRegistryGlobalRemove};

const wl_seat_listener WaylandWindowManager::seatListener_ = {handleSeatCapabilities, handleSeatName};

const xdg_wm_base_listener WaylandWindowManager::xdgWmBaseListener_ = {handleXdgWmBasePing};

const xdg_surface_listener WaylandWindowManager::xdgSurfaceListener_ = {handleXdgSurfaceConfigure};

//! Every event of the version bound in handleRegistryGlobal() needs a handler: libwayland aborts on a null one.
const xdg_toplevel_listener WaylandWindowManager::xdgToplevelListener_ = {
    .configure = handleXdgToplevelConfigure,
    .close = handleXdgToplevelClose,
    .configure_bounds = handleXdgToplevelConfigureBounds,
#ifdef XDG_TOPLEVEL_WM_CAPABILITIES_SINCE_VERSION
    .wm_capabilities = handleXdgToplevelWmCapabilities,
#endif
};

const zxdg_toplevel_decoration_v1_listener WaylandWindowManager::xdgToplevelDecorationListener_ = {
    handleXdgToplevelDecorationConfigure};

const wl_buffer_listener WaylandWindowManager::bufferListener_ = {handleBufferRelease};

const wl_callback_listener WaylandWindowManager::frameCallbackListener_ = {handleFrameDone};

WaylandWindowManager::WaylandWindowManager(const WindowDetails &windowDetails, GraphicsAPI graphicsAPI,
                                           std::unique_ptr<WaylandSurfaceRole> role)
    : role_(std::move(role)), display_(nullptr), registry_(nullptr), compositor_(nullptr), surface_(nullptr),
      seat_(nullptr), shm_(nullptr), xdgWmBase_(nullptr), xdgSurface_(nullptr), xdgToplevel_(nullptr),
      xdgDecorationManager_(nullptr), xdgToplevelDecoration_(nullptr), keyboard_(nullptr), pointer_(nullptr),
      eglWindow_(nullptr), eglDisplay_(nullptr), eglContext_(nullptr), eglSurface_(nullptr),
      windowDetails_(windowDetails), windowFlags_{}, graphicsAPI_(graphicsAPI), windowShouldClose_(false),
      configured_(false), floatingWidth_(windowDetails.width), floatingHeight_(windowDetails.height),
      keyboardListener_(std::make_unique<WaylandKeyboardListener>(&windowFlags_)),
      mouseListener_(std::make_unique<WaylandMouseListener>())
{
    mouseListener_->owner_ = this;
    keyboardListener_->setInputSerialSink(&inputSerial_);
}

WaylandWindowManager::~WaylandWindowManager()
{
    WaylandWindowManager::destroy();
}

WaylandWindowManager::WaylandWindowManager(WaylandWindowManager &&other) noexcept
    : role_(std::move(other.role_)), display_(std::exchange(other.display_, nullptr)),
      registry_(std::exchange(other.registry_, nullptr)), compositor_(std::exchange(other.compositor_, nullptr)),
      surface_(std::exchange(other.surface_, nullptr)), seat_(std::exchange(other.seat_, nullptr)),
      seatGlobalName_(std::exchange(other.seatGlobalName_, 0)), shm_(std::exchange(other.shm_, nullptr)),
      xdgWmBase_(std::exchange(other.xdgWmBase_, nullptr)), xdgSurface_(std::exchange(other.xdgSurface_, nullptr)),
      xdgToplevel_(std::exchange(other.xdgToplevel_, nullptr)),
      xdgDecorationManager_(std::exchange(other.xdgDecorationManager_, nullptr)),
      xdgToplevelDecoration_(std::exchange(other.xdgToplevelDecoration_, nullptr)),
      keyboard_(std::exchange(other.keyboard_, nullptr)), pointer_(std::exchange(other.pointer_, nullptr)),
      inputSerial_(std::exchange(other.inputSerial_, 0)), clipboard_(std::move(other.clipboard_)),
      shmPool_(std::move(other.shmPool_)), retiringPool_(std::move(other.retiringPool_)),
      lockedSlot_(std::exchange(other.lockedSlot_, nullptr)),
      frameCallback_(std::exchange(other.frameCallback_, nullptr)),
      framePending_(std::exchange(other.framePending_, false)), eglWindow_(std::exchange(other.eglWindow_, nullptr)),
      eglDisplay_(std::exchange(other.eglDisplay_, nullptr)), eglContext_(std::exchange(other.eglContext_, nullptr)),
      eglSurface_(std::exchange(other.eglSurface_, nullptr)), windowDetails_(other.windowDetails_),
      windowFlags_(other.windowFlags_), graphicsAPI_(other.graphicsAPI_), windowShouldClose_(other.windowShouldClose_),
      configured_(std::exchange(other.configured_, false)), maximized_(std::exchange(other.maximized_, false)),
      pendingMaximized_(std::exchange(other.pendingMaximized_, false)),
      pendingFloating_(std::exchange(other.pendingFloating_, true)),
      pendingSuspended_(std::exchange(other.pendingSuspended_, false)),
      pendingWidth_(std::exchange(other.pendingWidth_, 0)), pendingHeight_(std::exchange(other.pendingHeight_, 0)),
      floatingWidth_(other.floatingWidth_), floatingHeight_(other.floatingHeight_),
      decorationMode_(std::exchange(other.decorationMode_, DecorationMode::ClientSide)),
      pendingDecorationMode_(std::exchange(other.pendingDecorationMode_, DecorationMode::ClientSide)),
      hitTest_(std::move(other.hitTest_)), caption_(other.caption_), captionSerial_(other.captionSerial_),
      keyboardListener_(std::move(other.keyboardListener_)), mouseListener_(std::move(other.mouseListener_))
{
    rebindListeners();
}

WaylandWindowManager &WaylandWindowManager::operator=(WaylandWindowManager &&other) noexcept
{
    if (this != &other)
    {
        destroy();

        role_ = std::move(other.role_);
        display_ = std::exchange(other.display_, nullptr);
        registry_ = std::exchange(other.registry_, nullptr);
        compositor_ = std::exchange(other.compositor_, nullptr);
        surface_ = std::exchange(other.surface_, nullptr);
        seat_ = std::exchange(other.seat_, nullptr);
        seatGlobalName_ = std::exchange(other.seatGlobalName_, 0);
        shm_ = std::exchange(other.shm_, nullptr);
        xdgWmBase_ = std::exchange(other.xdgWmBase_, nullptr);
        xdgSurface_ = std::exchange(other.xdgSurface_, nullptr);
        xdgToplevel_ = std::exchange(other.xdgToplevel_, nullptr);
        xdgDecorationManager_ = std::exchange(other.xdgDecorationManager_, nullptr);
        xdgToplevelDecoration_ = std::exchange(other.xdgToplevelDecoration_, nullptr);
        keyboard_ = std::exchange(other.keyboard_, nullptr);
        pointer_ = std::exchange(other.pointer_, nullptr);
        inputSerial_ = std::exchange(other.inputSerial_, 0);
        clipboard_ = std::move(other.clipboard_);
        shmPool_ = std::move(other.shmPool_);
        retiringPool_ = std::move(other.retiringPool_);
        lockedSlot_ = std::exchange(other.lockedSlot_, nullptr);
        frameCallback_ = std::exchange(other.frameCallback_, nullptr);
        framePending_ = std::exchange(other.framePending_, false);
        eglWindow_ = std::exchange(other.eglWindow_, nullptr);
        eglDisplay_ = std::exchange(other.eglDisplay_, nullptr);
        eglContext_ = std::exchange(other.eglContext_, nullptr);
        eglSurface_ = std::exchange(other.eglSurface_, nullptr);
        windowDetails_ = other.windowDetails_;
        windowFlags_ = other.windowFlags_;
        graphicsAPI_ = other.graphicsAPI_;
        windowShouldClose_ = other.windowShouldClose_;
        configured_ = std::exchange(other.configured_, false);
        maximized_ = std::exchange(other.maximized_, false);
        pendingMaximized_ = std::exchange(other.pendingMaximized_, false);
        pendingFloating_ = std::exchange(other.pendingFloating_, true);
        pendingSuspended_ = std::exchange(other.pendingSuspended_, false);
        pendingWidth_ = std::exchange(other.pendingWidth_, 0);
        pendingHeight_ = std::exchange(other.pendingHeight_, 0);
        floatingWidth_ = other.floatingWidth_;
        floatingHeight_ = other.floatingHeight_;
        decorationMode_ = std::exchange(other.decorationMode_, DecorationMode::ClientSide);
        pendingDecorationMode_ = std::exchange(other.pendingDecorationMode_, DecorationMode::ClientSide);
        hitTest_ = std::move(other.hitTest_);
        caption_ = other.caption_;
        captionSerial_ = other.captionSerial_;
        keyboardListener_ = std::move(other.keyboardListener_);
        mouseListener_ = std::move(other.mouseListener_);
        rebindListeners();
    }
    return *this;
}

void WaylandWindowManager::rebindListeners() noexcept
{
    if (role_)
        role_->rebind(&windowDetails_, &windowFlags_);
    if (keyboardListener_)
    {
        keyboardListener_->setWindowFlags(&windowFlags_);
        keyboardListener_->setInputSerialSink(&inputSerial_);
    }
    if (mouseListener_)
        mouseListener_->owner_ = this;
    const auto rebind = [this](auto *proxy)
    {
        if (proxy)
            wl_proxy_set_user_data(reinterpret_cast<wl_proxy *>(proxy), this);
    };
    rebind(registry_);
    rebind(seat_);
    rebind(xdgWmBase_);
    rebind(xdgSurface_);
    rebind(xdgToplevel_);
    rebind(xdgToplevelDecoration_);
    rebind(frameCallback_);
    //! Buffer listeners point at their own ShmBuffer, not at `this`: the heap-allocated
    //! ShmPool that owns them doesn't move when the unique_ptr holding it does.
}

void WaylandWindowManager::createWindow(const char *windowName)
{
    if (role_ && graphicsAPI_ != GraphicsAPI::Vulkan)
        throw GraphicsException("Custom Wayland surface roles currently require Vulkan");
    if (!wayland::load())
        throw WindowException("libwayland-client.so.0 is not installed; the Wayland backend cannot run");
    display_ = wl_display_connect(nullptr);
    if (!display_)
        throw WindowException("Failed to connect to Wayland display (is WAYLAND_DISPLAY set?)");

    //! Before the registry is read: the data device manager and the seat can arrive in either order.
    clipboard_ = std::make_unique<WaylandClipboard>(display_);

    registry_ = wl_display_get_registry(display_);
    wl_registry_add_listener(registry_, &registryListener_, this);

    wl_display_roundtrip(display_);

    if (!compositor_)
        throw WindowException("Wayland compositor global not available");

    if (!role_ && !xdgWmBase_)
        throw WindowException("xdg_wm_base not available (compositor must support xdg-shell)");

    surface_ = wl_compositor_create_surface(compositor_);

    if (role_)
    {
        role_->attach(display_, surface_, &windowDetails_, &windowFlags_);
    }
    else
    {
        xdgSurface_ = xdg_wm_base_get_xdg_surface(xdgWmBase_, surface_);
        xdg_surface_add_listener(xdgSurface_, &xdgSurfaceListener_, this);

        xdgToplevel_ = xdg_surface_get_toplevel(xdgSurface_);
        xdg_toplevel_add_listener(xdgToplevel_, &xdgToplevelListener_, this);

        xdg_toplevel_set_title(xdgToplevel_, windowName ? windowName : "");
        xdg_toplevel_set_app_id(xdgToplevel_, "wma_app");

        //! Without xdg-decoration, visuals remain the application's responsibility.
        if (xdgDecorationManager_)
        {
            xdgToplevelDecoration_ =
                zxdg_decoration_manager_v1_get_toplevel_decoration(xdgDecorationManager_, xdgToplevel_);
            zxdg_toplevel_decoration_v1_add_listener(xdgToplevelDecoration_, &xdgToplevelDecorationListener_, this);
            const u32 mode = windowDetails_.decorationMode == DecorationMode::ClientSide
                                 ? ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE
                                 : ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE;
            zxdg_toplevel_decoration_v1_set_mode(xdgToplevelDecoration_, mode);
        }
    }

    //! Initial commit, then block until the compositor configures the surface.
    wl_surface_commit(surface_);
    wl_display_roundtrip(display_);
    while (!(role_ ? role_->configured() : configured_))
    {
        if (shouldClose() || wl_display_dispatch(display_) < 0)
            throw WindowException("Wayland surface closed before initial configure");
    }

    if (seat_)
        setupInputDevices();

    switch (graphicsAPI_)
    {
    case GraphicsAPI::OpenGL:
        initEGL();
        break;
    case GraphicsAPI::CPU:
        if (!shm_)
        {
            throw GraphicsException("wl_shm global not available for software rendering");
        }
        allocateShmBuffer(windowDetails_.width, windowDetails_.height);
        break;
    case GraphicsAPI::Vulkan:
        //! The application creates the VkSurfaceKHR from display_ + surface_. Its first present carries this
        //! request, renewed each time a frame is shown: whether a present waits is known only when it is made.
        requestFrameCallback();
        break;
    case GraphicsAPI::Metal:
        //! Named rather than left to the default below purely for the
        //! diagnostic: "unsupported" reads like a build-option problem, when
        //! the truth is that Wayland and Metal exist on disjoint platforms.
        throw GraphicsException("Metal is an Apple-only graphics API and Wayland is a Linux display "
                                "protocol; the two can never pair (use Vulkan/OpenGL/CPU)");
    default:
        throw GraphicsException("Unsupported graphics API for Wayland");
    }
}

void WaylandWindowManager::initEGL()
{
#ifdef WMA_WAYLAND_HAS_GL
    if (!wayland::hasEgl())
        throw GraphicsException("OpenGL on Wayland needs libEGL.so.1 and libwayland-egl.so.1, and one is missing");

    auto eglDisplay = eglGetDisplay(reinterpret_cast<EGLNativeDisplayType>(display_));
    if (eglDisplay == EGL_NO_DISPLAY)
        throw GraphicsException("eglGetDisplay failed on Wayland");

    if (!eglInitialize(eglDisplay, nullptr, nullptr))
        throw GraphicsException("eglInitialize failed on Wayland");

    eglBindAPI(EGL_OPENGL_API);

    const EGLint configAttribs[] = {EGL_SURFACE_TYPE,
                                    EGL_WINDOW_BIT,
                                    EGL_RENDERABLE_TYPE,
                                    EGL_OPENGL_BIT,
                                    EGL_RED_SIZE,
                                    8,
                                    EGL_GREEN_SIZE,
                                    8,
                                    EGL_BLUE_SIZE,
                                    8,
                                    EGL_ALPHA_SIZE,
                                    8,
                                    EGL_DEPTH_SIZE,
                                    24,
                                    EGL_STENCIL_SIZE,
                                    8,
                                    EGL_NONE};
    EGLConfig config;
    EGLint numConfigs = 0;
    if (!eglChooseConfig(eglDisplay, configAttribs, &config, 1, &numConfigs) || numConfigs == 0)
        throw GraphicsException("eglChooseConfig found no suitable Wayland config");

#ifdef EGL_VERSION_1_5
    //! 3.3 core: all the clients need, and what Mesa (4.5), macOS (4.1) and GLES-class drivers all offer; 4.6 failed on
    //! Mesa. Some drivers return exactly 3.3.
    const EGLint contextAttribs[] = {
        EGL_CONTEXT_MAJOR_VERSION,           3,       EGL_CONTEXT_MINOR_VERSION, 3, EGL_CONTEXT_OPENGL_PROFILE_MASK,
        EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
#else
    const EGLint contextAttribs[] = {EGL_NONE};
#endif
    EGLContext ctx = eglCreateContext(eglDisplay, config, EGL_NO_CONTEXT, contextAttribs);
    if (ctx == EGL_NO_CONTEXT)
        throw GraphicsException("eglCreateContext failed on Wayland");

    wl_egl_window *eglWin = wl_egl_window_create(surface_, windowDetails_.width, windowDetails_.height);
    if (!eglWin)
        throw GraphicsException("wl_egl_window_create failed");

    EGLSurface eglSurf =
        eglCreateWindowSurface(eglDisplay, config, reinterpret_cast<EGLNativeWindowType>(eglWin), nullptr);
    if (eglSurf == EGL_NO_SURFACE)
    {
        wl_egl_window_destroy(eglWin);
        throw GraphicsException("eglCreateWindowSurface failed on Wayland");
    }

    eglMakeCurrent(eglDisplay, eglSurf, eglSurf, ctx);
    //! Never the driver's wait: with an interval of 1 eglSwapBuffers blocks on the compositor's frame callback with no
    //! bound, and a hidden window gets none, so the event loop would freeze. swapBuffers() paces on the callback
    //! itself.
    eglSwapInterval(eglDisplay, 0);

    eglDisplay_ = eglDisplay;
    eglContext_ = ctx;
    eglSurface_ = eglSurf;
    eglWindow_ = eglWin;
#else
    throw GraphicsException("OpenGL requested on the Wayland backend but WMA was built without EGL support");
#endif
}

WaylandWindowManager::ShmPool::~ShmPool()
{
    for (ShmBuffer &slot : buffers)
        if (slot.buffer)
            wl_buffer_destroy(slot.buffer);
    if (mapped)
        munmap(mapped, static_cast<usize>(mappedSize));
}

void WaylandWindowManager::allocateShmBuffer(i32 width, i32 height)
{
    //! The old pool, not destroyed here: any of its slots can still be what the
    //! compositor is displaying. See releaseRetiringPoolIfIdle() for when it is freed.
    retiringPool_ = std::move(shmPool_);
    lockedSlot_ = nullptr;
    if (!shm_ || width <= 0 || height <= 0)
        return;

    //! In 64 bits: a large window's buffers can pass 2 GiB, which a wl_shm pool, sized in an int32, cannot hold.
    //! https://wayland.app/protocols/wayland#wl_shm:request:create_pool
    const i64 stride64 = i64{width} * 4;
    const i64 bufferBytes64 = stride64 * height;
    const i64 totalBytes64 = bufferBytes64 * kShmBufferCount;
    if (totalBytes64 > std::numeric_limits<i32>::max())
        throw WMAException("Wayland software framebuffer too large for a wl_shm pool");
    //! The pool fits an int32, so each of its parts does.
    const auto stride = static_cast<i32>(stride64);
    const auto bufferBytes = static_cast<i32>(bufferBytes64);
    const auto totalBytes = static_cast<i32>(totalBytes64);

    int fd = createAnonymousFile(totalBytes);
    if (fd < 0)
        throw WMAException("Failed to create Wayland shm file");

    void *mapped = mmap(nullptr, static_cast<usize>(totalBytes), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (mapped == MAP_FAILED)
    {
        ::close(fd);
        throw WMAException("Failed to mmap Wayland shm buffer");
    }
    //! Not cleared: ftruncate() on the new memfd already reads as zeros, and writing them would commit every page
    //! (about 100 MB per resize of a 4K window) before anything is drawn.
    //! https://pubs.opengroup.org/onlinepubs/9799919799/functions/ftruncate.html

    wl_shm_pool *pool = wl_shm_create_pool(shm_, fd, totalBytes);
    ::close(fd);

    auto newPool = std::make_unique<ShmPool>();
    newPool->mapped = mapped;
    newPool->mappedSize = totalBytes;
    newPool->width = width;
    newPool->height = height;
    newPool->stride = stride;
    for (i32 i = 0; i < kShmBufferCount; ++i)
    {
        ShmBuffer &slot = newPool->buffers[static_cast<usize>(i)];
        slot.data = static_cast<u8 *>(mapped) + static_cast<usize>(bufferBytes) * static_cast<usize>(i);
        slot.buffer = wl_shm_pool_create_buffer(pool, bufferBytes * i, width, height, stride, WL_SHM_FORMAT_XRGB8888);
        wl_buffer_add_listener(slot.buffer, &bufferListener_, &slot);
    }
    wl_shm_pool_destroy(pool);

    shmPool_ = std::move(newPool);
}

void WaylandWindowManager::releaseRetiringPoolIfIdle() noexcept
{
    if (!retiringPool_)
        return;
    const bool stillBusy = std::ranges::any_of(retiringPool_->buffers,
                                               [](const ShmBuffer &slot)
                                               {
                                                   return slot.busy;
                                               });
    if (!stillBusy)
        retiringPool_.reset();
}

void WaylandWindowManager::handleBufferRelease(void *data, wl_buffer *)
{
    static_cast<ShmBuffer *>(data)->busy = false;
}

void WaylandWindowManager::handleFrameDone(void *data, wl_callback *callback, u32)
{
    auto *manager = static_cast<WaylandWindowManager *>(data);
    wl_callback_destroy(callback);
    //! Only clear our own pointer: destroy() or a later present may already have.
    if (manager->frameCallback_ != callback)
        return;
    manager->frameCallback_ = nullptr;
    manager->framePending_ = false;
    //! Vulkan's driver commits on its own, so the request for the next frame has to be in place before it does.
    if (manager->graphicsAPI_ == GraphicsAPI::Vulkan)
        manager->requestFrameCallback();
}

void WaylandWindowManager::pollEvents()
{
    dispatch(0);
}

void WaylandWindowManager::waitEvents(int timeoutMs)
{
    dispatch(timeoutMs < 0 ? 0 : timeoutMs);
}

//! The two differ only in how long the poll below is allowed to wait, so they
//! share one body: a client that redraws on change waits here instead of on a
//! frame it is not going to draw.
void WaylandWindowManager::dispatch(int timeoutMs)
{
    if (!display_)
        return;

    while (wl_display_prepare_read(display_) != 0)
    {
        const int dispatched = wl_display_dispatch_pending(display_);
        if (dispatched < 0)
        {
            windowShouldClose_ = true;
            return;
        }
        // Let the caller react to queued events without waiting for another one.
        if (dispatched > 0)
            timeoutMs = 0;
    }

    if (wl_display_flush(display_) < 0 && errno != EAGAIN)
    {
        wl_display_cancel_read(display_);
        windowShouldClose_ = true;
        return;
    }

    //! read_events itself waits for the compositor with no bound; the timeout
    //! belongs here, where a zero is pollEvents' never-wait contract.
    pollfd ready{wl_display_get_fd(display_), POLLIN, 0};
    const int result = poll(&ready, 1, timeoutMs);
    if (result > 0 && (ready.revents & POLLIN))
    {
        if (wl_display_read_events(display_) < 0)
            windowShouldClose_ = true;
    }
    else
    {
        wl_display_cancel_read(display_);
        if ((result < 0 && errno != EINTR) || (ready.revents & (POLLERR | POLLHUP | POLLNVAL)))
            windowShouldClose_ = true;
    }

    if (wl_display_dispatch_pending(display_) < 0)
        windowShouldClose_ = true;
}

void WaylandWindowManager::swapBuffers()
{
#ifdef WMA_WAYLAND_HAS_GL
    if (graphicsAPI_ == GraphicsAPI::OpenGL && eglDisplay_ && eglSurface_)
    {
        //! Before the swap: its commit is what carries the request to the compositor.
        if (windowDetails_.vsync)
            requestFrameCallback();
        eglSwapBuffers(static_cast<EGLDisplay>(eglDisplay_), static_cast<EGLSurface>(eglSurface_));
        framePending_ = windowDetails_.vsync && frameCallback_;
    }
#endif
}

void WaylandWindowManager::framePresented(PresentPacing pacing) noexcept
{
    //! The present has already committed, with the request made when the last frame was shown. Only one that waits
    //! for the display is held back: the driver would wait inside the next present for this frame to be shown.
    if (graphicsAPI_ == GraphicsAPI::Vulkan && pacing == PresentPacing::Display)
        framePending_ = frameCallback_ != nullptr;
}

bool WaylandWindowManager::readyToPresent() const noexcept
{
    if (graphicsAPI_ != GraphicsAPI::CPU)
        return !framePending_;
    //! Exactly what lockFramebuffer() would refuse for; the callback and a slot's release are events, which is what
    //! wakes waitEvents().
    return shmPool_ && !frameCallback_ &&
           std::ranges::any_of(shmPool_->buffers,
                               [](const ShmBuffer &slot)
                               {
                                   return !slot.busy;
                               });
}

void WaylandWindowManager::requestFrameCallback()
{
    //! One still pending is a frame the compositor has not shown (a hidden window): it stands for the new one too.
    if (frameCallback_ || !surface_)
        return;
    frameCallback_ = wl_surface_frame(surface_);
    wl_callback_add_listener(frameCallback_, &frameCallbackListener_, this);
}

void WaylandWindowManager::setupInputDevices()
{
    wl_display_roundtrip(display_);

    if (keyboard_)
    {
        keyboardListener_->initialize(keyboard_);
    }
    if (pointer_)
    {
        //! compositor_/shm_ are bound by the registry callback, which the
        //! roundtrip above guarantees has already run -- passing them here is
        //! what lets the listener restore the system cursor image after a
        //! hide, rather than only ever being able to hide it.
        mouseListener_->initialize(pointer_, compositor_, shm_);
    }
}

void *WaylandWindowManager::getWindowInstance()
{
    return static_cast<void *>(surface_);
}

void *WaylandWindowManager::getNativeDisplayHandle() const noexcept
{
    return static_cast<void *>(display_);
}

void *WaylandWindowManager::getGLProcAddress(const char *name) const
{
#ifdef WMA_WAYLAND_HAS_GL
    if (graphicsAPI_ != GraphicsAPI::OpenGL)
        return nullptr;
    return reinterpret_cast<void *>(eglGetProcAddress(name));
#else
    (void)name;
    return nullptr;
#endif
}

FramebufferSize WaylandWindowManager::getFramebufferSize() noexcept
{
    const i32 scale = role_ ? std::max(1, role_->bufferScale()) : 1;
    return {std::max(1, windowDetails_.width) * scale, std::max(1, windowDetails_.height) * scale};
}

SoftwareFramebuffer WaylandWindowManager::lockFramebuffer()
{
    releaseRetiringPoolIfIdle();
    //! Two independent reasons to refuse a frame (readyToPresent() reports both): frameCallback_ paces rate (no point
    //! rasterising faster than the compositor displays), slot busy-tracking is what
    //! keeps a write from ever landing in memory the compositor may still be reading.
    //! Vulkan gets both from its swapchain, OpenGL the first from eglSwapInterval; raw
    //! wl_shm has neither built in. Either drop falls through the same path
    //! IRenderer::needsFrame() already covers.
    if (graphicsAPI_ != GraphicsAPI::CPU || !shmPool_ || frameCallback_)
        return {};
    for (ShmBuffer &slot : shmPool_->buffers)
    {
        if (!slot.busy)
        {
            lockedSlot_ = &slot;
            return SoftwareFramebuffer{slot.data, shmPool_->width, shmPool_->height, shmPool_->stride};
        }
    }
    return {};
}

void WaylandWindowManager::presentFramebuffer()
{
    if (graphicsAPI_ != GraphicsAPI::CPU || !lockedSlot_ || !surface_)
        return;
    lockedSlot_->busy = true;
    wl_surface_attach(surface_, lockedSlot_->buffer, 0, 0);
    wl_surface_damage(surface_, 0, 0, shmPool_->width, shmPool_->height);
    requestFrameCallback();
    wl_surface_commit(surface_);
    wl_display_flush(display_);
    lockedSlot_ = nullptr;
}

bool WaylandWindowManager::presentWaitsForDisplay() const noexcept
{
    //! swapBuffers() waits for the frame callback, which the compositor sends at the output's pace.
    return (graphicsAPI_ == GraphicsAPI::CPU || graphicsAPI_ == GraphicsAPI::OpenGL) && windowDetails_.vsync;
}

const std::vector<const char *> WaylandWindowManager::getVulkanExtensions() const
{
    return {"VK_KHR_surface", "VK_KHR_wayland_surface"};
}

WindowFlags *WaylandWindowManager::getWindowFlags() noexcept
{
    return &windowFlags_;
}
const WindowDetails *WaylandWindowManager::getWindowDetails() noexcept
{
    return &windowDetails_;
}
KeyboardListener &WaylandWindowManager::getKeyboardListener() noexcept
{
    return *keyboardListener_;
}

void WaylandWindowManager::setTextInputEnabled(bool enabled) noexcept
{
    //! Recorded only: the xkb keymap is live from the moment the compositor
    //! sends it. See IWindowManager::setTextInputEnabled.
    if (keyboardListener_)
        keyboardListener_->setTextInputEnabled(enabled);
}

bool WaylandWindowManager::isClipboardSupported() const noexcept
{
    return clipboard_ && clipboard_->supported();
}

std::string WaylandWindowManager::getClipboardText()
{
    return clipboard_ ? clipboard_->text() : std::string{};
}

bool WaylandWindowManager::setClipboardText(std::string_view text)
{
    return clipboard_ && clipboard_->setText(text, inputSerial_);
}

bool WaylandWindowManager::isTextInputEnabled() const noexcept
{
    return keyboardListener_ && keyboardListener_->isTextInputEnabled();
}
MouseListener &WaylandWindowManager::getMouseListener() noexcept
{
    return *mouseListener_;
}

bool WaylandWindowManager::minimize() noexcept
{
    if (!xdgToplevel_)
        return false;
    xdg_toplevel_set_minimized(xdgToplevel_);
    return true;
}

bool WaylandWindowManager::maximize() noexcept
{
    if (!xdgToplevel_)
        return false;
    xdg_toplevel_set_maximized(xdgToplevel_);
    return true;
}

bool WaylandWindowManager::restore() noexcept
{
    if (!xdgToplevel_)
        return false;
    xdg_toplevel_unset_maximized(xdgToplevel_);
    return true;
}

bool WaylandWindowManager::isMaximized() const noexcept
{
    return maximized_;
}

void WaylandWindowManager::close() noexcept
{
    windowShouldClose_ = true;
}

bool WaylandWindowManager::setHitTest(HitTest hitTest)
{
    if (!xdgToplevel_)
        return false;
    hitTest_ = std::move(hitTest);
    if (mouseListener_)
        mouseListener_->updateHitCursor();
    return true;
}

bool WaylandWindowManager::claimPress(u32 serial, f64 x, f64 y)
{
    if (!hitTest_ || !xdgToplevel_ || !seat_)
        return false;

    u32 edge = XDG_TOPLEVEL_RESIZE_EDGE_NONE;
    switch (hitTest_(x, y))
    {
    case WindowHit::Client:
        return false;
    case WindowHit::Caption:
        if (caption_.press(x, y))
            detail::toggleMaximized(*this);
        else
            captionSerial_ = serial;
        return true;
    case WindowHit::Top:
        edge = XDG_TOPLEVEL_RESIZE_EDGE_TOP;
        break;
    case WindowHit::Bottom:
        edge = XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM;
        break;
    case WindowHit::Left:
        edge = XDG_TOPLEVEL_RESIZE_EDGE_LEFT;
        break;
    case WindowHit::Right:
        edge = XDG_TOPLEVEL_RESIZE_EDGE_RIGHT;
        break;
    case WindowHit::TopLeft:
        edge = XDG_TOPLEVEL_RESIZE_EDGE_TOP_LEFT;
        break;
    case WindowHit::TopRight:
        edge = XDG_TOPLEVEL_RESIZE_EDGE_TOP_RIGHT;
        break;
    case WindowHit::BottomLeft:
        edge = XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_LEFT;
        break;
    case WindowHit::BottomRight:
        edge = XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_RIGHT;
        break;
    }

    if (!windowDetails_.resizable)
        return false;
    xdg_toplevel_resize(xdgToplevel_, seat_, serial, edge);
    return true;
}

void WaylandWindowManager::dragTo(f64 x, f64 y)
{
    //! The press serial stays valid while the button is held.
    if (caption_.moved(x, y) && xdgToplevel_ && seat_)
        xdg_toplevel_move(xdgToplevel_, seat_, captionSerial_);
}

void WaylandWindowManager::releaseClaim() noexcept
{
    caption_.released();
}

void WaylandWindowManager::cancelClaim() noexcept
{
    caption_.cancel();
}

SystemCursor WaylandWindowManager::hoverCursor(f64 x, f64 y) const
{
    return hitTest_ && windowDetails_.resizable ? detail::cursorFor(hitTest_(x, y)) : SystemCursor::Default;
}

bool WaylandWindowManager::setTitle(const char *title) noexcept
{
    if (!xdgToplevel_ || !title)
        return false;
    xdg_toplevel_set_title(xdgToplevel_, title);
    return true;
}

DecorationMode WaylandWindowManager::getDecorationMode() const noexcept
{
    return decorationMode_;
}

bool WaylandWindowManager::shouldClose() const
{
    return windowShouldClose_ || (role_ && role_->shouldClose());
}
WindowBackend WaylandWindowManager::getBackendType() const
{
    return WindowBackend::WAYLAND;
}
GraphicsAPI WaylandWindowManager::getGraphicsAPI() const
{
    return graphicsAPI_;
}

WmaCode WaylandWindowManager::destroy()
{
    maximized_ = false;
    pendingMaximized_ = false;
    pendingFloating_ = true;
    pendingSuspended_ = false;
    framePending_ = false;
    pendingWidth_ = 0;
    pendingHeight_ = 0;
    configured_ = false;
    decorationMode_ = DecorationMode::ClientSide;
    pendingDecorationMode_ = DecorationMode::ClientSide;
    keyboardListener_.reset();
    mouseListener_.reset();

#ifdef WMA_WAYLAND_HAS_GL
    if (eglDisplay_)
    {
        eglMakeCurrent(static_cast<EGLDisplay>(eglDisplay_), EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (eglSurface_)
        {
            eglDestroySurface(static_cast<EGLDisplay>(eglDisplay_), static_cast<EGLSurface>(eglSurface_));
            eglSurface_ = nullptr;
        }
        if (eglContext_)
        {
            eglDestroyContext(static_cast<EGLDisplay>(eglDisplay_), static_cast<EGLContext>(eglContext_));
            eglContext_ = nullptr;
        }
        eglTerminate(static_cast<EGLDisplay>(eglDisplay_));
        eglDisplay_ = nullptr;
    }
    if (eglWindow_)
    {
        wl_egl_window_destroy(static_cast<wl_egl_window *>(eglWindow_));
        eglWindow_ = nullptr;
    }
#endif

    if (frameCallback_)
    {
        wl_callback_destroy(frameCallback_);
        frameCallback_ = nullptr;
    }
    lockedSlot_ = nullptr;
    retiringPool_.reset();
    shmPool_.reset();

    //! Before the seat: its device is made from it.
    clipboard_.reset();
    inputSerial_ = 0;

    if (keyboard_)
    {
        wl_keyboard_destroy(keyboard_);
        keyboard_ = nullptr;
    }
    if (pointer_)
    {
        wl_pointer_destroy(pointer_);
        pointer_ = nullptr;
    }
    if (seat_)
    {
        wl_seat_destroy(seat_);
        seat_ = nullptr;
    }
    seatGlobalName_ = 0;
    if (shm_)
    {
        wl_shm_destroy(shm_);
        shm_ = nullptr;
    }

    if (xdgToplevelDecoration_)
    {
        zxdg_toplevel_decoration_v1_destroy(xdgToplevelDecoration_);
        xdgToplevelDecoration_ = nullptr;
    }
    if (xdgDecorationManager_)
    {
        zxdg_decoration_manager_v1_destroy(xdgDecorationManager_);
        xdgDecorationManager_ = nullptr;
    }
    if (xdgToplevel_)
    {
        xdg_toplevel_destroy(xdgToplevel_);
        xdgToplevel_ = nullptr;
    }
    if (xdgSurface_)
    {
        xdg_surface_destroy(xdgSurface_);
        xdgSurface_ = nullptr;
    }
    role_.reset();
    if (surface_)
    {
        wl_surface_destroy(surface_);
        surface_ = nullptr;
    }
    if (xdgWmBase_)
    {
        xdg_wm_base_destroy(xdgWmBase_);
        xdgWmBase_ = nullptr;
    }
    if (compositor_)
    {
        wl_compositor_destroy(compositor_);
        compositor_ = nullptr;
    }
    if (registry_)
    {
        wl_registry_destroy(registry_);
        registry_ = nullptr;
    }
    if (display_)
    {
        wl_display_disconnect(display_);
        display_ = nullptr;
    }

    return WmaCode::Ok;
}

void WaylandWindowManager::handleRegistryGlobal(void *data, wl_registry *registry, u32 name, const char *interface,
                                                u32 version)
{
    auto *manager = static_cast<WaylandWindowManager *>(data);

    if (strcmp(interface, wl_compositor_interface.name) == 0)
    {
        manager->compositor_ = static_cast<wl_compositor *>(
            wl_registry_bind(registry, name, &wl_compositor_interface, version < 4 ? version : 4));
    }
    else if (strcmp(interface, wl_shm_interface.name) == 0)
    {
        manager->shm_ = static_cast<wl_shm *>(wl_registry_bind(registry, name, &wl_shm_interface, 1));
    }
    else if (strcmp(interface, xdg_wm_base_interface.name) == 0)
    {
        //! Version 6 is where a compositor says the window is suspended: see WindowState::Occluded. Never above
        //! what the generated protocol knows, whose listeners have a handler for every event.
        const u32 known = std::min<u32>(static_cast<u32>(xdg_wm_base_interface.version), 6u);
        manager->xdgWmBase_ = static_cast<xdg_wm_base *>(
            wl_registry_bind(registry, name, &xdg_wm_base_interface, std::min(version, known)));
        xdg_wm_base_add_listener(manager->xdgWmBase_, &xdgWmBaseListener_, manager);
    }
    else if (strcmp(interface, wl_seat_interface.name) == 0 && !manager->seat_)
    {
        manager->seat_ = static_cast<wl_seat *>(wl_registry_bind(registry, name, &wl_seat_interface, 1));
        manager->seatGlobalName_ = name;
        wl_seat_add_listener(manager->seat_, &seatListener_, manager);
        if (manager->clipboard_)
            manager->clipboard_->attachSeat(manager->seat_);
    }
    else if (strcmp(interface, wl_data_device_manager_interface.name) == 0 && manager->clipboard_)
    {
        //! Version 1 is all text needs, and the newest the compositor offers would add drag-and-drop requirements.
        manager->clipboard_->adoptManager(static_cast<wl_data_device_manager *>(
            wl_registry_bind(registry, name, &wl_data_device_manager_interface, 1)));
    }
    else if (strcmp(interface, zxdg_decoration_manager_v1_interface.name) == 0)
    {
        manager->xdgDecorationManager_ = static_cast<zxdg_decoration_manager_v1 *>(
            wl_registry_bind(registry, name, &zxdg_decoration_manager_v1_interface, 1));
    }
    else if (strcmp(interface, zwp_pointer_constraints_v1_interface.name) == 0)
    {
        manager->mouseListener_->adoptPointerConstraints(static_cast<zwp_pointer_constraints_v1 *>(
            wl_registry_bind(registry, name, &zwp_pointer_constraints_v1_interface, 1)));
    }
    else if (strcmp(interface, zwp_relative_pointer_manager_v1_interface.name) == 0)
    {
        manager->mouseListener_->adoptRelativePointerManager(static_cast<zwp_relative_pointer_manager_v1 *>(
            wl_registry_bind(registry, name, &zwp_relative_pointer_manager_v1_interface, 1)));
    }
}

void WaylandWindowManager::handleRegistryGlobalRemove(void *data, wl_registry *, u32 name)
{
    auto *manager = static_cast<WaylandWindowManager *>(data);
    if (!manager->seat_ || manager->seatGlobalName_ != name)
        return;

    //! A removed seat cannot authorize a later interactive window operation.
    handleSeatCapabilities(manager, manager->seat_, 0);
    if (manager->clipboard_)
        manager->clipboard_->detachSeat();
    manager->inputSerial_ = 0;
    wl_seat_destroy(manager->seat_);
    manager->seat_ = nullptr;
    manager->seatGlobalName_ = 0;
}

void WaylandWindowManager::handleSeatCapabilities(void *data, wl_seat *seat, u32 capabilities)
{
    auto *manager = static_cast<WaylandWindowManager *>(data);
    if (seat != manager->seat_)
        return;

    if (capabilities & WL_SEAT_CAPABILITY_KEYBOARD)
    {
        if (!manager->keyboard_)
        {
            manager->keyboard_ = wl_seat_get_keyboard(seat);

            /*
             * Subscribed here rather than in setupInputDevices(): the
             * compositor sends the keymap immediately in reply to
             * get_keyboard, and libwayland drops an event that reaches a proxy
             * with no listener. Attaching one roundtrip later therefore misses
             * the only keymap event there is, leaving xkb uninitialised -- keys
             * still dispatch (they come from a static evdev table) but no text
             * is ever produced, so a text field focuses and then ignores
             * everything typed into it.
             */
            manager->keyboardListener_->initialize(manager->keyboard_);
        }
    }
    else
    {
        if (manager->keyboard_)
        {
            manager->keyboardListener_->detach();
            manager->windowFlags_.setState(WindowState::Focused, false);
            wl_keyboard_destroy(manager->keyboard_);
            manager->keyboard_ = nullptr;
        }
    }

    if (capabilities & WL_SEAT_CAPABILITY_POINTER)
    {
        if (!manager->pointer_)
        {
            manager->pointer_ = wl_seat_get_pointer(seat);
            manager->mouseListener_->initialize(manager->pointer_, manager->compositor_, manager->shm_);
        }
    }
    else
    {
        if (manager->pointer_)
        {
            manager->mouseListener_->detach();
            wl_pointer_destroy(manager->pointer_);
            manager->pointer_ = nullptr;
        }
    }
}

void WaylandWindowManager::handleSeatName(void *, wl_seat *, const char *)
{
}

void WaylandWindowManager::handleXdgWmBasePing(void *, xdg_wm_base *xdg_wm_base, u32 serial)
{
    xdg_wm_base_pong(xdg_wm_base, serial);
}

void WaylandWindowManager::handleXdgSurfaceConfigure(void *data, xdg_surface *xdg_surface, u32 serial)
{
    auto *manager = static_cast<WaylandWindowManager *>(data);
    xdg_surface_ack_configure(xdg_surface, serial);
    manager->configured_ = true;
    //! Role and decoration events form one configuration ending at this event.
    manager->maximized_ = manager->pendingMaximized_;
    manager->decorationMode_ = manager->pendingDecorationMode_;
    manager->windowFlags_.setState(WindowState::Occluded, manager->pendingSuspended_);

    //! Zero leaves the size to the client. Leaving maximized or fullscreen that
    //! way must return to the floating size rather than keep the larger one.
    const bool floating = manager->pendingFloating_;
    const i32 width = manager->pendingWidth_ > 0 ? manager->pendingWidth_
                      : floating                 ? manager->floatingWidth_
                                                 : manager->windowDetails_.width;
    const i32 height = manager->pendingHeight_ > 0 ? manager->pendingHeight_
                       : floating                  ? manager->floatingHeight_
                                                   : manager->windowDetails_.height;
    manager->pendingWidth_ = 0;
    manager->pendingHeight_ = 0;
    if (floating)
    {
        manager->floatingWidth_ = width;
        manager->floatingHeight_ = height;
    }

    if (width != manager->windowDetails_.width || height != manager->windowDetails_.height)
    {
        manager->windowDetails_.width = width;
        manager->windowDetails_.height = height;
        manager->windowFlags_.markResized();

        //! Inside libwayland's dispatch, so nothing may be thrown from here: unwinding through its C frames leaves the
        //! connection in an undefined state. Without a buffer lockFramebuffer() returns none, and drawing waits for
        //! the next configure.
        if (manager->graphicsAPI_ == GraphicsAPI::CPU)
        {
            try
            {
                manager->allocateShmBuffer(width, height);
            }
            catch (const std::exception &error)
            {
                INK_ERROR << "[wma] Wayland: no software framebuffer at " << width << "x" << height << ": "
                          << error.what();
            }
        }

#ifdef WMA_WAYLAND_HAS_GL
        if (manager->graphicsAPI_ == GraphicsAPI::OpenGL && manager->eglWindow_)
            wl_egl_window_resize(static_cast<wl_egl_window *>(manager->eglWindow_), width, height, 0, 0);
#endif
    }
}

void WaylandWindowManager::handleXdgToplevelConfigure(void *data, xdg_toplevel *, i32 width, i32 height,
                                                      wl_array *states)
{
    auto *manager = static_cast<WaylandWindowManager *>(data);
    manager->pendingWidth_ = width;
    manager->pendingHeight_ = height;
    const std::span<const u32> values =
        states && states->data ? std::span{static_cast<const u32 *>(states->data), states->size / sizeof(u32)}
                               : std::span<const u32>{};
    const auto has = [values](u32 state)
    {
        return std::ranges::find(values, state) != values.end();
    };
    manager->pendingMaximized_ = has(XDG_TOPLEVEL_STATE_MAXIMIZED);
    manager->pendingFloating_ = !manager->pendingMaximized_ && !has(XDG_TOPLEVEL_STATE_FULLSCREEN);
#ifdef XDG_TOPLEVEL_STATE_SUSPENDED_SINCE_VERSION
    manager->pendingSuspended_ = has(XDG_TOPLEVEL_STATE_SUSPENDED);
#endif
}

void WaylandWindowManager::handleXdgToplevelClose(void *data, xdg_toplevel *)
{
    auto *manager = static_cast<WaylandWindowManager *>(data);
    manager->close();
}

void WaylandWindowManager::handleXdgToplevelConfigureBounds(void *, xdg_toplevel *, i32, i32)
{
}

void WaylandWindowManager::handleXdgToplevelWmCapabilities(void *, xdg_toplevel *, wl_array *)
{
}

void WaylandWindowManager::handleXdgToplevelDecorationConfigure(void *data, zxdg_toplevel_decoration_v1 *, u32 mode)
{
    auto *manager = static_cast<WaylandWindowManager *>(data);
    switch (mode)
    {
    case ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE:
        manager->pendingDecorationMode_ = DecorationMode::ClientSide;
        break;
    case ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE:
        manager->pendingDecorationMode_ = DecorationMode::ServerSide;
        break;
    default:
        break;
    }
}

std::unique_ptr<IWindowManager> createWaylandWindowManager(const WindowDetails &details, GraphicsAPI api,
                                                           std::unique_ptr<WaylandSurfaceRole> role)
{
    return std::make_unique<WaylandWindowManager>(details, api, std::move(role));
}

} // namespace wma
