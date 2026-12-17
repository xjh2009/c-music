#pragma once

#include <core/base/types.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace Account {

    struct Profile {
        std::int64_t userId = 0;
        std::string nickname;
        std::string avatar;
        std::string detail;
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
    void start();
    void stop();
    void signIn(const b_music_base_ncm::LoginProfile& login, bool imported);
    void useUid(const b_music_base_ncm::UserInfo& user);
    void signOut();
}
