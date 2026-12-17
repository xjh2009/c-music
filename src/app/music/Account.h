#pragma once

#include <core/base/types.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace Account {

    enum class Membership { Unknown, Free, Package, Vip, Svip };

    struct Profile {
        std::int64_t userId = 0;
        std::string nickname;
        std::string avatar;
        std::string detail;
        Membership membership = Membership::Unknown;
        int vipLevel = 0;
        std::int64_t membershipExpire = 0;
    };

    struct SavedProfile {
        Profile profile;
        bool publicOnly = false;
        bool imported = false;
    };

    bool signedIn();
    bool usingUid();
    bool restoring();
    const Profile& profile();
    const std::vector<SavedProfile>& profiles();
    void select(std::int64_t id, bool publicOnly);
    void add();
    void refreshMembership();
    void openWeb(const std::string& path);
    void updateProfile(const std::string& nickname, const std::string& avatar);
    void start();
    void stop();
    void signIn(const b_music_base_ncm::LoginProfile& login, bool imported);
    void useUid(const b_music_base_ncm::UserInfo& user);
    void signOut();
}
