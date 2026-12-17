#include "app/music/AudioFingerprint.h"
#include "app/music/EmbeddedFingerprint.h"

#include <core/crypto/crypto.hpp>

#include <m3_env.h>

#include <cstring>
#include <memory>
#include <string_view>

namespace AudioFingerprint {
    namespace {
        namespace crypto = b_music_base_ncm::crypto;
        constexpr std::uint32_t MAX_FINGERPRINT_SIZE = 8192;

        struct Bindings {
            std::uint32_t invoker = 0;
            std::uint32_t extract = 0;
        };

        std::span<std::uint8_t> memory(IM3Runtime runtime, std::uint32_t address, std::uint32_t size) {
            std::uint32_t total = 0;
            auto* data = m3_GetMemory(runtime, &total, 0);
            if (!data || address == 0 || address > total || size > total - address) {
                return {};
            }
            return {data + address, size};
        }

        const void* registerFunction(IM3Runtime runtime, IM3ImportContext, std::uint64_t* args, void*) {
            const auto name = memory(runtime, static_cast<std::uint32_t>(args[0]), sizeof("ExtractQueryFP"));
            if (name.size() == sizeof("ExtractQueryFP") &&
                std::memcmp(name.data(), "ExtractQueryFP", name.size()) == 0) {
                auto& bindings = *static_cast<Bindings*>(m3_GetUserData(runtime));
                bindings.invoker = static_cast<std::uint32_t>(args[4]);
                bindings.extract = static_cast<std::uint32_t>(args[5]);
            }
            return m3Err_none;
        }

        const void* copyMemory(IM3Runtime runtime, IM3ImportContext, std::uint64_t* args, void*) {
            const auto address = static_cast<std::uint32_t>(args[1]);
            const auto size = static_cast<std::uint32_t>(args[3]);
            args[0] = address;
            if (size == 0) {
                return m3Err_none;
            }
            const auto out = memory(runtime, address, size);
            const auto in = memory(runtime, static_cast<std::uint32_t>(args[2]), size);
            if (out.empty() || in.empty()) {
                return m3Err_trapOutOfBoundsMemoryAccess;
            }
            std::memmove(out.data(), in.data(), size);
            return m3Err_none;
        }

        const void* ignoreRegistration(IM3Runtime, IM3ImportContext, std::uint64_t*, void*) {
            return m3Err_none;
        }

        const void* zeroResult(IM3Runtime, IM3ImportContext, std::uint64_t* args, void*) {
            args[0] = 0;
            return m3Err_none;
        }

        const void* unsupportedImport(IM3Runtime, IM3ImportContext, std::uint64_t*, void*) {
            return "Unsupported fingerprint runtime import";
        }

        bool linkImports(IM3Module module) {
            for (const char name : std::string_view("abcdefghijklmnopqrstuvwxyzA")) {
                const char symbol[] = {name, '\0'};
                M3RawCall handler = unsupportedImport;
                if (name == 'l') {
                    handler = registerFunction;
                } else if (name == 'r') {
                    handler = copyMemory;
                } else if (name == 'u' || name == 'v') {
                    handler = zeroResult;
                } else if (std::string_view("abcejknpwxyzA").find(name) != std::string_view::npos) {
                    handler = ignoreRegistration;
                }
                if (m3_LinkRawFunction(module, "a", symbol, nullptr, handler)) {
                    return false;
                }
            }
            return true;
        }

        auto moduleBytes() {
            // The pinned upstream demo stores the module as a base64 JavaScript string.
            std::string_view source(reinterpret_cast<const char*>(EmbeddedFingerprint::module),
                                    EmbeddedFingerprint::moduleSize);
            const auto start = source.find("\"AGFzbQ");
            if (start == std::string_view::npos) {
                return crypto::base64_decode(std::string_view{});
            }
            source.remove_prefix(start + 1);
            return crypto::base64_decode(source.substr(0, source.find('"')));
        }
    }

    std::string encode(std::span<const float> samples) {
        static_assert(sizeof(float) == 4);
        if (samples.empty() || samples.size() > SAMPLE_RATE * 10) {
            return {};
        }
        static const auto wasm = moduleBytes();
        if (!wasm || wasm->empty()) {
            return {};
        }
        Bindings bindings;
        std::unique_ptr<M3Environment, decltype(&m3_FreeEnvironment)> environment(m3_NewEnvironment(), m3_FreeEnvironment);
        if (!environment) {
            return {};
        }
        std::unique_ptr<M3Runtime, decltype(&m3_FreeRuntime)> runtime(
                m3_NewRuntime(environment.get(), 128 * 1024, &bindings), m3_FreeRuntime);
        IM3Module module = nullptr;
        if (!runtime || m3_ParseModule(environment.get(), &module, wasm->data(), static_cast<std::uint32_t>(wasm->size()))) {
            return {};
        }
        if (m3_LoadModule(runtime.get(), module)) {
            m3_FreeModule(module);
            return {};
        }
        IM3Function init = nullptr;
        IM3Function allocate = nullptr;
        if (!linkImports(module) || m3_FindFunction(&init, runtime.get(), "C") || m3_CallV(init) ||
            m3_FindFunction(&allocate, runtime.get(), "E") || bindings.invoker == 0 ||
            bindings.invoker >= module->table0Size) {
            return {};
        }
        const auto length = static_cast<std::uint32_t>(samples.size_bytes());
        std::uint32_t input = 0;
        if (m3_CallV(allocate, length + 5) || m3_GetResultsV(allocate, &input)) {
            return {};
        }
        auto inputBuffer = memory(runtime.get(), input, length + 5);
        if (inputBuffer.empty()) {
            return {};
        }
        // The Embind std::string argument is a byte count followed by IEEE float samples and a terminator.
        std::memcpy(inputBuffer.data(), &length, sizeof(length));
        std::memcpy(inputBuffer.data() + sizeof(length), samples.data(), length);
        inputBuffer.back() = 0;

        auto invoke = module->table0[bindings.invoker];
        std::uint32_t result = 0;
        if (!invoke || (!invoke->compiled && CompileFunction(invoke)) ||
            m3_CallV(invoke, bindings.extract, input) || m3_GetResultsV(invoke, &result)) {
            return {};
        }
        // The pinned module uses the wasm32 libc++ vector<char> ABI with begin, end and capacity pointers.
        std::uint32_t vector[3]{};
        const auto descriptor = memory(runtime.get(), result, sizeof(vector));
        if (descriptor.empty()) {
            return {};
        }
        std::memcpy(vector, descriptor.data(), sizeof(vector));
        if (vector[1] <= vector[0] || vector[1] > vector[2] || vector[1] - vector[0] > MAX_FINGERPRINT_SIZE) {
            return {};
        }
        const auto fingerprint = memory(runtime.get(), vector[0], vector[1] - vector[0]);
        return crypto::base64_encode(fingerprint);
    }
}
