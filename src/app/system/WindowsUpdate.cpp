#include "app/system/WindowsUpdate.h"

#if defined(_WIN32)
#include "app/system/AppInfo.h"
#include "app/system/AsyncTasks.h"
#include "app/system/Notices.h"
#include "app/system/Platform.h"
#include "app/system/ProxyHttp.h"

#include <core/crypto/crypto.hpp>
#include <core/network/http_trace.hpp>
#include <curl/curl.h>
#include <nlohmann/json.hpp>
#include <windows.h>
#include <objbase.h>
#include <shellapi.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <string_view>
#include <vector>

namespace WindowsUpdate {
    namespace {
        namespace fs = std::filesystem;
        namespace crypto = b_music_base_ncm::crypto;
        using Version = std::array<unsigned, 3>;

        constexpr auto LATEST_URL = "https://api.github.com/repos/xjh2009/c-music/releases/latest";
        constexpr auto DOWNLOAD_URL = "https://github.com/xjh2009/c-music/releases/download/";
        constexpr auto ASSET = "b-music-windows-x64.exe";
        constexpr std::size_t MAX_EXE = 64 * 1024 * 1024;
        constexpr std::wstring_view STAGE_PREFIX = L".b-music-update-";
        constexpr auto HELPER = L"updater.exe";
        constexpr auto PAYLOAD = L"download.exe";
        constexpr auto ROLLBACK = L"rollback.exe";

        struct Release {
            std::string tag;
            std::vector<std::uint8_t> digest;
            std::size_t size = 0;
        };

        struct Response {
            std::vector<std::uint8_t> bytes;
            long status = 0;
            bool ok = false;
        };

        struct Download {
            Response response;
            std::size_t limit;
            std::stop_token stop;
        };

        AsyncTasks tasks;
        State current = State::Idle;
        Release available;

        std::optional<Version> parseVersion(std::string_view value) {
            if (value.starts_with('v')) {
                value.remove_prefix(1);
            }
            if (value.empty()) {
                return {};
            }
            Version version{};
            for (std::size_t i = 0; i < version.size(); ++i) {
                if (value.empty()) {
                    return {};
                }
                const char* end = value.data() + value.size();
                auto [next, error] = std::from_chars(value.data(), end, version[i]);
                const bool last = i + 1 == version.size();
                if (error != std::errc{} || (last ? next != end : next == end || *next != '.')) {
                    return {};
                }
                if (!last) {
                    value.remove_prefix(next - value.data() + 1);
                }
            }
            return version;
        }

        std::string updateProxy() {
            return ProxyHttp::enabled() ? Platform::systemProxy() : std::string();
        }

        Response fetch(const std::string& url, std::size_t limit, long timeout, std::stop_token stop,
                       const std::string& proxy) {
            Download download{{}, limit, stop};
            CURL* curl = curl_easy_init();
            if (!curl) {
                return {};
            }
            curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
            curl_easy_setopt(curl, CURLOPT_USERAGENT, "b-music/" B_MUSIC_VERSION);
            curl_easy_setopt(curl, CURLOPT_PROXY, proxy.c_str());
            curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "https");
            curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https");
            curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
            curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
            curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 8L);
            curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeout);
            curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
            curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &download);
            curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION,
                    +[](void* context, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
                        return static_cast<Download*>(context)->stop.stop_requested() ? 1 : 0;
                    });
            curl_easy_setopt(curl, CURLOPT_WRITEDATA, &download);
            curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION,
                    +[](char* bytes, size_t size, size_t count, void* context) -> size_t {
                        auto& sink = *static_cast<Download*>(context);
                        auto& buffer = sink.response.bytes;
                        const size_t length = size * count;
                        if (length > sink.limit - buffer.size() || sink.stop.stop_requested()) {
                            return 0;
                        }
                        try {
                            const auto* begin = reinterpret_cast<const std::uint8_t*>(bytes);
                            buffer.insert(buffer.end(), begin, begin + length);
                        } catch (const std::bad_alloc&) {
                            return 0;
                        }
                        return length;
                    });
            using b_music_base_ncm::http_trace::Request;
            const Request trace(Request::Kind::Download, "GET", url);
            const CURLcode result = curl_easy_perform(curl);
            curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &download.response.status);
            trace.finish(download.response.status, result);
            curl_easy_cleanup(curl);
            download.response.ok = result == CURLE_OK && download.response.status == 200;
            return std::move(download.response);
        }

        Response fetchLatest(std::stop_token stop) {
            constexpr std::size_t MAX_METADATA = 1024 * 1024;
            const std::string proxy = updateProxy();
            auto result = fetch(LATEST_URL, MAX_METADATA, 20, stop, proxy);
            if (!proxy.empty() && !stop.stop_requested() && (result.status == 403 || result.status == 429)) {
                auto direct = fetch(LATEST_URL, MAX_METADATA, 12, stop, {});
                if (direct.ok || direct.status == 404) {
                    return direct;
                }
            }
            return result;
        }

        std::optional<Release> releaseAsset(const nlohmann::json& release, std::string tag) {
            const auto assets = release.find("assets");
            if (assets == release.end() || !assets->is_array()) {
                return {};
            }
            for (const auto& asset : *assets) {
                if (!asset.is_object() || asset.value("name", std::string()) != ASSET ||
                    asset.value("state", std::string()) != "uploaded") {
                    continue;
                }
                auto digest = asset.value("digest", std::string());
                const auto size = asset.value("size", std::int64_t{});
                if (!digest.starts_with("sha256:") || digest.size() != 71 || size <= 0 ||
                    static_cast<std::uint64_t>(size) > MAX_EXE) {
                    return {};
                }
                auto decoded = crypto::hex_decode(std::string_view(digest).substr(7));
                if (decoded && decoded->size() == 32) {
                    return Release{std::move(tag), std::move(*decoded), static_cast<std::size_t>(size)};
                }
            }
            return {};
        }

        fs::path currentExe() {
            std::wstring name(32768, L'\0');
            DWORD size = GetModuleFileNameW(nullptr, name.data(), static_cast<DWORD>(name.size()));
            if (size == 0 || size == name.size()) {
                return {};
            }
            name.resize(size);
            return name;
        }

        bool stageName(std::wstring_view name) {
            if (!name.starts_with(STAGE_PREFIX) || name.size() != STAGE_PREFIX.size() + 38) {
                return false;
            }
            name.remove_prefix(STAGE_PREFIX.size());
            GUID guid;
            return SUCCEEDED(CLSIDFromString(std::wstring(name).c_str(), &guid));
        }

        void cleanStage(const fs::path& stage) {
            const DWORD attributes = GetFileAttributesW(stage.c_str());
            if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
                return;
            }
            DeleteFileW((stage / PAYLOAD).c_str());
            DeleteFileW((stage / ROLLBACK).c_str());
            // The restarted player may reach this before the helper's executable is unlocked.
            for (int attempt = 0; attempt < 20 && !DeleteFileW((stage / HELPER).c_str()); ++attempt) {
                if (GetLastError() == ERROR_FILE_NOT_FOUND) {
                    break;
                }
                Sleep(50);
            }
            RemoveDirectoryW(stage.c_str());
        }

        bool startProcess(const fs::path& exe, const std::wstring& args, HANDLE inherit = nullptr) {
            STARTUPINFOEXW startup{};
            startup.StartupInfo.cb = inherit ? sizeof(startup) : sizeof(STARTUPINFOW);
            PROCESS_INFORMATION process{};
            SIZE_T bytes = 0;
            std::vector<std::byte> attributes;
            if (inherit) {
                InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
                attributes.resize(bytes);
                startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.data());
                if (!InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &bytes)) {
                    return false;
                }
                if (!UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                               &inherit, sizeof(inherit), nullptr, nullptr)) {
                    DeleteProcThreadAttributeList(startup.lpAttributeList);
                    return false;
                }
            }
            std::wstring command = L"\"" + exe.native() + L"\" " + args;
            bool started = CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, inherit != nullptr,
                                          inherit ? EXTENDED_STARTUPINFO_PRESENT : 0, nullptr, nullptr,
                                          &startup.StartupInfo, &process) != FALSE;
            if (inherit) {
                DeleteProcThreadAttributeList(startup.lpAttributeList);
            }
            if (started) {
                CloseHandle(process.hThread);
                CloseHandle(process.hProcess);
            }
            return started;
        }

        fs::path stageUpdate(const std::vector<std::uint8_t>& bytes) {
            const fs::path exe = currentExe();
            GUID guid;
            wchar_t name[39]{};
            if (exe.empty() || FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid, name, 39)) {
                return {};
            }
            fs::path stage = exe.parent_path() / (std::wstring(STAGE_PREFIX) + name);
            if (!CreateDirectoryW(stage.c_str(), nullptr)) {
                return {};
            }
            std::ofstream payload(stage / PAYLOAD, std::ios::binary);
            payload.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            payload.close();
            if (!payload || !CopyFileW(exe.c_str(), (stage / HELPER).c_str(), TRUE)) {
                cleanStage(stage);
                return {};
            }
            return stage;
        }

        bool launchUpdater(const fs::path& stage) {
            HANDLE parent = nullptr;
            if (!DuplicateHandle(GetCurrentProcess(), GetCurrentProcess(), GetCurrentProcess(), &parent,
                                 SYNCHRONIZE, TRUE, 0)) {
                return false;
            }
            const std::wstring args = L"--apply-update " + std::to_wstring(reinterpret_cast<std::uintptr_t>(parent)) +
                                        L" \"" + currentExe().filename().native() + L"\"";
            const bool started = startProcess(stage / HELPER, args, parent);
            CloseHandle(parent);
            return started;
        }

        int applyUpdate(const fs::path& helper, HANDLE parent, const fs::path& filename) {
            const fs::path stage = helper.parent_path();
            if (helper.filename() != HELPER || !stageName(stage.filename().native()) ||
                filename != filename.filename() || filename.native().find(L':') != std::wstring::npos ||
                _wcsicmp(filename.extension().c_str(), L".exe") != 0) {
                return 1;
            }
            const DWORD waited = WaitForSingleObject(parent, 120000);
            CloseHandle(parent);
            if (waited != WAIT_OBJECT_0) {
                MessageBoxW(nullptr, L"播放器未能退出。请重新打开更新页面后重试。", L"B Music 更新", MB_OK | MB_ICONERROR);
                return 1;
            }

            const fs::path target = stage.parent_path() / filename;
            const fs::path payload = stage / PAYLOAD;
            // Keep a lock across replace and restart when multiple copies of the player are open.
            const fs::path lockPath = target.native() + L".update-lock";
            const HANDLE lock = CreateFileW(lockPath.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                                           FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
            const std::wstring cleanup = L"--finish-update " + stage.filename().native();
            if (lock == INVALID_HANDLE_VALUE) {
                MessageBoxW(nullptr, L"无法锁定播放器文件。", L"B Music 更新", MB_OK | MB_ICONERROR);
                return 1;
            }
            const bool replaced = MoveFileExW(payload.c_str(), target.c_str(),
                                               MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
            if (replaced && startProcess(target, cleanup)) {
                CloseHandle(lock);
                return 0;
            }
            const fs::path backup = stage / ROLLBACK;
            const bool restored = !replaced ||
                    (CopyFileW(helper.c_str(), backup.c_str(), TRUE) &&
                     MoveFileExW(backup.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH));
            CloseHandle(lock);
            MessageBoxW(nullptr, restored ? L"更新失败。请关闭其他正在运行的播放器后重试。"
                                         : L"更新失败。旧版程序仍保存在同目录的更新文件夹中。",
                        L"B Music 更新", MB_OK | MB_ICONERROR);
            if (restored) {
                startProcess(target, cleanup);
            }
            return 1;
        }

        AsyncTasks::Continuation failed(std::string error, bool notify) {
            return [error = std::move(error), notify] {
                current = State::Failed;
                if (notify) {
                    Notices::add(Notices::Kind::Failed, error, 6500);
                }
            };
        }
    }

    void check(bool manual) {
        if (current == State::Checking || current == State::Downloading || current == State::Restarting) {
            return;
        }
        current = State::Checking;
        tasks.run([manual](std::stop_token stop) -> AsyncTasks::Continuation {
            auto response = fetchLatest(stop);
            if (response.status == 404) {
                return [manual] {
                    current = State::Latest;
                    if (manual) Notices::add(Notices::Kind::Info, "暂无新版本", 3500);
                };
            }
            if (!response.ok) {
                if (response.status == 403 || response.status == 429) {
                    return failed("GitHub 限制了更新检查频率，请稍后重试", manual);
                }
                return failed("检查更新失败，请稍后重试", manual);
            }
            const auto release = nlohmann::json::parse(response.bytes, nullptr, false);
            const std::string tag = release.is_object() ? release.value("tag_name", std::string()) : std::string();
            const auto remote = parseVersion(tag);
            const auto local = parseVersion(AppInfo::VERSION);
            if (!remote || !local) {
                return failed("无法识别发布版本", manual);
            }
            if (*remote <= *local) {
                return [manual] {
                    current = State::Latest;
                    if (manual) Notices::add(Notices::Kind::Info, "已是最新版本", 3500);
                };
            }
            auto asset = releaseAsset(release, tag);
            if (!asset) {
                return failed("找不到带校验值的 Windows 更新文件", manual);
            }
            return [asset = std::move(*asset)] {
                available = asset;
                current = State::Available;
                Notices::add(Notices::Kind::Info, "发现 " + available.tag + "，可在「设置 → 关于」安装", 6500);
            };
        }, [manual](const std::string&) { return failed("检查更新失败", manual); });
    }

    void install() {
        if (current != State::Available) {
            return;
        }
        current = State::Downloading;
        tasks.run([release = available](std::stop_token stop) -> AsyncTasks::Continuation {
            auto response = fetch(DOWNLOAD_URL + release.tag + "/" + ASSET, release.size, 120, stop, updateProxy());
            if (!response.ok) {
                return failed("更新下载失败，请重试", true);
            }
            const auto digest = crypto::sha256_bytes(response.bytes);
            if (response.bytes.size() != release.size ||
                !std::equal(digest.begin(), digest.end(), release.digest.begin(), release.digest.end()) ||
                response.bytes.size() < 2 || response.bytes[0] != 'M' || response.bytes[1] != 'Z') {
                return failed("更新文件校验失败", true);
            }
            if (stop.stop_requested()) {
                return {};
            }
            return [bytes = std::move(response.bytes)] {
                const fs::path stage = stageUpdate(bytes);
                if (stage.empty() || !launchUpdater(stage)) {
                    if (!stage.empty()) cleanStage(stage);
                    failed("无法写入播放器目录或启动更新，请检查目录权限", true)();
                    return;
                }
                current = State::Restarting;
            };
        }, [](const std::string&) { return failed("更新下载失败", true); });
    }

    void poll() { tasks.poll(); }
    void stop() { tasks.stop(); }
    State state() { return current; }
    const std::string& latestVersion() { return available.tag; }

    std::optional<int> handleStartup() {
        int argc = 0;
        LPWSTR* args = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (!args) {
            return {};
        }
        std::optional<int> exitCode;
        if (argc >= 2 && std::wstring_view(args[1]) == L"--apply-update") {
            exitCode = 1;
            if (argc == 4) {
                wchar_t* end = nullptr;
                const auto handle = std::wcstoull(args[2], &end, 10);
                if (handle > 0 && *end == L'\0') {
                    exitCode = applyUpdate(currentExe(), reinterpret_cast<HANDLE>(handle), args[3]);
                }
            }
        } else if (argc == 3 && std::wstring_view(args[1]) == L"--finish-update" && stageName(args[2])) {
            cleanStage(currentExe().parent_path() / args[2]);
        }
        LocalFree(args);
        return exitCode;
    }
}
#endif
