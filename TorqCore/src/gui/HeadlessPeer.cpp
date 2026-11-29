#include "tq/Gui.h"

namespace tq
{
struct NativeWindow::Impl
{
    Component* root = nullptr;
    ImageBuffer framebuffer;
    int width = 800;
    int height = 600;
};

NativeWindow::NativeWindow (std::string, int width, int height, bool)
    : impl (std::make_unique<Impl>())
{
    impl->width = max (1, width);
    impl->height = max (1, height);
}

NativeWindow::~NativeWindow()
{
    if (impl && impl->root)
        impl->root->onNeedsHostRepaint = nullptr;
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

void NativeWindow::setVisible (bool) {}
void NativeWindow::setTitle (std::string_view) {}

void NativeWindow::presentNow()
{
    if (impl->root)
        impl->root->renderToImage (impl->framebuffer, 1.0f);
}

void* NativeWindow::nativeViewHandle() const noexcept { return nullptr; }
void NativeWindow::attachNativeChildView (void*, Rect<int>) {}
}
