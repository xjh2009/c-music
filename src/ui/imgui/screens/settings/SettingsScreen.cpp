#include "ui/imgui/screens/settings/SettingsScreen.h"
#include "app/music/Downloads.h"
#include "app/music/Lyrics.h"
#include "app/music/PlaybackSource.h"
#include "app/player/Player.h"
#include "app/system/AppInfo.h"
#include "app/system/Config.h"
#include "app/system/Paths.h"
#include "app/system/Platform.h"
#include "app/system/ProxyHttp.h"
#include "app/system/WindowsUpdate.h"
#include "ui/imgui/panel/Icon.h"
#include "ui/imgui/panel/NewUi.h"
#include "ui/imgui/panel/UiCommon.h"
#include "ui/imgui/panel/UiFont.h"
#include "ui/imgui/panel/UiPageTransition.h"
#include "ui/imgui/panel/UiRender.h"
#include "ui/imgui/panel/UiTheme.h"
#include "ui/imgui/panel/UiWidgets.h"
#include "ui/imgui/screens/lyrics/DesktopLyrics.h"
#include "ui/imgui/screens/lyrics/LyricsAppearance.h"
#include "ui/imgui/screens/lyrics/LyricsView.h"
#include "ui/imgui/screens/player/PlayerBar.h"
#include "ui/imgui/screens/player/PlayerShortcuts.h"
#include "ui/imgui/screens/shell/Appearance.h"
#include "ui/imgui/screens/shell/FileDialog.h"
#include "ui/imgui/screens/shell/MainWindow.h"
#include "ui/imgui/screens/shell/Page.h"
#include "ui/imgui/screens/theme/ThemeRuntime.h"
#include "ui/imgui/value/Bind.h"
#include "ui/imgui/widget/NavItemWidget.h"
#include "ui/imgui/widget/SelectWidget.h"
#include "ui/imgui/widget/ShortcutWidget.h"
#include "ui/imgui/widget/SwatchWidget.h"
#include "ui/imgui/widget/TextFieldWidget.h"
#include "ui/imgui/widget/ToggleWidget.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace SettingsScreen {

    namespace {
        using Page::FIELD_H;

        constexpr float SELECT_W = 180.0f;
        constexpr float DEVICE_W = 250.0f;
        constexpr float WIDE_FIELD = 320.0f;
        constexpr float SIDE_W = 140.0f;
        constexpr float NAV_ITEM_H = 30.0f;
        constexpr float NAV_STEP = 32.0f;
        constexpr float MOBILE_TABS_HEIGHT = 52.0f;

        enum Section {
            SECTION_PLAYBACK,
            SECTION_LYRICS,
            SECTION_DOWNLOADS,
            SECTION_NETWORK,
            SECTION_LOOK,
            SECTION_ABOUT
        };

        struct Tab {
            int section;
            int glyph;
            const char* label;
        };

        const Tab TABS[] = {{SECTION_PLAYBACK, Icon::PLAY, "播放"},      {SECTION_LYRICS, Icon::LYRICS, "歌词"},
                            {SECTION_DOWNLOADS, Icon::DOWNLOAD, "下载"}, {SECTION_NETWORK, Icon::EXTERNAL, "网络"},
                            {SECTION_LOOK, Icon::PALETTE, "外观"},       {SECTION_ABOUT, Icon::INFO, "关于"}};

        PageTransition sections(SECTION_PLAYBACK);

        class ShortcutBinding final : public ShortcutValue {
        public:
            ShortcutBinding(const std::string& id, PlayerShortcuts::Action action) : ShortcutValue(id), action(action) {}

            std::vector<int> get() override {
                int key = PlayerShortcuts::binding(action);
                return key ? std::vector<int>{key} : std::vector<int>{};
            }

            void set(const std::vector<int>& combos) override {
                PlayerShortcuts::setBinding(action, combos.empty() ? 0 : combos.front());
            }

            void reset() override {
                PlayerShortcuts::reset(action);
            }

        private:
            PlayerShortcuts::Action action;
        };

        float mainX() {
            return Page::left() + (MainWindow::mobile ? 0.0f : SIDE_W + 14.0f);
        }

        float mainW() {
            return Page::right() - mainX();
        }

        void select(const std::string& id, const std::shared_ptr<Choice>& choice, float rowY, bool blocked,
                    float width = SELECT_W) {
            SelectWidget widget(id, choice);
            if constexpr (MainWindow::mobile) {
                width = std::min(width, 134.0f);
            }
            widget.bounds(Page::controlRight() - width, rowY + Page::FIELD_Y, width, FIELD_H).block(blocked);
            widget.paint();
        }

        void toggle(const std::string& id, std::function<bool()> read, std::function<void(bool)> write, float rowY,
                    bool blocked) {
            auto flag = std::make_shared<FlagBinding>(id, std::move(read), std::move(write));
            ToggleWidget widget(id, flag, true);
            widget.bounds(Page::controlRight() - 30.0f, rowY + (Page::ROW_H - 18.0f) * 0.5f, 30.0f, 18.0f)
                    .hitArea(mainX(), rowY, mainW(), Page::ROW_H)
                    .block(blocked);
            widget.paint();
        }

        void value(const std::string& text, float rowY) {
            float w = UiFont::width(text, UiFont::MEDIUM, UiWidgets::TEXT_CONTROL);
            UiRender::textLine(text, Page::controlRight() - w, rowY, Page::ROW_H, UiTheme::textMuted(), UiFont::MEDIUM,
                               UiWidgets::TEXT_CONTROL);
        }

        bool action(const std::string& id, const std::string& text, int glyph, float rowY, bool blocked) {
            float w = Page::buttonWidth(text, glyph);
            return Page::button(id, text, Page::controlRight() - w, rowY + Page::FIELD_Y, w, false, blocked, glyph,
                                FIELD_H);
        }

        bool configFlag(const char* key, bool fallback) {
            return Config::data().value(key, fallback);
        }

        void setConfigFlag(const char* key, bool on) {
            Config::data()[key] = on;
            Config::save();
        }

        std::vector<std::pair<int, std::string>> qualities() {
            std::vector<std::pair<int, std::string>> out;
            for (int i = 0; i < Player::QUALITY_COUNT; i++) {
                out.emplace_back(i, Player::qualityName((Player::Quality) i));
            }
            return out;
        }

        void cardPage(const std::string& id, int rows, bool covered, const std::function<void(float, bool)>& paint) {
            float top = Page::top() + (MainWindow::mobile ? MOBILE_TABS_HEIGHT : 0.0f);
            Page::Scroll body(id, top, MainWindow::contentBottom() - MainWindow::contentInset() - 14.0f,
                              rows * Page::ROW_H);
            bool outside = body.begin();
            bool blocked = outside || covered;
            float y = body.top - body.offset;
            Page::card(y, rows);
            paint(y, blocked);
            body.end();
        }

        void playbackRows(float y, bool blocked) {
            using Source = PlaybackSource::Mode;
            Page::label("音源解析", y);
            select("settings#playbackSource",
                   ModeBinding::mapped<Source>(
                           "settings#playbackSource", PlaybackSource::mode, PlaybackSource::setMode,
                           {{Source::Auto, "自动"}, {Source::Official, "网易云官方"},
                            {Source::Org, "GD Studio · 国内"}, {Source::Xyz, "GD Studio · 国际"},
                            {Source::MusicApi, "GD Studio · API"}}),
                   y, blocked);
            y += Page::ROW_H;

            Page::label("播放音质", y);
            select("settings#quality",
                   ModeBinding::mapped<int>(
                           "settings#quality", [] { return (int) Player::quality(); },
                           [](int value) { Player::setQuality((Player::Quality) value); }, qualities()),
                   y, blocked);
            y += Page::ROW_H;

            Page::label("音乐淡入淡出", y);
            toggle("settings#fade", [] { return Player::fade(); }, [](bool on) { Player::setFade(on); }, y, blocked);
            y += Page::ROW_H;

            Page::label("音量平衡", y);
            toggle(
                    "settings#balance", [] { return Player::volumeBalance(); },
                    [](bool on) { Player::setVolumeBalance(on); }, y, blocked);
            y += Page::ROW_H;

            Page::label("输出设备", y);
            std::vector<std::pair<std::string, std::string>> outputs = {{std::string(), "系统默认"}};
            for (const std::string& name : Player::outputDevices()) {
                outputs.emplace_back(name, name);
            }
            std::string active = Player::outputDevice();
            select("settings#output",
                   ModeBinding::mapped<std::string>(
                           "settings#output", [] { return Player::outputDevice(); },
                           [](const std::string& name) { Player::setOutputDevice(name); }, std::move(outputs),
                           active.empty() ? "系统默认" : active),
                   y, blocked, DEVICE_W);
            y += Page::ROW_H;

            Page::label("界面音效", y);
            toggle(
                    "settings#sounds", [] { return Appearance::uiSounds(); },
                    [](bool on) { Appearance::setUiSounds(on); }, y, blocked);
            y += Page::ROW_H;

            for (int i = 0; i < PlayerShortcuts::Count; ++i) {
                auto action = (PlayerShortcuts::Action) i;
                auto id = "settings#shortcut" + std::to_string(i);
                Page::label(std::string("快捷键 · ") + PlayerShortcuts::label(action), y);
                ShortcutWidget widget(id, std::make_shared<ShortcutBinding>(id, action));
                widget.bounds(Page::controlRight() - SELECT_W, y + Page::FIELD_Y, SELECT_W, FIELD_H).block(blocked);
                widget.paint();
                y += Page::ROW_H;
            }
        }

        void lyricsRows(float y, bool blocked) {
            using namespace LyricsAppearance;
            Page::label("全屏播放器样式", y);
            select("settings#lyricPreset",
                   ModeBinding::mapped<Preset>("settings#lyricPreset", preset, apply,
                                              {{Preset::Classic, "经典样式"}, {Preset::Fluid, "流体样式"}}, "自定义"),
                   y, blocked);
            y += Page::ROW_H;
            Page::label("全屏背景", y);
            select("settings#lyricBackground",
                   ModeBinding::mapped<Background>(
                           "settings#lyricBackground", [] { return options().background; }, setBackground,
                           {{Background::Classic, "封面模糊"}, {Background::Fluid, "流体配色"},
                            {Background::Solid, "纯色"}}),
                   y, blocked);
            y += Page::ROW_H;
            for (const auto& effect : effects) {
                Page::label(effect.label, y);
                toggle(effect.key, [effect] { return options().*effect.value; },
                       [effect](bool on) { setEffect(effect, on); }, y, blocked);
                y += Page::ROW_H;
            }
            Page::label("歌词显示模式", y);
            select("settings#lyricMode",
                   ModeBinding::mapped<bool>(
                           "settings#lyricMode", [] { return LyricsView::motion(); },
                           [](bool on) { LyricsView::setMotion(on); }, {{false, "滚动"}, {true, "动态"}}),
                   y, blocked);
            y += Page::ROW_H;

            Page::label("显示歌词翻译", y);
            toggle(
                    "settings#translation", [] { return configFlag("lyricTranslation", true); },
                    [](bool on) { setConfigFlag("lyricTranslation", on); }, y, blocked);
            y += Page::ROW_H;

            Page::label("还原被打码的脏话", y);
            toggle(
                    "settings#fixFuck", [] { return configFlag("fixFuck", true); },
                    [](bool on) {
                        setConfigFlag("fixFuck", on);
                        Lyrics::reload();
                    },
                    y, blocked);
            if (!DesktopLyrics::supported()) {
                return;
            }
            y += Page::ROW_H;

            Page::label("桌面歌词", y);
            toggle(
                    "settings#desktopLyrics", [] { return DesktopLyrics::enabled(); },
                    [](bool on) { DesktopLyrics::setEnabled(on); }, y, blocked);
            y += Page::ROW_H;

            Page::label("桌面歌词显示行数", y);
            select("settings#desktopLines",
                   ModeBinding::mapped<int>(
                           "settings#desktopLines", [] { return DesktopLyrics::lines(); },
                           [](int count) { DesktopLyrics::setLines(count); },
                           {{1, "1 句"}, {2, "2 句"}, {3, "3 句"}, {5, "5 句"}}),
                   y, blocked);
            y += Page::ROW_H;

            Page::label("桌面歌词对齐方式", y);
            select("settings#desktopAlign",
                   ModeBinding::mapped<int>(
                           "settings#desktopAlign", [] { return DesktopLyrics::align(); },
                           [](int value) { DesktopLyrics::setAlign(value); },
                           {{DesktopLyrics::ALIGN_LEFT, "左对齐"},
                            {DesktopLyrics::ALIGN_CENTER, "居中"},
                            {DesktopLyrics::ALIGN_RIGHT, "右对齐"}}),
                   y, blocked);
            y += Page::ROW_H;

            Page::label("锁定桌面歌词", y);
            toggle(
                    "settings#desktopLocked", [] { return DesktopLyrics::locked(); },
                    [](bool on) { DesktopLyrics::setLocked(on); }, y, blocked);
            y += Page::ROW_H;

            Page::label("全屏时隐藏桌面歌词", y);
            toggle(
                    "settings#desktopYield", [] { return DesktopLyrics::hiddenOnFullscreen(); },
                    [](bool on) { DesktopLyrics::setHiddenOnFullscreen(on); }, y, blocked);
        }

        void networkRows(float y, bool blocked) {
            Page::label("境外服务使用系统代理", y);
            toggle(
                    "settings#systemProxy", [] { return ProxyHttp::enabled(); },
                    [](bool on) { ProxyHttp::setEnabled(on); }, y, blocked);
        }

        std::string folderText() {
            std::u8string text = Downloads::folder().u8string();
            return std::string(text.begin(), text.end());
        }

        void downloadRows(float y, bool blocked) {
            Page::label("下载位置", y);
            auto folder = std::make_shared<TextBinding>(
                    "settings#folder", [] { return folderText(); },
                    [](const std::string& text) {
                        Config::data()["downloadFolder"] = text;
                        Config::save();
                    },
                    "音乐文件夹里的 B Music");
            folder->limit = 260;
            const std::string choose = "选择";
            float chooseW = Page::buttonWidth(choose, Icon::FOLDER_OPEN);
            if (Page::button("settings#chooseFolder", choose, Page::controlRight() - chooseW, y + Page::FIELD_Y,
                             chooseW, false, blocked, Icon::FOLDER_OPEN, FIELD_H)) {
                FileDialog::openFolder("选择下载位置", [](const std::vector<std::filesystem::path>& folders) {
                    std::u8string text = folders.front().u8string();
                    Config::data()["downloadFolder"] = std::string(text.begin(), text.end());
                    Config::save();
                });
            }
            TextFieldWidget field(folder);
            float fieldWidth = std::min(WIDE_FIELD, Page::controlRight() - mainX() - chooseW - 112.0f);
            float fieldX = Page::controlRight() - chooseW - 8.0f - fieldWidth;
            field.box(fieldX, y + Page::FIELD_Y, fieldWidth, FIELD_H)
                    .radius(7.0f)
                    .bounds(fieldX, y + Page::FIELD_Y, fieldWidth, FIELD_H)
                    .block(blocked);
            field.paint();
            y += Page::ROW_H;

            Page::label("打开下载文件夹", y);
            if (action("settings#openFolder", "打开", Icon::FOLDER_OPEN, y, blocked)) {
                Downloads::openFolder();
            }
            y += Page::ROW_H;

            Page::label("恢复默认位置", y);
            if (action("settings#resetFolder", "恢复", Icon::REFRESH, y, blocked)) {
                Config::data()["downloadFolder"] = std::string();
                Config::save();
            }
            y += Page::ROW_H;

            Page::label("下载音质", y);
            std::vector<std::pair<int, std::string>> options = {{-1, "跟随播放音质"}};
            for (const auto& option : qualities()) {
                options.push_back(option);
            }
            select("settings#downloadQuality",
                   ModeBinding::mapped<int>(
                           "settings#downloadQuality", [] { return Config::data().value("downloadQuality", -1); },
                           [](int value) {
                               Config::data()["downloadQuality"] = value;
                               Config::save();
                           },
                           std::move(options)),
                   y, blocked);
            y += Page::ROW_H;

            Page::label("音乐命名格式", y);
            select("settings#downloadNaming",
                   ModeBinding::mapped<Downloads::Naming>(
                           "settings#downloadNaming", [] { return Downloads::naming(); },
                           [](Downloads::Naming value) { Downloads::setNaming(value); },
                           {{Downloads::Naming::Title, "歌曲名"},
                            {Downloads::Naming::ArtistTitle, "歌手 - 歌曲名"},
                            {Downloads::Naming::TitleArtist, "歌曲名 - 歌手"}}),
                   y, blocked);
            y += Page::ROW_H;

            Page::label("文件分类", y);
            select("settings#downloadGrouping",
                   ModeBinding::mapped<Downloads::Grouping>(
                           "settings#downloadGrouping", [] { return Downloads::grouping(); },
                           [](Downloads::Grouping value) { Downloads::setGrouping(value); },
                           {{Downloads::Grouping::None, "关闭"},
                            {Downloads::Grouping::Artist, "按歌手分"},
                            {Downloads::Grouping::ArtistAlbum, "按歌手和专辑分"}}),
                   y, blocked);
        }

        void lookRows(float y, bool blocked) {
            if constexpr (MainWindow::mobile) {
                Page::label("屏幕方向", y);
                select("settings#orientation",
                       ModeBinding::mapped<bool>("settings#orientation", Appearance::landscapeRequested,
                                                 Appearance::setLandscape, {{false, "竖屏"}, {true, "横屏"}}),
                       y, blocked);
                y += Page::ROW_H;
            }
            Page::label("主题", y);
            std::vector<std::pair<std::string, std::string>> themes;
            for (const Appearance::Theme& theme : Appearance::themes()) {
                themes.emplace_back(theme.key, theme.label);
            }
            select("settings#theme",
                   ModeBinding::mapped<std::string>(
                           "settings#theme", [] { return Appearance::theme().key; },
                           [](std::string key) { Appearance::setTheme(key); }, std::move(themes)),
                   y, blocked);
            y += Page::ROW_H;

            Page::label("主题色", y);
            auto accent = Bind::color(
                    "settings#accent", [] { return Appearance::accent(); },
                    [](uint32_t argb) { Appearance::setAccent(argb); });
            accent->resetTo(Appearance::defaultAccent());
            std::string picker = ThemeRuntime::accentPicker();
            accent->opaque = true;
            accent->hueOnly = picker == "hue";
            bool locked = picker == "none";
            float swatchX = Page::controlRight() - 15.0f;
            float savedAlpha = UiRender::alphaMul;
            if (locked) {
                UiRender::alphaMul = savedAlpha * 0.45f;
            }
            SwatchWidget swatch(accent);
            swatch.swatchAt(swatchX, y + Page::SWATCH_Y)
                    .picker(swatchX - 214.0f - 12.0f, y + (accent->hueOnly ? 7.0f : -120.0f))
                    .hoverRing()
                    .block(blocked || locked);
            swatch.paint();
            UiRender::alphaMul = savedAlpha;
            y += Page::ROW_H;

            Page::label("界面缩放", y);
            std::vector<std::pair<int, std::string>> zooms;
            for (int percent : Appearance::zooms()) {
                zooms.emplace_back(percent, std::to_string(percent) + "%");
            }
            select("settings#zoom",
                   ModeBinding::mapped<int>(
                           "settings#zoom", [] { return Appearance::zoom(); },
                           [](int percent) { Appearance::setZoom(percent); }, std::move(zooms)),
                   y, blocked);
            y += Page::ROW_H;

            Page::label("播放栏样式", y);
            select("settings#bar",
                   ModeBinding::mapped<bool>(
                           "settings#bar", [] { return PlayerBar::docked(); },
                           [](bool docked) { PlayerBar::setDocked(docked); },
                           {{true, "贴在底部"}, {false, "悬浮卡片"}}),
                   y, blocked);
            y += Page::ROW_H;

            Page::label("播放栏颜色跟随封面", y);
            toggle(
                    "settings#barTint", [] { return PlayerBar::coverTint(); },
                    [](bool on) { PlayerBar::setCoverTint(on); }, y, blocked);
            y += Page::ROW_H;

            Page::label("使用系统窗口边框", y);
            toggle(
                    "settings#systemFrame", [] { return Appearance::systemFrame(); },
                    [](bool on) { Appearance::setSystemFrame(on); }, y, blocked);
            y += Page::ROW_H;

            Page::label("记住窗口大小", y);
            toggle(
                    "settings#rememberWindow", [] { return Appearance::rememberWindow(); },
                    [](bool on) { Appearance::setRememberWindow(on); }, y, blocked);
            if (!Appearance::traySupported()) {
                return;
            }
            y += Page::ROW_H;

            Page::label("关闭窗口时", y);
            select("settings#closeAction",
                   ModeBinding::mapped<bool>(
                           "settings#closeAction", [] { return Appearance::closeToTray(); },
                           [](bool on) { Appearance::setCloseToTray(on); },
                           {{false, "退出"}, {true, "最小化到托盘"}}),
                   y, blocked);
        }

        void aboutRows(float y, bool blocked) {
            Page::label("名称", y);
            value(AppInfo::NAME, y);
            y += Page::ROW_H;

            Page::label("版本", y);
            value(AppInfo::VERSION, y);
            y += Page::ROW_H;

            Page::label("数据文件夹", y);
            if (action("settings#dataFolder", "打开", Icon::FOLDER_OPEN, y, blocked)) {
                Platform::open(Paths::dataDirectory());
            }
#if defined(_WIN32)
            y += Page::ROW_H;
            Page::label("软件更新", y);
            using WindowsUpdate::State;
            switch (WindowsUpdate::state()) {
                case State::Checking: value("正在检查…", y); break;
                case State::Downloading: value("正在下载并校验…", y); break;
                case State::Restarting: value("正在重启…", y); break;
                case State::Available:
                    if (action("settings#installUpdate", "安装 " + WindowsUpdate::latestVersion() + " 并重启",
                               Icon::DOWNLOAD, y, blocked)) {
                        WindowsUpdate::install();
                    }
                    break;
                default:
                    if (action("settings#checkUpdate", "检查更新", Icon::REFRESH, y, blocked)) {
                        WindowsUpdate::check(true);
                    }
                    break;
            }
#endif
        }

        void drawSection(int section, bool covered) {
            switch (section) {
                case SECTION_LYRICS:
                    cardPage("settings#lyrics", (int) LyricsAppearance::effects.size() +
                                    (DesktopLyrics::supported() ? 10 : 5), covered, lyricsRows);
                    break;
                case SECTION_DOWNLOADS: cardPage("settings#downloads", 6, covered, downloadRows); break;
                case SECTION_NETWORK: cardPage("settings#network", 1, covered, networkRows); break;
                case SECTION_LOOK:
                    cardPage("settings#look", 7 + (MainWindow::mobile ? 1 : 0) + (Appearance::traySupported() ? 1 : 0),
                             covered, lookRows);
                    break;
                case SECTION_ABOUT:
#if defined(_WIN32)
                    cardPage("settings#about", 4, covered, aboutRows);
#else
                    cardPage("settings#about", 3, covered, aboutRows);
#endif
                    break;
                default: cardPage("settings#playback", 6 + PlayerShortcuts::Count, covered, playbackRows); break;
            }
        }

        void rail(bool covered) {
            float y = Page::top();
            if constexpr (MainWindow::mobile) {
                std::vector<std::pair<int, std::string>> tabs;
                for (const Tab& tab : TABS) {
                    tabs.emplace_back(tab.section, tab.label);
                }
                auto binding = ModeBinding::mapped<int>("settings#mobileTabs", [] { return sections.page; },
                                                        [](int value) { sections.go(value); }, std::move(tabs));
                SelectWidget widget("settings#mobileTabs", binding);
                widget.bounds(Page::left(), y, Page::width(), 44.0f).block(covered);
                widget.paint();
                return;
            }
            for (const Tab& tab : TABS) {
                NavItemWidget item("settings#tab#" + std::to_string(tab.section), Ui::glyph(tab.glyph), tab.label);
                item.selected(sections.page == tab.section).bounds(Page::left(), y, SIDE_W, NAV_ITEM_H).block(covered);
                item.paint();
                if (item.pressed) {
                    sections.go(tab.section);
                }
                y += NAV_STEP;
            }
        }
    }

    void draw() {
        bool covered = NewUi::overlayCoversMouse();
        rail(covered);
        sections.begin();
        Page::Column column(mainX());
        drawSection(sections.page, covered);
        sections.end();
    }
}
