#pragma once

#include "tq/compat/CoreCompat.h"
#include "tq/Events.h"
#include "tq/Gui.h"

#include <functional>
#include <memory>
#include <vector>

namespace tq
{
    enum NotificationType
    {
        dontSendNotification = 0,
        sendNotification     = 1,
        sendNotificationSync = 2,
        sendNotificationAsync = 3
    };

    using CommandID = int;

    //==========================================================================
    /** Clean-room MessageManager facade over tq::MessageLoop. */
    class MessageManager
    {
    public:
        static MessageManager* getInstance() { static MessageManager inst; return &inst; }
        static MessageManager* getInstanceWithoutCreating() noexcept { return getInstance(); }

        static void callAsync (std::function<void()> fn)
        {
            MessageLoop::instance().callAsync (std::move (fn));
        }

        void runDispatchLoopUntil (int milliseconds)
        {
            MessageLoop::instance().runUntil (milliseconds);
        }

        void stopDispatchLoop()
        {
            MessageLoop::instance().requestQuit();
        }

        [[nodiscard]] bool hasStopMessageBeenSent() const noexcept
        {
            return MessageLoop::instance().quitRequested();
        }

        [[nodiscard]] bool isThisTheMessageThread() const noexcept { return true; }

        struct Lock
        {
            Lock() = default;
            bool lockWasGained() const noexcept { return true; }
        };
    };

    //==========================================================================
    /** Clean-room KeyPress & KeyListener types. */
    class KeyPress
    {
    public:
        static constexpr int spaceKey      = 32;
        static constexpr int escapeKey     = 27;
        static constexpr int returnKey     = 13;
        static constexpr int tabKey        = 9;
        static constexpr int deleteKey     = 127;
        static constexpr int backspaceKey  = 8;
        static constexpr int leftKey       = 0x10001;
        static constexpr int rightKey      = 0x10002;
        static constexpr int upKey         = 0x10003;
        static constexpr int downKey       = 0x10004;
        static constexpr int homeKey       = 0x10005;
        static constexpr int endKey        = 0x10006;
        static constexpr int pageUpKey     = 0x10007;
        static constexpr int pageDownKey   = 0x10008;
        static constexpr int F1Key         = 0x10011;
        static constexpr int F2Key         = 0x10012;
        static constexpr int F3Key         = 0x10013;
        static constexpr int F4Key         = 0x10014;
        static constexpr int F5Key         = 0x10015;
        static constexpr int F6Key         = 0x10016;
        static constexpr int F7Key         = 0x10017;
        static constexpr int F8Key         = 0x10018;
        static constexpr int F9Key         = 0x10019;
        static constexpr int F10Key        = 0x1001a;
        static constexpr int F11Key        = 0x1001b;
        static constexpr int F12Key        = 0x1001c;

        KeyPress() = default;
        explicit KeyPress (int code, ModifierKeys m = {}, tq_wchar textChar = 0) noexcept
            : keyCode (code), mods (m), textCharacter (textChar) {}

        [[nodiscard]] bool isValid() const noexcept            { return keyCode != 0; }
        [[nodiscard]] int getKeyCode() const noexcept          { return keyCode; }
        [[nodiscard]] ModifierKeys getModifiers() const noexcept { return mods; }
        [[nodiscard]] tq_wchar getTextCharacter() const noexcept { return textCharacter; }
        [[nodiscard]] String getTextDescription() const
        {
            String out;
            if (mods.isCommandDown()) out += "Cmd+";
            if (mods.isCtrlDown())    out += "Ctrl+";
            if (mods.isAltDown())     out += "Alt+";
            if (mods.isShiftDown())   out += "Shift+";
            if (keyCode == spaceKey)      out += "Space";
            else if (keyCode == escapeKey) out += "Esc";
            else if (keyCode == returnKey) out += "Return";
            else if (keyCode == deleteKey) out += "Delete";
            else if (keyCode == backspaceKey) out += "Backspace";
            else if (keyCode >= 33 && keyCode < 127) out += String::charToString (static_cast<tq_wchar> (keyCode));
            else out += String (keyCode);
            return out;
        }

        bool operator== (const KeyPress& o) const noexcept { return keyCode == o.keyCode && mods.bits == o.mods.bits; }
        bool operator!= (const KeyPress& o) const noexcept { return ! (*this == o); }

    private:
        int keyCode = 0;
        ModifierKeys mods;
        tq_wchar textCharacter = 0;
    };

    class Component;

    class KeyListener
    {
    public:
        virtual ~KeyListener() = default;
        virtual bool keyPressed (const KeyPress& key, Component* originatingComponent) = 0;
        virtual bool keyStateChanged (bool, Component*) { return false; }
    };

    //==========================================================================
    /** Clean-room ApplicationCommandTarget & ApplicationCommandManager. */
    struct ApplicationCommandInfo
    {
        explicit ApplicationCommandInfo (CommandID id = 0) noexcept : commandID (id) {}

        CommandID commandID = 0;
        String shortName;
        String description;
        String categoryName;
        Array<KeyPress> defaultKeypresses;
        uint32 flags = 0;

        static constexpr uint32 isDisabled = 1u << 0;
        static constexpr uint32 isTicked   = 1u << 1;

        void setInfo (const String& shortN, const String& desc, const String& cat, uint32 f)
        {
            shortName = shortN;
            description = desc;
            categoryName = cat;
            flags = f;
        }
        void addDefaultKeypress (int keyCode, ModifierKeys mods) { defaultKeypresses.add (KeyPress (keyCode, mods)); }
        void setActive (bool active) noexcept { if (active) flags &= ~isDisabled; else flags |= isDisabled; }
        void setTicked (bool ticked) noexcept { if (ticked) flags |= isTicked; else flags &= ~isTicked; }
    };

    class ApplicationCommandTarget
    {
    public:
        struct InvocationInfo
        {
            explicit InvocationInfo (CommandID id = 0) noexcept : commandID (id) {}
            CommandID commandID = 0;
            uint32 commandFlags = 0;
            bool isKeyDown = true;
        };

        virtual ~ApplicationCommandTarget() = default;
        virtual ApplicationCommandTarget* getNextCommandTarget() = 0;
        virtual void getAllCommands (Array<CommandID>& commands) = 0;
        virtual void getCommandInfo (CommandID commandID, ApplicationCommandInfo& result) = 0;
        virtual bool perform (const InvocationInfo& info) = 0;
    };

    class ApplicationCommandManager : public ChangeBroadcaster
    {
    public:
        void registerAllCommandsForTarget (ApplicationCommandTarget* target)
        {
            if (! target) return;
            firstTarget = target;
            Array<CommandID> ids;
            target->getAllCommands (ids);
            for (const auto id : ids)
            {
                ApplicationCommandInfo info (id);
                target->getCommandInfo (id, info);
                registry[id] = info;
            }
        }

        void setFirstCommandTarget (ApplicationCommandTarget* target) noexcept { firstTarget = target; }

        bool invokeDirectly (CommandID commandID, bool asynchronously)
        {
            auto run = [this, commandID] {
                for (auto* t = firstTarget; t != nullptr; t = t->getNextCommandTarget())
                {
                    ApplicationCommandTarget::InvocationInfo info (commandID);
                    if (t->perform (info))
                        return;
                }
            };
            if (asynchronously) { MessageManager::callAsync (run); return true; }
            run();
            return true;
        }

        void commandStatusChanged() { sendChangeMessage(); }
        [[nodiscard]] const ApplicationCommandInfo* getCommandForID (CommandID id) const
        {
            auto it = registry.find (id);
            return it != registry.end() ? &it->second : nullptr;
        }

    private:
        ApplicationCommandTarget* firstTarget = nullptr;
        std::map<CommandID, ApplicationCommandInfo> registry;
    };
}
