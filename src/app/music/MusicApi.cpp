#include "app/music/MusicApi.h"
#include "app/system/Store.h"

#include <optional>

namespace MusicApi {

    namespace {
        const char* const SESSION = "Session";

        std::shared_ptr<Client> instance;
        std::unique_ptr<AsyncTasks> tasks;
        std::uint64_t generation = 0;
        thread_local std::uint64_t requestSession = 0;

        struct RequestScope {
            std::uint64_t previous;

            explicit RequestScope(std::uint64_t id) : previous(std::exchange(requestSession, id)) {}

            ~RequestScope() {
                requestSession = previous;
            }
        };
    }

    void start() {
        if (instance) {
            return;
        }
        if (!switchSession(SESSION)) {
            switchSession({});
        }
        tasks = std::make_unique<AsyncTasks>();
    }

    void poll() {
        if (tasks) {
            tasks->poll();
        }
    }

    void stop() {
        if (tasks) {
            tasks->stop();
            tasks.reset();
        }
        instance.reset();
    }

    bool ready() {
        return instance != nullptr;
    }

    Client& client() {
        return *instance;
    }

    void setClient(std::shared_ptr<Client> client) {
        instance = std::move(client);
        ++generation;
    }

    std::uint64_t sessionId() {
        return generation;
    }

    std::uint64_t requestSessionId() {
        return requestSession;
    }

    void post(Work work, AsyncTasks::Failure fail) {
        if (!instance || !tasks || !work) {
            return;
        }
        auto id = generation;
        tasks->run(
                [target = instance, id, work = std::move(work)](std::stop_token stop) -> AsyncTasks::Continuation {
                    RequestScope scope(id);
                    auto next = work(*target, stop);
                    if (!next) {
                        return nullptr;
                    }
                    return [id, next = std::move(next)] {
                        RequestScope scope(id);
                        next();
                    };
                },
                std::move(fail));
    }

    bool hasSession() {
        auto value = instance ? instance->cookies().cookie_value("MUSIC_U") : std::nullopt;
        return value && !value->empty();
    }

    std::string describe(const b_music_base_ncm::Error& error) {
        switch (error.code) {
            case b_music_base_ncm::Errc::NetworkFailure: return "网络连接失败，请检查网络后重试";
            case b_music_base_ncm::Errc::HttpStatusError: return "服务器暂时无法访问，请稍后重试";
            default: return "请求失败，请稍后重试";
        }
    }

    bool switchSession(const std::string& name) {
        auto next = std::make_shared<Client>(b_music_base_ncm::ClientConfig{});
        if (!name.empty()) {
            auto sealed = Store::load(name);
            auto json = sealed ? Store::unprotect(*sealed) : std::nullopt;
            if (!json || !next->cookies().import_session_json(*json) ||
                !next->cookies().cookie_value("MUSIC_U").has_value()) {
                return false;
            }
        }
        setClient(std::move(next));
        return true;
    }

    bool saveSession(const std::string& name) {
        if (!hasSession()) {
            return false;
        }
        if (std::optional<std::string> sealed = Store::protect(instance->cookies().export_session_json())) {
            return Store::save(name, *sealed, false);
        }
        return false;
    }

    void endSession(const std::string& name, bool logout) {
        Store::remove(name);
        if (logout) {
            post(
                    [](Client& client, std::stop_token) -> AsyncTasks::Continuation {
                        (void) client.logout();
                        return nullptr;
                    },
                    nullptr);
        }
        switchSession({});
    }
}
