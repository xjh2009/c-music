#include "ui/imgui/screens/search/RecognitionDialog.h"

#include "app/music/SongRecognition.h"
#include "app/player/Player.h"
#include "ui/imgui/panel/Icon.h"
#include "ui/imgui/panel/UiFont.h"
#include "ui/imgui/panel/UiRender.h"
#include "ui/imgui/panel/UiTheme.h"
#include "ui/imgui/panel/UiWidgets.h"
#include "ui/imgui/screens/shell/Dialog.h"
#include "ui/imgui/screens/shell/MainWindow.h"
#include "ui/imgui/screens/shell/Page.h"

namespace RecognitionDialog {
    namespace {
        constexpr auto ID = "recognition";

        void draw(float x, float y, float w, float h) {
            if (Dialog::header(ID, "听歌识曲", x, y, w)) {
                return;
            }
            using SongRecognition::State;
            const State state = SongRecognition::state();
            std::string status;
            switch (state) {
                case State::Idle: status = "采集约 6 秒系统声音，仅发送音频指纹"; break;
                case State::Permission: status = "等待 Android 录音权限…"; break;
                case State::Consent: status = "等待系统播放音频捕获授权…"; break;
                case State::Recording: status = "正在采集系统声音…"; break;
                case State::Matching: status = "正在匹配网易云曲库…"; break;
                case State::Found: status = "匹配结果"; break;
                case State::NoMatch: status = "没有识别到歌曲，可以再试一次"; break;
                case State::Failed: status = SongRecognition::problem(); break;
            }
            const float left = x + Dialog::PAD;
            const float width = w - 2.0f * Dialog::PAD;
            constexpr float TEXT_SIZE = UiWidgets::TEXT_CONTROL;
            UiRender::textLine(UiFont::fitEnd(status, UiFont::MEDIUM, TEXT_SIZE, width), left, y + Dialog::HEADER,
                               28.0f, state == State::Failed ? UiTheme::danger() : UiTheme::textMuted(),
                               UiFont::MEDIUM, TEXT_SIZE);
            if (state == State::Recording) {
                Page::progressRing(x + w * 0.5f, y + 139.0f, SongRecognition::progress());
            }
            const auto& songs = SongRecognition::songs();
            for (std::size_t index = 0; index < songs.size(); ++index) {
                const auto& song = songs[index];
                const float row = y + 97.0f + 43.0f * static_cast<float>(index);
                const auto suffix = std::to_string(song.id);
                const std::string text = song.artists.empty() ? song.name : song.name + " · " + song.artists;
                if (Page::button("recognition#song" + suffix,
                                 UiFont::fitEnd(text, UiFont::MEDIUM, TEXT_SIZE, width - 66.0f), left, row,
                                 width - 43.0f, false, false, 0, 34.0f)) {
                    const auto selected = song;
                    Dialog::close();
                    MainWindow::showSong(selected);
                    return;
                }
                if (Page::iconButton("recognition#play" + suffix, Icon::PLAY, "播放", left + width - 32.0f,
                                     row + 3.0f)) {
                    Player::play(songs, index);
                    Dialog::close();
                    return;
                }
            }
            const bool listening = state == State::Permission || state == State::Consent ||
                    state == State::Recording || state == State::Matching;
            const std::string label = listening ? "取消" : state == State::Idle ? "开始识曲" : "再听一次";
            const float buttonWidth = Dialog::buttonWidth(label);
            if (Page::button("recognition#action", label, left + width - buttonWidth, y + h - Dialog::FOOTER,
                             buttonWidth, !listening, false, 0, Dialog::BUTTON_H)) {
                if (listening) {
                    Dialog::close();
                } else {
                    SongRecognition::start();
                }
            }
        }
    }

    void open() {
        SongRecognition::cancel();
        Dialog::open(ID, 398.0f, 280.0f, draw, SongRecognition::cancel);
    }
}
