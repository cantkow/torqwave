#include "tq/Gui.h"

#if defined(_WIN32)
#ifndef NOMINMAX
 #define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>

#include <cstring>
#include <vector>

namespace tq
{
namespace
{
    std::wstring utf8ToWide (std::string_view s)
    {
        if (s.empty()) return {};
        const int len = MultiByteToWideChar (CP_UTF8, 0, s.data(), static_cast<int> (s.size()), nullptr, 0);
        if (len <= 0) return {};
        std::wstring out (static_cast<size_t> (len), L'\0');
        MultiByteToWideChar (CP_UTF8, 0, s.data(), static_cast<int> (s.size()), out.data(), len);
        return out;
    }

    ModifierKeys queryWinMods()
    {
        ModifierKeys m;
        if (GetKeyState (VK_SHIFT) & 0x8000)   m.bits |= ModifierKeys::shift;
        if (GetKeyState (VK_CONTROL) & 0x8000) m.bits |= ModifierKeys::ctrl;
        if (GetKeyState (VK_MENU) & 0x8000)    m.bits |= ModifierKeys::alt;
        if (GetKeyState (VK_LBUTTON) & 0x8000) m.bits |= ModifierKeys::leftBtn;
        if (GetKeyState (VK_RBUTTON) & 0x8000) m.bits |= ModifierKeys::rightBtn;
        return m;
    }

    Point<float> toComponentLocal (Component* root, Component* target, Point<float> rootPt)
    {
        Point<float> p = rootPt;
        std::vector<Component*> chain;
        for (Component* c = target; c != nullptr && c != root; c = c->getParentComponent())
            chain.push_back (c);
        for (auto it = chain.rbegin(); it != chain.rend(); ++it)
        {
            p.x -= static_cast<float> ((*it)->getBounds().x);
            p.y -= static_cast<float> ((*it)->getBounds().y);
        }
        return p;
    }
}

struct NativeWindow::Impl
{
    HWND hwnd = nullptr;
    Component* root = nullptr;
    Component* mouseGrab = nullptr;
    Point<float> downPos;
    ImageBuffer framebuffer;
    std::vector<uint8_t> bgraScratch;
    int width = 800;
    int height = 600;
    bool headless = false;
    std::function<void()>* onClose = nullptr;

    void paintToHdc (HDC hdc)
    {
        if (! root || width <= 0 || height <= 0)
            return;

        root->setBounds (0, 0, width, height);
        root->renderToImage (framebuffer, 1.0f);
        if (! framebuffer.isValid())
            return;

        // Convert RGBA -> BGRA for Win32 StretchDIBits (top-down DIB with negative biHeight)
        const size_t nBytes = framebuffer.rgba.size();
        bgraScratch.resize (nBytes);
        for (size_t i = 0; i + 3 < nBytes; i += 4)
        {
            bgraScratch[i + 0] = framebuffer.rgba[i + 2];
            bgraScratch[i + 1] = framebuffer.rgba[i + 1];
            bgraScratch[i + 2] = framebuffer.rgba[i + 0];
            bgraScratch[i + 3] = framebuffer.rgba[i + 3];
        }

        BITMAPINFO bmi {};
        bmi.bmiHeader.biSize = sizeof (BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = framebuffer.width;
        bmi.bmiHeader.biHeight = -framebuffer.height;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        StretchDIBits (hdc, 0, 0, width, height, 0, 0, framebuffer.width, framebuffer.height,
                       bgraScratch.data(), &bmi, DIB_RGB_COLORS, SRCCOPY);
    }

    static LRESULT CALLBACK wndProc (HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
    {
        auto* self = reinterpret_cast<Impl*> (GetWindowLongPtrW (hwnd, GWLP_USERDATA));
        if (msg == WM_NCCREATE)
        {
            auto* cs = reinterpret_cast<CREATESTRUCTW*> (lp);
            SetWindowLongPtrW (hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR> (cs->lpCreateParams));
            return DefWindowProcW (hwnd, msg, wp, lp);
        }
        if (! self)
            return DefWindowProcW (hwnd, msg, wp, lp);

        switch (msg)
        {
            case WM_SIZE:
                self->width  = max (1, static_cast<int> (LOWORD (lp)));
                self->height = max (1, static_cast<int> (HIWORD (lp)));
                if (self->root) self->root->setBounds (0, 0, self->width, self->height);
                InvalidateRect (hwnd, nullptr, FALSE);
                return 0;

            case WM_PAINT:
            {
                PAINTSTRUCT ps {};
                HDC hdc = BeginPaint (hwnd, &ps);
                self->paintToHdc (hdc);
                EndPaint (hwnd, &ps);
                return 0;
            }

            case WM_LBUTTONDOWN:
            case WM_RBUTTONDOWN:
            {
                if (! self->root) return 0;
                const Point<float> rp { static_cast<float> (GET_X_LPARAM (lp)), static_cast<float> (GET_Y_LPARAM (lp)) };
                Component* hit = self->root->findComponentAt (rp);
                self->mouseGrab = hit;
                self->downPos = rp;
                SetCapture (hwnd);
                if (hit)
                {
                    MouseEvent me;
                    me.position = toComponentLocal (self->root, hit, rp);
                    me.downPosition = me.position;
                    me.mods = queryWinMods();
                    if (msg == WM_RBUTTONDOWN) me.mods.bits |= ModifierKeys::rightBtn;
                    else                       me.mods.bits |= ModifierKeys::leftBtn;
                    hit->mouseDown (me);
                }
                return 0;
            }

            case WM_MOUSEMOVE:
            {
                if (self->root && self->mouseGrab)
                {
                    const Point<float> rp { static_cast<float> (GET_X_LPARAM (lp)), static_cast<float> (GET_Y_LPARAM (lp)) };
                    MouseEvent me;
                    me.position = toComponentLocal (self->root, self->mouseGrab, rp);
                    me.downPosition = toComponentLocal (self->root, self->mouseGrab, self->downPos);
                    me.mods = queryWinMods();
                    self->mouseGrab->mouseDrag (me);
                }
                return 0;
            }

            case WM_LBUTTONUP:
            case WM_RBUTTONUP:
            {
                if (self->root && self->mouseGrab)
                {
                    const Point<float> rp { static_cast<float> (GET_X_LPARAM (lp)), static_cast<float> (GET_Y_LPARAM (lp)) };
                    Component* target = self->mouseGrab;
                    self->mouseGrab = nullptr;
                    ReleaseCapture();
                    MouseEvent me;
                    me.position = toComponentLocal (self->root, target, rp);
                    me.downPosition = toComponentLocal (self->root, target, self->downPos);
                    me.mods = queryWinMods();
                    target->mouseUp (me);
                }
                return 0;
            }

            case WM_MOUSEWHEEL:
            {
                if (self->root)
                {
                    POINT pt { GET_X_LPARAM (lp), GET_Y_LPARAM (lp) };
                    ScreenToClient (hwnd, &pt);
                    const Point<float> rp { static_cast<float> (pt.x), static_cast<float> (pt.y) };
                    if (Component* hit = self->root->findComponentAt (rp))
                    {
                        MouseWheelEvent we;
                        we.position = toComponentLocal (self->root, hit, rp);
                        we.deltaY = static_cast<float> (GET_WHEEL_DELTA_WPARAM (wp)) / static_cast<float> (WHEEL_DELTA);
                        we.mods = queryWinMods();
                        hit->mouseWheelMove (we);
                    }
                }
                return 0;
            }

            case WM_KEYDOWN:
            {
                if (self->root)
                {
                    KeyEvent ke;
                    ke.keyCode = static_cast<int> (wp);
                    ke.mods = queryWinMods();
                    self->root->keyPressed (ke);
                }
                return 0;
            }

            case WM_CLOSE:
                if (self->onClose && *self->onClose)
                {
                    (*self->onClose)();
                    return 0;
                }
                break;

            default:
                break;
        }
        return DefWindowProcW (hwnd, msg, wp, lp);
    }
};

NativeWindow::NativeWindow (std::string title, int width, int height, bool headless)
    : impl (std::make_unique<Impl>())
{
    impl->width = max (1, width);
    impl->height = max (1, height);
    impl->headless = headless;
    impl->onClose = &onCloseRequested;
    if (headless) return;

    static const wchar_t* kClassName = L"TorqCoreWindowClass";
    static bool registered = false;
    HINSTANCE hInst = GetModuleHandleW (nullptr);
    if (! registered)
    {
        WNDCLASSEXW wc {};
        wc.cbSize = sizeof (wc);
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = &Impl::wndProc;
        wc.hInstance = hInst;
        wc.hCursor = LoadCursor (nullptr, IDC_ARROW);
        wc.lpszClassName = kClassName;
        RegisterClassExW (&wc);
        registered = true;
    }

    RECT rc { 0, 0, impl->width, impl->height };
    AdjustWindowRect (&rc, WS_OVERLAPPEDWINDOW, FALSE);
    const std::wstring wTitle = utf8ToWide (title);
    impl->hwnd = CreateWindowExW (0, kClassName, wTitle.c_str(), WS_OVERLAPPEDWINDOW,
                                  CW_USEDEFAULT, CW_USEDEFAULT,
                                  rc.right - rc.left, rc.bottom - rc.top,
                                  nullptr, nullptr, hInst, impl.get());
}

NativeWindow::~NativeWindow()
{
    if (impl && impl->root)
        impl->root->onNeedsHostRepaint = nullptr;
    if (impl && impl->hwnd)
    {
        SetWindowLongPtrW (impl->hwnd, GWLP_USERDATA, 0);
        DestroyWindow (impl->hwnd);
        impl->hwnd = nullptr;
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
    if (impl->headless || ! impl->hwnd) return;
    ShowWindow (impl->hwnd, visible ? SW_SHOW : SW_HIDE);
    if (visible) UpdateWindow (impl->hwnd);
}

void NativeWindow::setTitle (std::string_view title)
{
    if (impl->headless || ! impl->hwnd) return;
    const std::wstring wt = utf8ToWide (title);
    SetWindowTextW (impl->hwnd, wt.c_str());
}

void NativeWindow::presentNow()
{
    if (! impl->root) return;
    if (impl->headless)
    {
        impl->root->renderToImage (impl->framebuffer, 1.0f);
        return;
    }
    if (impl->hwnd)
        InvalidateRect (impl->hwnd, nullptr, FALSE);
}

void* NativeWindow::nativeViewHandle() const noexcept
{
    return impl->hwnd;
}

void NativeWindow::attachNativeChildView (void* childHandle, Rect<int> bounds)
{
    if (impl->headless || ! impl->hwnd || ! childHandle) return;
    HWND child = static_cast<HWND> (childHandle);
    SetParent (child, impl->hwnd);
    MoveWindow (child, bounds.x, bounds.y, bounds.w, bounds.h, TRUE);
    ShowWindow (child, SW_SHOW);
}
}
#endif
