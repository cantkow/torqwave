#pragma once

#include "torq/TorqCore.h"
#include "torq/TorqIo.h"
#include "tq/Events.h"

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <vector>
#if defined(__APPLE__)
 #include <pthread.h>
#endif

namespace torq
{
    enum NotificationType
    {
        dontSendNotification  = 0,
        sendNotification      = 1,
        sendNotificationSync  = 2,
        sendNotificationAsync = 3
    };

    using CommandID = int;

    //==========================================================================
    // MessageManager, Timer, AsyncUpdater, ChangeListener, ChangeBroadcaster
    using Timer            = tq::Timer;
    using AsyncUpdater     = tq::AsyncUpdater;
    using ChangeListener   = tq::ChangeListener;
    using ChangeBroadcaster = tq::ChangeBroadcaster;

    class MessageManager
    {
    public:
        static MessageManager* getInstance() { static MessageManager inst; return &inst; }
        static MessageManager* getInstanceWithoutCreating() noexcept { return getInstance(); }

        static void callAsync (std::function<void()> fn) { tq::MessageLoop::instance().callAsync (std::move (fn)); }
        void runDispatchLoopUntil (int ms) { tq::MessageLoop::instance().runUntil (ms); }
        void runDispatchLoop() { while (! hasStopMessageBeenSent()) runDispatchLoopUntil (16); }
        void stopDispatchLoop() { tq::MessageLoop::instance().requestQuit(); }
        [[nodiscard]] bool hasStopMessageBeenSent() const noexcept { return tq::MessageLoop::instance().quitRequested(); }
        [[nodiscard]] bool isThisTheMessageThread() const noexcept
        {
           #if defined(__APPLE__)
            return pthread_main_np() != 0;
           #else
            return std::this_thread::get_id() == messageThreadId;
           #endif
        }
        [[nodiscard]] static bool existsAndIsCurrentThread() noexcept { return getInstance()->isThisTheMessageThread(); }
        void setCurrentThreadAsMessageThread() noexcept { messageThreadId = std::this_thread::get_id(); }
        void registerBroadcastListener (ChangeListener*) {}
        void deregisterBroadcastListener (ChangeListener*) {}

        struct Lock
        {
            Lock() = default;
            explicit Lock (Thread*) {}
            bool lockWasGained() const noexcept { return true; }
        };

    private:
        std::thread::id messageThreadId { std::this_thread::get_id() };
    };

    //==========================================================================
    // ModifierKeys, KeyPress, KeyListener, KeyPressMappingSet
    class ModifierKeys
    {
    public:
        enum Flags
        {
            noModifiers         = 0,
            shiftModifier       = 1 << 0,
            ctrlModifier        = 1 << 1,
            altModifier         = 1 << 2,
            leftButtonModifier  = 1 << 4,
            rightButtonModifier = 1 << 5,
            middleButtonModifier = 1 << 6,
            commandModifier     = 1 << 3,
            popupMenuClickModifier = rightButtonModifier,
            allKeyboardModifiers = shiftModifier | ctrlModifier | altModifier | commandModifier,
            allMouseButtonModifiers = leftButtonModifier | rightButtonModifier | middleButtonModifier
        };

        constexpr ModifierKeys() noexcept = default;
        constexpr ModifierKeys (int rawFlags) noexcept : flags (rawFlags) {}

        [[nodiscard]] constexpr int getRawFlags() const noexcept { return flags; }
        [[nodiscard]] constexpr bool isShiftDown() const noexcept   { return (flags & shiftModifier) != 0; }
        [[nodiscard]] constexpr bool isCtrlDown() const noexcept    { return (flags & ctrlModifier) != 0; }
        [[nodiscard]] constexpr bool isAltDown() const noexcept     { return (flags & altModifier) != 0; }
        [[nodiscard]] constexpr bool isCommandDown() const noexcept { return (flags & commandModifier) != 0; }
        [[nodiscard]] constexpr bool isLeftButtonDown() const noexcept   { return (flags & leftButtonModifier) != 0; }
        [[nodiscard]] constexpr bool isRightButtonDown() const noexcept  { return (flags & rightButtonModifier) != 0; }
        [[nodiscard]] constexpr bool isMiddleButtonDown() const noexcept { return (flags & middleButtonModifier) != 0; }
        [[nodiscard]] constexpr bool isPopupMenu() const noexcept
        {
           #if TORQ_APPLE
            return isRightButtonDown() || (isLeftButtonDown() && isCtrlDown());
           #else
            return isRightButtonDown();
           #endif
        }
        [[nodiscard]] constexpr bool isAnyModifierKeyDown() const noexcept { return (flags & allKeyboardModifiers) != 0; }
        [[nodiscard]] constexpr bool testFlags (int f) const noexcept { return (flags & f) == f; }
        [[nodiscard]] constexpr ModifierKeys withFlags (int f) const noexcept { return ModifierKeys (flags | f); }
        [[nodiscard]] constexpr ModifierKeys withoutFlags (int f) const noexcept { return ModifierKeys (flags & ~f); }

        static ModifierKeys getCurrentModifiers() noexcept { return ModifierKeys (currentModFlags); }
        static ModifierKeys getCurrentModifiersRealtime() noexcept { return ModifierKeys (currentModFlags); }
        static void setCurrentModifiers (ModifierKeys m) noexcept
        {
            currentModFlags = m.flags;
            currentModifiers = m;
        }
        static ModifierKeys currentModifiers;

        bool operator== (const ModifierKeys& o) const noexcept { return flags == o.flags; }
        bool operator!= (const ModifierKeys& o) const noexcept { return flags != o.flags; }

    private:
        int flags = 0;
        static inline int currentModFlags = 0;
    };

    inline ModifierKeys ModifierKeys::currentModifiers {};

    class KeyPress
    {
    public:
        static constexpr int spaceKey      = 32;
        static constexpr int escapeKey     = 27;
        static constexpr int returnKey     = 13;
        static constexpr int tabKey        = 9;
        static constexpr int deleteKey     = 127;
        static constexpr int backspaceKey  = 8;
        static constexpr int insertKey     = 0x10000;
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
        static constexpr int numberPad0    = 0x10020;
        static constexpr int numberPad9    = 0x10029;
        static constexpr int numberPadAdd  = 0x1002a;
        static constexpr int numberPadSubtract = 0x1002b;

        KeyPress() = default;
        KeyPress (int code) noexcept : keyCode (code)
        {
            if (code >= 32 && code < 127) textChar = static_cast<torq_wchar> (code);
        }
        KeyPress (int code, ModifierKeys m, torq_wchar ch) noexcept
            : keyCode (code), mods (m), textChar (ch) {}

        [[nodiscard]] bool isValid() const noexcept            { return keyCode != 0; }
        [[nodiscard]] int getKeyCode() const noexcept          { return keyCode; }
        [[nodiscard]] ModifierKeys getModifiers() const noexcept { return mods; }
        [[nodiscard]] torq_wchar getTextCharacter() const noexcept { return textChar; }
        [[nodiscard]] bool isKeyCode (int code) const noexcept
        {
            if (keyCode == code) return true;
            if (keyCode < 128 && code < 128)
                return std::toupper (keyCode) == std::toupper (code);
            return false;
        }
        [[nodiscard]] static int normaliseKeyCode (int code) noexcept
        {
            if (code >= 'a' && code <= 'z')
                return code - ('a' - 'A');
            return code;
        }
        static void setKeyCurrentlyDown (int code, bool isDown)
        {
            if (code == 0) return;
            const int norm = normaliseKeyCode (code);
            std::lock_guard<std::mutex> lk (heldKeysMutex());
            if (isDown) heldKeys().insert (norm);
            else        heldKeys().erase (norm);
        }
        static void clearCurrentlyDownKeys()
        {
            std::lock_guard<std::mutex> lk (heldKeysMutex());
            heldKeys().clear();
        }
        [[nodiscard]] static bool isKeyCurrentlyDown (int code) noexcept
        {
            if (code == 0) return false;
            const int norm = normaliseKeyCode (code);
            std::lock_guard<std::mutex> lk (heldKeysMutex());
            return heldKeys().count (norm) > 0;
        }

        [[nodiscard]] String getTextDescription() const
        {
            String out;
            if (mods.isCommandDown()) out += "command + ";
            if (mods.isCtrlDown())    out += "ctrl + ";
            if (mods.isAltDown())     out += "alt + ";
            if (mods.isShiftDown())   out += "shift + ";
            if (keyCode == spaceKey)      out += "spacebar";
            else if (keyCode == escapeKey) out += "escape";
            else if (keyCode == returnKey) out += "return";
            else if (keyCode == tabKey)    out += "tab";
            else if (keyCode == deleteKey) out += "delete";
            else if (keyCode == backspaceKey) out += "backspace";
            else if (keyCode == leftKey)   out += "cursor left";
            else if (keyCode == rightKey)  out += "cursor right";
            else if (keyCode == upKey)     out += "cursor up";
            else if (keyCode == downKey)   out += "cursor down";
            else if (keyCode == homeKey)   out += "home";
            else if (keyCode == endKey)    out += "end";
            else if (keyCode == pageUpKey) out += "page up";
            else if (keyCode == pageDownKey) out += "page down";
            else if (keyCode >= F1Key && keyCode <= F12Key) out += "F" + String (keyCode - F1Key + 1);
            else if (keyCode >= 33 && keyCode < 127) out += String::charToString (static_cast<torq_wchar> (std::toupper (keyCode)));
            else out += String (keyCode);
            return out;
        }

        [[nodiscard]] String getTextDescriptionWithIcons() const { return getTextDescription(); }

        [[nodiscard]] static KeyPress createFromDescription (const String& desc)
        {
            int modFlags = 0;
            String rest = desc.trim();
            auto consume = [&] (const String& tok, int flag) {
                if (rest.containsIgnoreCase (tok))
                {
                    modFlags |= flag;
                    rest = rest.replace (tok, "", true);
                }
            };
            consume ("command +", ModifierKeys::commandModifier);
            consume ("cmd+", ModifierKeys::commandModifier);
            consume ("ctrl +", ModifierKeys::ctrlModifier);
            consume ("ctrl+", ModifierKeys::ctrlModifier);
            consume ("alt +", ModifierKeys::altModifier);
            consume ("alt+", ModifierKeys::altModifier);
            consume ("shift +", ModifierKeys::shiftModifier);
            consume ("shift+", ModifierKeys::shiftModifier);
            rest = rest.trim();
            int code = 0;
            if (rest.equalsIgnoreCase ("spacebar") || rest.equalsIgnoreCase ("space")) code = spaceKey;
            else if (rest.equalsIgnoreCase ("escape") || rest.equalsIgnoreCase ("esc")) code = escapeKey;
            else if (rest.equalsIgnoreCase ("return") || rest.equalsIgnoreCase ("enter")) code = returnKey;
            else if (rest.equalsIgnoreCase ("tab")) code = tabKey;
            else if (rest.equalsIgnoreCase ("delete")) code = deleteKey;
            else if (rest.equalsIgnoreCase ("backspace")) code = backspaceKey;
            else if (rest.equalsIgnoreCase ("cursor left") || rest.equalsIgnoreCase ("left")) code = leftKey;
            else if (rest.equalsIgnoreCase ("cursor right") || rest.equalsIgnoreCase ("right")) code = rightKey;
            else if (rest.equalsIgnoreCase ("cursor up") || rest.equalsIgnoreCase ("up")) code = upKey;
            else if (rest.equalsIgnoreCase ("cursor down") || rest.equalsIgnoreCase ("down")) code = downKey;
            else if (rest.equalsIgnoreCase ("home")) code = homeKey;
            else if (rest.equalsIgnoreCase ("end")) code = endKey;
            else if (rest.equalsIgnoreCase ("page up")) code = pageUpKey;
            else if (rest.equalsIgnoreCase ("page down")) code = pageDownKey;
            else if (rest.startsWithIgnoreCase ("F") && rest.substring (1).getIntValue() >= 1 && rest.substring (1).getIntValue() <= 12)
                code = F1Key + rest.substring (1).getIntValue() - 1;
            else if (rest.length() == 1)
                code = static_cast<int> (std::toupper (static_cast<unsigned char> (rest[0])));
            return KeyPress (code, ModifierKeys (modFlags), (code >= 32 && code < 127) ? static_cast<torq_wchar> (code) : 0);
        }

        bool operator== (const KeyPress& o) const noexcept
        {
            return isKeyCode (o.keyCode) && mods == o.mods;
        }
        bool operator!= (const KeyPress& o) const noexcept { return ! (*this == o); }

    private:
        static std::mutex& heldKeysMutex() noexcept { static std::mutex m; return m; }
        static std::set<int>& heldKeys() noexcept   { static std::set<int> s; return s; }

        int keyCode = 0;
        ModifierKeys mods;
        torq_wchar textChar = 0;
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
    // ApplicationCommandInfo, ApplicationCommandTarget, KeyPressMappingSet, ApplicationCommandManager
    struct ApplicationCommandInfo
    {
        explicit ApplicationCommandInfo (CommandID id = 0) noexcept : commandID (id) {}

        CommandID commandID = 0;
        String shortName;
        String description;
        String categoryName;
        Array<KeyPress> defaultKeypresses;
        uint32 flags = 0;

        static constexpr uint32 isDisabled     = 1u << 0;
        static constexpr uint32 isTicked       = 1u << 1;
        static constexpr uint32 wantsKeyUpDown = 1u << 2;
        static constexpr uint32 hiddenFromKeyEditor = 1u << 3;
        static constexpr uint32 readOnlyInKeyEditor = 1u << 4;

        void setInfo (const String& shortN, const String& desc, const String& cat, uint32 f)
        {
            shortName = shortN;
            description = desc;
            categoryName = cat;
            flags = f;
        }
        void addDefaultKeypress (int keyCode, ModifierKeys mods)
        {
            defaultKeypresses.add (KeyPress (keyCode, mods, (keyCode >= 32 && keyCode < 127) ? static_cast<torq_wchar> (keyCode) : 0));
        }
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
            Component* originatingComponent = nullptr;
        };

        virtual ~ApplicationCommandTarget() = default;
        virtual ApplicationCommandTarget* getNextCommandTarget() = 0;
        virtual void getAllCommands (Array<CommandID>& commands) = 0;
        virtual void getCommandInfo (CommandID commandID, ApplicationCommandInfo& result) = 0;
        virtual bool perform (const InvocationInfo& info) = 0;
    };

    class ApplicationCommandManager;

    class KeyPressMappingSet : public KeyListener, public ChangeBroadcaster
    {
    public:
        explicit KeyPressMappingSet (ApplicationCommandManager& mgr) : manager (mgr) {}

        void clearAllKeyPresses() { bindings.clear(); sendChangeMessage(); }
        void clearAllKeyPresses (CommandID id) { bindings.erase (id); sendChangeMessage(); }
        void addKeyPress (CommandID id, const KeyPress& kp, int insertIdx = -1)
        {
            auto& arr = bindings[id];
            if (insertIdx < 0) arr.add (kp);
            else arr.insert (insertIdx, kp);
            sendChangeMessage();
        }
        void removeKeyPress (CommandID id, int index)
        {
            auto it = bindings.find (id);
            if (it != bindings.end()) { it->second.remove (index); sendChangeMessage(); }
        }
        void removeKeyPress (const KeyPress& kp)
        {
            bool changed = false;
            for (auto& [id, arr] : bindings)
            {
                for (int i = arr.size() - 1; i >= 0; --i)
                    if (arr[i] == kp) { arr.remove (i); changed = true; }
            }
            if (changed) sendChangeMessage();
        }
        [[nodiscard]] ApplicationCommandManager& getCommandManager() const noexcept { return manager; }
        [[nodiscard]] Array<KeyPress> getKeyPressesAssignedToCommand (CommandID id) const
        {
            auto it = bindings.find (id);
            return it != bindings.end() ? it->second : Array<KeyPress>();
        }
        [[nodiscard]] CommandID findCommandForKeyPress (const KeyPress& kp) const
        {
            for (const auto& [id, arr] : bindings)
                if (arr.contains (kp)) return id;
            return 0;
        }
        void resetToDefaultMappings();
        [[nodiscard]] std::unique_ptr<XmlElement> createXml (bool saveDifferencesFromDefaultSet = false) const;
        bool restoreFromXml (const XmlElement& xml)
        {
            if (! xml.hasTagName ("KEYMAPPINGS")) return false;
            if (xml.getBoolAttribute ("basedOnDefaults", false))
                resetToDefaultMappings();
            else
                bindings.clear();
            std::map<CommandID, Array<KeyPress>> overrides;
            for (auto* m : xml.getChildWithTagNameIterator ("MAPPING"))
            {
                const CommandID id = m->getStringAttribute ("commandId").getHexValue32();
                if (id == 0) continue;
                auto& arr = overrides[id];
                const String desc = m->getStringAttribute ("key");
                if (desc.isNotEmpty())
                {
                    const KeyPress kp = KeyPress::createFromDescription (desc);
                    if (kp.isValid()) arr.add (kp);
                }
            }
            for (const auto& [id, arr] : overrides)
            {
                if (arr.isEmpty()) bindings.erase (id);
                else bindings[id] = arr;
            }
            sendChangeMessage();
            return true;
        }

        bool keyPressed (const KeyPress& key, Component* originating) override;

    private:
        ApplicationCommandManager& manager;
        std::map<CommandID, Array<KeyPress>> bindings;
    };

    class ApplicationCommandManager : public ChangeBroadcaster
    {
    public:
        ApplicationCommandManager() : keyMappings (*this) {}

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
                for (const auto& kp : info.defaultKeypresses)
                    keyMappings.addKeyPress (id, kp);
            }
        }
        void setFirstCommandTarget (ApplicationCommandTarget* target) noexcept { firstTarget = target; }
        [[nodiscard]] ApplicationCommandTarget* getFirstCommandTarget (CommandID = 0) const noexcept { return firstTarget; }
        [[nodiscard]] ApplicationCommandTarget* getTargetForCommand (CommandID id, ApplicationCommandInfo& outInfo) const
        {
            for (auto* t = firstTarget; t != nullptr; t = t->getNextCommandTarget())
            {
                Array<CommandID> ids;
                t->getAllCommands (ids);
                if (ids.contains (id))
                {
                    outInfo = ApplicationCommandInfo (id);
                    t->getCommandInfo (id, outInfo);
                    return t;
                }
            }
            return nullptr;
        }

        bool invokeDirectly (CommandID commandID, bool asynchronously)
        {
            auto run = [this, commandID] {
                ApplicationCommandInfo info (commandID);
                if (auto* t = getTargetForCommand (commandID, info))
                {
                    if ((info.flags & ApplicationCommandInfo::isDisabled) != 0)
                        return;
                    ApplicationCommandTarget::InvocationInfo inv (commandID);
                    inv.commandFlags = info.flags;
                    t->perform (inv);
                }
            };
            if (asynchronously) { MessageManager::callAsync (run); return true; }
            run();
            return true;
        }

        bool invoke (const ApplicationCommandTarget::InvocationInfo& inv, bool asynchronously)
        {
            return invokeDirectly (inv.commandID, asynchronously);
        }

        void commandStatusChanged() { sendChangeMessage(); }
        [[nodiscard]] const ApplicationCommandInfo* getCommandForID (CommandID id) const
        {
            auto it = registry.find (id);
            return it != registry.end() ? &it->second : nullptr;
        }
        [[nodiscard]] int getNumCommands() const noexcept { return static_cast<int> (registry.size()); }
        [[nodiscard]] const ApplicationCommandInfo* getCommandForIndex (int idx) const
        {
            if (idx < 0 || idx >= getNumCommands()) return nullptr;
            auto it = registry.begin();
            std::advance (it, idx);
            return &it->second;
        }
        [[nodiscard]] String getNameOfCommand (CommandID id) const
        {
            if (auto* c = getCommandForID (id)) return c->shortName;
            return {};
        }
        [[nodiscard]] KeyPressMappingSet* getKeyMappings() noexcept { return &keyMappings; }
        [[nodiscard]] const KeyPressMappingSet* getKeyMappings() const noexcept { return &keyMappings; }

    private:
        ApplicationCommandTarget* firstTarget = nullptr;
        std::map<CommandID, ApplicationCommandInfo> registry;
        KeyPressMappingSet keyMappings;
    };

    inline void KeyPressMappingSet::resetToDefaultMappings()
    {
        bindings.clear();
        for (int i = 0; i < manager.getNumCommands(); ++i)
            if (auto* info = manager.getCommandForIndex (i))
                for (const auto& kp : info->defaultKeypresses)
                    bindings[info->commandID].add (kp);
        sendChangeMessage();
    }

    inline std::unique_ptr<XmlElement> KeyPressMappingSet::createXml (bool saveDifferencesFromDefaultSet) const
    {
        auto xml = std::make_unique<XmlElement> ("KEYMAPPINGS");
        if (! saveDifferencesFromDefaultSet)
        {
            for (const auto& [id, arr] : bindings)
                for (const auto& kp : arr)
                {
                    auto* m = xml->createNewChildElement ("MAPPING");
                    m->setAttribute ("commandId", String::toHexString (id));
                    m->setAttribute ("key", kp.getTextDescription());
                }
            return xml;
        }
        xml->setAttribute ("basedOnDefaults", true);

        auto sameKeySet = [] (const Array<KeyPress>& a, const Array<KeyPress>& b) {
            if (a.size() != b.size()) return false;
            for (const auto& k : a)
                if (! b.contains (k)) return false;
            return true;
        };

        std::map<CommandID, Array<KeyPress>> defaults;
        for (int i = 0; i < manager.getNumCommands(); ++i)
            if (auto* info = manager.getCommandForIndex (i))
                defaults[info->commandID] = info->defaultKeypresses;

        std::set<CommandID> allIds;
        for (const auto& [id, _] : defaults) allIds.insert (id);
        for (const auto& [id, _] : bindings) allIds.insert (id);

        for (CommandID id : allIds)
        {
            const auto cur = getKeyPressesAssignedToCommand (id);
            const auto defIt = defaults.find (id);
            const Array<KeyPress> def = defIt != defaults.end() ? defIt->second : Array<KeyPress>();
            if (sameKeySet (cur, def)) continue;
            if (cur.isEmpty())
            {
                auto* m = xml->createNewChildElement ("MAPPING");
                m->setAttribute ("commandId", String::toHexString (id));
                m->setAttribute ("key", String());
            }
            else
            {
                for (const auto& kp : cur)
                {
                    auto* m = xml->createNewChildElement ("MAPPING");
                    m->setAttribute ("commandId", String::toHexString (id));
                    m->setAttribute ("key", kp.getTextDescription());
                }
            }
        }
        return xml;
    }

    inline bool KeyPressMappingSet::keyPressed (const KeyPress& key, Component*)
    {
        const CommandID id = findCommandForKeyPress (key);
        if (id == 0) return false;
        return manager.invokeDirectly (id, false);
    }

    //==========================================================================
    // SystemClipboard
    namespace SystemClipboard
    {
        void copyTextToClipboard (const String& text);
        [[nodiscard]] String getTextFromClipboard();
    }
}
