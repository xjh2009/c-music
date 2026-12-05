#include "app/system/Services.h"
#include "app/music/Account.h"
#include "app/music/Downloads.h"
#include "app/music/LocalMusic.h"
#include "app/music/Login.h"
#include "app/music/Lyrics.h"
#include "app/music/MusicApi.h"
#include "app/music/MusicSearch.h"
#include "app/music/SongRecognition.h"
#include "app/player/MvPlayer.h"
#include "app/player/Player.h"
#include "app/system/ProxyHttp.h"
#include "app/system/WindowsUpdate.h"

namespace Services {

    void start() {
        ProxyHttp::start();
        MusicApi::start();
        Account::start();
        Player::start();
        Downloads::start();
#if defined(_WIN32)
        WindowsUpdate::check(false);
#endif
    }

    void poll() {
        MusicApi::poll();
        Login::poll();
        MusicSearch::poll();
        SongRecognition::poll();
        Player::poll();
        Lyrics::poll();
        MvPlayer::poll();
        Downloads::poll();
        LocalMusic::poll();
#if defined(_WIN32)
        WindowsUpdate::poll();
#endif
    }

    void stop() {
        SongRecognition::cancel();
#if defined(_WIN32)
        WindowsUpdate::stop();
#endif
        LocalMusic::stop();
        Downloads::stop();
        MvPlayer::close();
        Player::stop();
        Login::stop();
        Account::stop();
        MusicApi::stop();
    }
}
