#include "tq/Gui.h"

#if defined(__linux__)
#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include <cstring>
#include <vector>

namespace tq
{
struct NativeWindow::Impl
{
    Display* display = nullptr;
    Window window = 0;
    GC gc = nullptr;
    Atom wmDelete = 0;
    Component* root = nullptr;
    ImageBuffer framebuffer;
    std::vector<uint8_t> bgraScratch;
    int width = 800;
    int height = 600;
    bool headless = false;

    void blitToX11()
    {
        if (! display || ! window || ! gc || ! root) return;
        root->setBounds (0, 0, width, height);
        root->renderToImage (framebuffer, 1.0f);
        if (! framebuffer.isValid()) return;

        const size_t nBytes = framebuffer.rgba.size();
        bgraScratch.resize (nBytes);
        for (size_t i = 0; i + 3 < nBytes; i += 4)
        {
            bgraScratch[i + 0] = framebuffer.rgba[i + 2];
            bgraScratch[i + 1] = framebuffer.rgba[i + 1];
            bgraScratch[i + 2] = framebuffer.rgba[i + 0];
            bgraScratch[i + 3] = 255;
        }

        const int screen = DefaultScreen (display);
        Visual* vis = DefaultVisual (display, screen);
        const unsigned int depth = static_cast<unsigned int> (DefaultDepth (display, screen));
        XImage* img = XCreateImage (display, vis, depth, ZPixmap, 0,
                                    reinterpret_cast<char*> (bgraScratch.data()),
                                    static_cast<unsigned int> (framebuffer.width),
                                    static_cast<unsigned int> (framebuffer.height),
                                    32, framebuffer.width * 4);
        if (img)
        {
            XPutImage (display, window, gc, img, 0, 0, 0, 0,
                       static_cast<unsigned int> (framebuffer.width),
                       static_cast<unsigned int> (framebuffer.height));
            img->data = nullptr; // owned by bgraScratch
            XDestroyImage (img);
            XFlush (display);
        }
    }
};

NativeWindow::NativeWindow (std::string title, int width, int height, bool headless)
    : impl (std::make_unique<Impl>())
{
    impl->width = max (1, width);
    impl->height = max (1, height);
    impl->headless = headless;
    if (headless) return;

    impl->display = XOpenDisplay (nullptr);
    if (! impl->display)
    {
        impl->headless = true;
        return;
    }

    const int screen = DefaultScreen (impl->display);
    impl->window = XCreateSimpleWindow (impl->display, RootWindow (impl->display, screen),
                                        100, 100, static_cast<unsigned int> (impl->width),
                                        static_cast<unsigned int> (impl->height), 0, 0, 0);
    XStoreName (impl->display, impl->window, title.c_str());
    XSelectInput (impl->display, impl->window,
                  ExposureMask | StructureNotifyMask | KeyPressMask
                  | ButtonPressMask | ButtonReleaseMask | PointerMotionMask);
    impl->wmDelete = XInternAtom (impl->display, "WM_DELETE_WINDOW", False);
    XSetWMProtocols (impl->display, impl->window, &impl->wmDelete, 1);
    impl->gc = XCreateGC (impl->display, impl->window, 0, nullptr);
}

NativeWindow::~NativeWindow()
{
    if (impl && impl->root)
        impl->root->onNeedsHostRepaint = nullptr;
    if (impl && impl->display)
    {
        if (impl->gc)     XFreeGC (impl->display, impl->gc);
        if (impl->window) XDestroyWindow (impl->display, impl->window);
        XCloseDisplay (impl->display);
    }
}

void NativeWindow::setContentComponent (Component* root)
{
    if (impl->root)
        impl->root->onNeedsHostRepaint = nullptr;
    impl->root = root;
    if (root)
    {
        root->setBounds (0, 0, impl->width, impl->height);
        root->setVisible (true);
        root->onNeedsHostRepaint = [this] { presentNow(); };
    }
    presentNow();
}

void NativeWindow::setVisible (bool visible)
{
    if (impl->headless || ! impl->display || ! impl->window) return;
    if (visible) XMapWindow (impl->display, impl->window);
    else         XUnmapWindow (impl->display, impl->window);
    XFlush (impl->display);
}

void NativeWindow::setTitle (std::string_view title)
{
    if (impl->headless || ! impl->display || ! impl->window) return;
    const std::string s (title);
    XStoreName (impl->display, impl->window, s.c_str());
    XFlush (impl->display);
}

void NativeWindow::presentNow()
{
    if (! impl->root) return;
    if (impl->headless)
    {
        impl->root->renderToImage (impl->framebuffer, 1.0f);
        return;
    }
    impl->blitToX11();
}

void* NativeWindow::nativeViewHandle() const noexcept
{
    return reinterpret_cast<void*> (static_cast<uintptr_t> (impl->window));
}

void NativeWindow::attachNativeChildView (void* childHandle, Rect<int> bounds)
{
    if (impl->headless || ! impl->display || ! impl->window || ! childHandle) return;
    const Window child = static_cast<Window> (reinterpret_cast<uintptr_t> (childHandle));
    XReparentWindow (impl->display, child, impl->window, bounds.x, bounds.y);
    XResizeWindow (impl->display, child, static_cast<unsigned int> (max (1, bounds.w)),
                   static_cast<unsigned int> (max (1, bounds.h)));
    XMapWindow (impl->display, child);
    XFlush (impl->display);
}
}
#endif
