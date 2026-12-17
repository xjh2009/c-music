#include "ui/imgui/screens/player/PlayerShortcuts.h"
#include "app/player/Player.h"
#include "app/system/Config.h"
#include "app/system/Json.h"
#include "app/system/Notices.h"
#include "ui/imgui/panel/NewUi.h"
#include "ui/imgui/panel/UiKeys.h"

#include "imgui.h"

#include <algorithm>
#include <array>
#include <chrono>

namespace PlayerShortcuts {

    namespace {
        constexpr int CTRL = 1 << 16;
        constexpr int SHIFT = 1 << 17;
        constexpr int ALT = 1 << 18;
        constexpr int KEYS[Count] = {ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_UpArrow, ImGuiKey_DownArrow,
                                     ImGuiKey_P};
        constexpr const char* LABELS[Count] = {"上一首", "下一首", "提高音量", "降低音量", "播放 / 暂停"};
        constexpr const char* CONFIG_KEYS[Count] = {"shortcutPrevious", "shortcutNext", "shortcutVolumeUp",
                                                    "shortcutVolumeDown", "shortcutToggle"};
        constexpr auto LAYOUT_KEY = "shortcutLayout";
        constexpr int LAYOUT_VERSION = 2;
        constexpr float VOLUME_STEP = 0.05f;

        std::array<int, Count> bindings{};

        int defaultBinding(Action action) {
            return UiKeys::combo(KEYS[action], true, false, true);
        }

        void run(Action action) {
            switch (action) {
                case Previous: Player::previous(false); break;
                case Next: Player::next(); break;
                case VolumeUp: Player::adjustVolume(VOLUME_STEP); break;
                case VolumeDown: Player::adjustVolume(-VOLUME_STEP); break;
                case Toggle: Player::toggle(); break;
                default: break;
            }
        }

        bool supported(int combo) {
            if (combo == 0) {
                return true;
            }
            int key = combo & 0xffff;
            return (combo & (CTRL | ALT)) != 0 &&
                    ((key >= ImGuiKey_A && key <= ImGuiKey_Z) || (key >= ImGuiKey_0 && key <= ImGuiKey_9) ||
                     (key >= ImGuiKey_F1 && key <= ImGuiKey_F24) ||
                     (key >= ImGuiKey_LeftArrow && key <= ImGuiKey_DownArrow));
        }

        void load() {
            auto& config = Config::data();
            if (Json::integer(config, LAYOUT_KEY) < LAYOUT_VERSION) {
                if (Json::integer(config, CONFIG_KEYS[Previous]) == UiKeys::combo(ImGuiKey_UpArrow, true, false, true)) {
                    config.erase(CONFIG_KEYS[Previous]);
                }
                if (Json::integer(config, CONFIG_KEYS[Next]) == UiKeys::combo(ImGuiKey_DownArrow, true, false, true)) {
                    config.erase(CONFIG_KEYS[Next]);
                }
                config.erase("shortcutRewind");
                config.erase("shortcutForward");
                config[LAYOUT_KEY] = LAYOUT_VERSION;
                Config::save();
            }

            constexpr int unset = -1;
            bindings.fill(0);
            std::array<bool, Count> customized{};
            for (int i = 0; i < Count; ++i) {
                int combo = Json::integer(config, CONFIG_KEYS[i], unset);
                customized[i] = combo != unset && supported(combo);
                if (customized[i]) {
                    bindings[i] = combo;
                }
            }
            for (int i = 0; i < Count; ++i) {
                int fallback = defaultBinding((Action) i);
                if (!customized[i] && std::find(bindings.begin(), bindings.end(), fallback) == bindings.end()) {
                    bindings[i] = fallback;
                }
            }
        }

#if defined(_WIN32)
        HWND host = nullptr;
        constexpr int FIRST_ID = 1;
        std::array<int, Count> registered{};
        std::array<int, Count> attempted{};
        std::array<bool, Count> held{};
        auto nextRetry = std::chrono::steady_clock::time_point{};

        UINT virtualKey(int key) {
            if (key >= ImGuiKey_A && key <= ImGuiKey_Z) {
                return 'A' + key - ImGuiKey_A;
            }
            if (key >= ImGuiKey_0 && key <= ImGuiKey_9) {
                return '0' + key - ImGuiKey_0;
            }
            if (key >= ImGuiKey_F1 && key <= ImGuiKey_F24) {
                return VK_F1 + key - ImGuiKey_F1;
            }
            switch (key) {
                case ImGuiKey_LeftArrow: return VK_LEFT;
                case ImGuiKey_RightArrow: return VK_RIGHT;
                case ImGuiKey_UpArrow: return VK_UP;
                case ImGuiKey_DownArrow: return VK_DOWN;
                default: return 0;
            }
        }

        void update(const std::array<int, Count>& desired, bool retry = false) {
            for (int i = 0; i < Count; ++i) {
                if (registered[i] && registered[i] != desired[i]) {
                    UnregisterHotKey(host, FIRST_ID + i);
                    registered[i] = 0;
                }
            }
            for (int i = 0; i < Count; ++i) {
                int combo = desired[i];
                bool changed = combo != attempted[i];
                if (!changed && (!retry || registered[i] != 0)) {
                    continue;
                }
                attempted[i] = combo;
                if (combo == 0) {
                    continue;
                }
                UINT mods = MOD_NOREPEAT | ((combo & CTRL) ? MOD_CONTROL : 0) | ((combo & ALT) ? MOD_ALT : 0) |
                        ((combo & SHIFT) ? MOD_SHIFT : 0);
                if (RegisterHotKey(host, FIRST_ID + i, mods, virtualKey(combo & 0xffff))) {
                    registered[i] = combo;
                } else if (changed) {
                    Notices::add(Notices::Kind::Info, "快捷键暂时只能在播放器内使用 · " + UiKeys::comboLabel(combo), 4000);
                }
            }
        }

        bool keyDown(int key) {
            return (GetAsyncKeyState(key) & 0x8000) != 0;
        }

        void foregroundFallback() {
            bool foreground = GetForegroundWindow() == host && !NewUi::recordingShortcut;
            int modifiers = (keyDown(VK_CONTROL) ? CTRL : 0) | (keyDown(VK_MENU) ? ALT : 0) |
                    (keyDown(VK_SHIFT) ? SHIFT : 0);
            for (int i = 0; i < Count; ++i) {
                int combo = bindings[i];
                bool down = combo && registered[i] == 0 && modifiers == (combo & ~0xffff) &&
                        keyDown(virtualKey(combo & 0xffff));
                if (down && !held[i] && foreground) {
                    run((Action) i);
                }
                held[i] = down;
            }
        }
#endif
    }

    const char* label(Action action) {
        return LABELS[action];
    }

    int binding(Action action) {
        return bindings[action];
    }

    void setBinding(Action action, int combo) {
        if (!supported(combo)) {
            Notices::add(Notices::Kind::Info, "请用 Ctrl 或 Alt 搭配字母、数字、方向键或 F 键", 3500);
            return;
        }
        if (combo != 0 && combo != bindings[action] && std::find(bindings.begin(), bindings.end(), combo) != bindings.end()) {
            Notices::add(Notices::Kind::Failed, "此快捷键已用于其他播放操作", 3500);
            return;
        }
        bindings[action] = combo;
        Config::data()[CONFIG_KEYS[action]] = combo;
        Config::save();
    }

    void reset(Action action) {
        setBinding(action, defaultBinding(action));
    }

    void frame() {
#if defined(_WIN32)
        if (host == nullptr) {
            return;
        }
        auto now = std::chrono::steady_clock::now();
        bool retry = now >= nextRetry;
        if (retry) {
            nextRetry = now + std::chrono::seconds(2);
        }
        update(NewUi::recordingShortcut ? std::array<int, Count>{} : bindings, retry);
        foregroundFallback();
#else
        if (NewUi::recordingShortcut) {
            return;
        }
        const ImGuiIO& io = ImGui::GetIO();
        for (int i = 0; i < Count; ++i) {
            int combo = bindings[i];
            ImGuiKey key = (ImGuiKey) (combo & 0xffff);
            if (combo && !io.KeySuper && combo == UiKeys::combo(key, io.KeyCtrl, io.KeyShift, io.KeyAlt) &&
                ImGui::IsKeyPressed(key, false)) {
                run((Action) i);
            }
        }
#endif
    }

#if defined(_WIN32)
    void start(HWND window) {
        host = window;
        load();
        update(bindings);
        nextRetry = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    }

    bool handle(int id) {
        int action = id - FIRST_ID;
        if (action < 0 || action >= Count) {
            return false;
        }
        if (registered[action] != 0 && !NewUi::recordingShortcut) {
            run((Action) action);
        }
        return true;
    }

    void stop() {
        if (host == nullptr) {
            return;
        }
        update({});
        held.fill(false);
        host = nullptr;
    }
#else
    void start() {
        load();
    }
#endif
}
