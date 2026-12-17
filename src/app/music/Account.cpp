#include "app/music/Account.h"
#include "app/music/Checkin.h"
#include "app/music/Profile.h"
#include "app/music/Library.h"
#include "app/music/Login.h"
#include "app/music/MusicApi.h"
#include "app/system/Config.h"
#include "app/system/Json.h"
#include "app/system/Notices.h"
#include "app/system/Store.h"

#include <algorithm>
#include <utility>
#include "app/system/Platform.h"

#include <core/crypto/crypto.hpp>

#include <chrono>

namespace Account {
    namespace {
        constexpr auto LIST = "savedAccounts";
        constexpr auto ACTIVE = "activeAccount";
        constexpr auto IMPORTED = "sessionImported";
        constexpr auto UID = "publicUserId";
        using Clock = std::chrono::steady_clock;

        SavedProfile current;
        std::vector<SavedProfile> saved;
        bool checking = false;
        unsigned revision = 0;
        Clock::time_point refreshAt;

        std::int64_t idOf(const nlohmann::json& value, const char* key) {
            auto field = value.find(key);
            return field != value.end() && field->is_number_integer() ? field->get<std::int64_t>() : 0;
        }

        std::string sessionKey(std::int64_t id) {
            return "Session." + std::to_string(id);
        }

        auto find(std::int64_t id, bool publicOnly) {
            return std::find_if(saved.begin(), saved.end(), [=](const SavedProfile& entry) {
                return entry.profile.userId == id && entry.publicOnly == publicOnly;
            });
        }

        void persist() {
            auto& config = Config::data();
            auto entries = nlohmann::json::array();
            for (const auto& [profile, publicOnly, imported] : saved) {
                entries.push_back({{"id", profile.userId}, {"nickname", profile.nickname}, {"avatar", profile.avatar},
                                   {"detail", profile.detail}, {"public", publicOnly}, {"imported", imported}});
            }
            config[LIST] = std::move(entries);
            config[ACTIVE] = {{"id", current.profile.userId}, {"public", current.publicOnly}};
            config.erase(UID);
            config.erase(IMPORTED);
            Config::save();
        }

        void apply(SavedProfile value) {
            ++revision;
            checking = false;
            current = std::move(value);
            Checkin::clear();
            ::Profile::clear();
            refreshAt = {};
            Library::clear();
            if (current.profile.userId > 0) {
                refreshMembership();
                Library::refresh();
            }
        }

        void remember(SavedProfile value) {
            auto existing = find(value.profile.userId, value.publicOnly);
            if (existing == saved.end()) {
                saved.push_back(value);
            } else {
                *existing = value;
            }
            apply(std::move(value));
            persist();
        }

        void verify(bool imported) {
            checking = true;
            const auto serial = revision;
            MusicApi::request<b_music_base_ncm::LoginProfile>(
                    [](MusicApi::Client& client) { return client.get_login_status(); },
                    [serial, imported](MusicApi::Result<b_music_base_ncm::LoginProfile> result) {
                        if (serial != revision) {
                            return;
                        }
                        checking = false;
                        if (result && result->is_login && result->user_id() > 0 &&
                            (current.profile.userId == 0 || current.profile.userId == result->user_id())) {
                            signIn(*result, imported);
                        } else if (result && current.profile.userId > 0) {
                            apply({});
                            MusicApi::switchSession({});
                            persist();
                            Notices::add(Notices::Kind::Failed, "账户会话已失效，请重新登录", 3500);
                        } else if (!result && current.profile.userId > 0) {
                            Library::refresh();
                        }
                    });
        }

        Membership membershipOf(const b_music_base_ncm::VipInfoResult& info) {
            if (info.now <= 0) {
                return Membership::Unknown;
            }
            auto active = [&info](const b_music_base_ncm::VipPackageInfo& entry) {
                return entry.expire_time && *entry.expire_time > info.now;
            };
            if (active(info.redplus)) {
                return Membership::Svip;
            }
            if (active(info.associator)) {
                return Membership::Vip;
            }
            return active(info.music_package) ? Membership::Package : Membership::Free;
        }

        std::int64_t expireOf(const b_music_base_ncm::VipInfoResult& info, Membership membership) {
            switch (membership) {
                case Membership::Svip: return info.redplus.expire_time.value_or(0);
                case Membership::Vip: return info.associator.expire_time.value_or(0);
                case Membership::Package: return info.music_package.expire_time.value_or(0);
                default: return 0;
            }
        }
    }

    bool signedIn() { return current.profile.userId > 0 && !current.publicOnly && !checking; }
    bool usingUid() { return current.profile.userId > 0 && current.publicOnly; }
    bool restoring() { return checking; }
    const Profile& profile() { return current.profile; }
    const std::vector<SavedProfile>& profiles() { return saved; }

    void refreshMembership() {
        if (!signedIn() || Clock::now() < refreshAt) {
            return;
        }
        refreshAt = Clock::time_point::max();
        MusicApi::request<b_music_base_ncm::VipInfoResult>(
                [](MusicApi::Client& client) { return client.get_vip_info(); },
                [session = MusicApi::sessionId()](MusicApi::Result<b_music_base_ncm::VipInfoResult> result) {
                    if (session != MusicApi::sessionId() || !signedIn()) {
                        return;
                    }
                    current.profile.membership = Membership::Unknown;
                    current.profile.vipLevel = 0;
                    current.profile.membershipExpire = 0;
                    refreshAt = Clock::now() + std::chrono::seconds(5);
                    if (result && result->code == 200 && result->user_id == current.profile.userId) {
                        current.profile.membership = membershipOf(*result);
                        current.profile.vipLevel = std::max(0, result->red_vip_level);
                        current.profile.membershipExpire = expireOf(*result, current.profile.membership);
                        if (current.profile.membership != Membership::Unknown) {
                            refreshAt = Clock::now() + std::chrono::minutes(5);
                        }
                    }
                });
    }

    void openWeb(const std::string& path) {
        const std::string plain = "https://music.163.com" + path;
        if (!signedIn() || !MusicApi::ready()) {
            Platform::openUrl(plain);
            return;
        }
        MusicApi::request<std::string>(
                [](MusicApi::Client& client) { return client.get_sso_login_token(); },
                [path, plain, session = MusicApi::sessionId()](MusicApi::Result<std::string> result) {
                    if (!result || session != MusicApi::sessionId() || !signedIn()) {
                        Platform::openUrl(plain);
                        return;
                    }
                    using b_music_base_ncm::crypto::url_encode;
                    Platform::openUrl("https://music.163.com/sso/login?token=" + url_encode(*result) +
                                      "&uid=" + std::to_string(current.profile.userId) + "&url=" + url_encode(path) +
                                      "&forceReplaceLogin=true");
                });
    }

    void updateProfile(const std::string& nickname, const std::string& avatar) {
        if (!nickname.empty()) {
            current.profile.nickname = nickname;
        }
        if (!avatar.empty()) {
            current.profile.avatar = avatar;
        }
        auto entry = find(current.profile.userId, current.publicOnly);
        if (entry != saved.end()) {
            *entry = current;
            persist();
        }
    }

    void start() {
        if (!MusicApi::ready()) {
            return;
        }
        auto& config = Config::data();
        const auto entries = config.find(LIST);
        if (entries != config.end() && entries->is_array()) {
            for (const auto& entry : *entries) {
                const auto id = idOf(entry, "id");
                if (id > 0) {
                    saved.push_back({{id, Json::text(entry, "nickname"), Json::text(entry, "avatar"),
                                      Json::text(entry, "detail")},
                                     Json::boolean(entry, "public"), Json::boolean(entry, "imported")});
                }
            }
        }
        const auto active = config.find(ACTIVE);
        if (active != config.end()) {
            select(idOf(*active, "id"), Json::boolean(*active, "public"));
            return;
        }
        auto uid = idOf(config, UID);
        if (uid > 0) {
            if (MusicApi::hasSession()) {
                const auto imported = Json::boolean(config, IMPORTED);
                MusicApi::request<b_music_base_ncm::LoginProfile>(
                        [](MusicApi::Client& client) {
                            auto result = client.get_login_status();
                            if (result && result->is_login && result->user_id() > 0) {
                                if (auto sealed = Store::protect(client.cookies().export_session_json());
                                    sealed && Store::save(sessionKey(result->user_id()), *sealed, false)) {
                                    return result;
                                }
                                return MusicApi::Result<b_music_base_ncm::LoginProfile>(
                                        b_music_base_ncm::make_error(b_music_base_ncm::Errc::IoFailure));
                            }
                            return result;
                        },
                        [imported](MusicApi::Result<b_music_base_ncm::LoginProfile> result) {
                            if (result && result->is_login && result->user_id() > 0) {
                                const auto id = result->user_id();
                                if (find(id, false) == saved.end()) {
                                    saved.push_back({{id, result->nickname(), result->avatar_url(), {}}, false, imported});
                                    if (current.profile.userId > 0) {
                                        persist();
                                    }
                                }
                            }
                        });
            }
            checking = true;
            MusicApi::request<b_music_base_ncm::UserDetailResult>(
                    [uid](MusicApi::Client& client) { return client.get_user_detail(uid, true); },
                    [uid](MusicApi::Result<b_music_base_ncm::UserDetailResult> result) {
                        checking = false;
                        if (result && result->code == 200 && result->profile.user_id == uid) {
                            useUid(result->profile);
                        } else {
                            Notices::add(Notices::Kind::Failed, "公开主页加载失败，请重新输入 UID", 3500);
                        }
                    });
        } else if (MusicApi::hasSession()) {
            verify(Json::boolean(config, IMPORTED));
        }
    }

    void stop() {
        if (signedIn()) {
            MusicApi::saveSession(sessionKey(current.profile.userId));
        }
    }

    void add() {
        stop();
        Login::stopQr();
        MusicApi::switchSession({});
        apply({});
        persist();
    }

    void select(std::int64_t id, bool publicOnly) {
        if (id <= 0) {
            MusicApi::switchSession({});
            return;
        }
        auto entry = find(id, publicOnly);
        if (entry == saved.end() || Login::busy() || checking ||
            (current.profile.userId == id && current.publicOnly == publicOnly)) {
            return;
        }
        stop();
        Login::stopQr();
        auto selected = *entry;
        if (!MusicApi::switchSession(publicOnly ? std::string() : sessionKey(id))) {
            Notices::add(Notices::Kind::Failed, "找不到已保存的登录会话，请重新登录", 3500);
            return;
        }
        if (publicOnly) {
            apply(std::move(selected));
        } else {
            ++revision;
            current = std::move(selected);
            Checkin::clear();
            ::Profile::clear();
            refreshAt = {};
            Library::clear();
            verify(current.imported);
        }
        persist();
    }

    void signIn(const b_music_base_ncm::LoginProfile& login, bool imported) {
        checking = false;
        if (MusicApi::saveSession(sessionKey(login.user_id()))) {
            Store::remove("Session");
        } else {
            Notices::add(Notices::Kind::Failed, "登录会话未能保存", 3500);
        }
        remember({{login.user_id(), login.nickname(), login.avatar_url(), {}}, false, imported});
    }

    void useUid(const b_music_base_ncm::UserInfo& user) {
        stop();
        MusicApi::switchSession({});
        remember({{user.user_id, user.nickname, user.avatar_url, user.signature}, true, false});
    }

    void signOut() {
        if (!signedIn() && !usingUid()) {
            return;
        }
        auto entry = find(current.profile.userId, current.publicOnly);
        if (entry != saved.end()) {
            saved.erase(entry);
        }
        if (signedIn()) {
            MusicApi::endSession(sessionKey(current.profile.userId), !current.imported);
        }
        apply({});
        persist();
    }
}
