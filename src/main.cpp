#include "ui/imgui/screens/shell/ImGuiApp.h"

#include <core/network/http_trace.hpp>

#include <string_view>

#if defined(__ANDROID__)
#include <SDL3/SDL_main.h>
#endif

#if defined(_WIN32)
#include "app/system/WindowsUpdate.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <csignal>
#include <cstdio>
#endif

namespace {

#if defined(_WIN32)
    HANDLE debugOutput = nullptr;

    bool usableOutput(HANDLE handle) {
        if (handle == nullptr || handle == INVALID_HANDLE_VALUE) {
            return false;
        }
        DWORD type = GetFileType(handle);
        DWORD mode = 0;
        return type == FILE_TYPE_DISK || type == FILE_TYPE_PIPE || GetConsoleMode(handle, &mode);
    }

    void writeDebug(std::string_view line) {
        DWORD written = 0;
        WriteFile(debugOutput, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
    }

    bool openDebugOutput() {
        debugOutput = GetStdHandle(STD_ERROR_HANDLE);
        if (usableOutput(debugOutput)) {
            return true;
        }
        debugOutput = GetStdHandle(STD_OUTPUT_HANDLE);
        if (usableOutput(debugOutput)) {
            return true;
        }
        if (!AttachConsole(ATTACH_PARENT_PROCESS) && GetLastError() != ERROR_ACCESS_DENIED && !AllocConsole()) {
            return false;
        }
        debugOutput = CreateFileW(L"CONOUT$", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                  OPEN_EXISTING, 0, nullptr);
        return debugOutput != INVALID_HANDLE_VALUE;
    }
#else
    void writeDebug(std::string_view line) {
        std::fwrite(line.data(), 1, line.size(), stderr);
        std::fflush(stderr);
    }

    bool openDebugOutput() {
        return true;
    }
#endif

    void enableDebug() {
        if (openDebugOutput()) {
            b_music_base_ncm::http_trace::enable(writeDebug);
            writeDebug("[b-music] HTTP debug enabled\n");
        }
    }
}

int main(int argc, char** argv) {
#if defined(_WIN32)
    if (const auto exitCode = WindowsUpdate::handleStartup()) {
        return *exitCode;
    }
#else
    std::signal(SIGPIPE, SIG_IGN);
#endif
    for (int i = 1; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--debug") {
            enableDebug();
            break;
        }
    }
    return ImGuiApp::run();
}
