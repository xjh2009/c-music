FetchContent_Declare(wasm3
  URL https://codeload.github.com/wasm3/wasm3/tar.gz/refs/tags/v0.5.0
  URL_HASH SHA256=b778dd72ee2251f4fe9e2666ee3fe1c26f06f517c3ffce572416db067546536c
  SOURCE_SUBDIR source
  EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(wasm3)
set_target_properties(m3 PROPERTIES C_STANDARD 11)

set(BMS_FINGERPRINT_MODULE "${CMAKE_CURRENT_BINARY_DIR}/_deps/netease-afp.wasm.js")
set(BMS_FINGERPRINT_HASH "4926a6d69527a1afbc7f7d120b9c21947e677d80c484c8b65572fa7d4ce3b99f")
set(BMS_FINGERPRINT_CURRENT "")
if (EXISTS "${BMS_FINGERPRINT_MODULE}")
  file(SHA256 "${BMS_FINGERPRINT_MODULE}" BMS_FINGERPRINT_CURRENT)
endif ()
if (NOT BMS_FINGERPRINT_CURRENT STREQUAL BMS_FINGERPRINT_HASH)
  file(DOWNLOAD
    "https://raw.githubusercontent.com/neteasecloudmusicapienhanced/api-enhanced/4fe71a49031e6c7d5a28f360c8f2c4d09c052d64/public/audio_match_demo/afp.wasm.js"
    "${BMS_FINGERPRINT_MODULE}"
    EXPECTED_HASH "SHA256=${BMS_FINGERPRINT_HASH}"
    TLS_VERIFY ON TIMEOUT 45 INACTIVITY_TIMEOUT 15)
endif ()

set(BMS_FINGERPRINT_SOURCE "${CMAKE_CURRENT_BINARY_DIR}/generated/EmbeddedFingerprint.cpp")
embed_files(OUTPUT "${BMS_FINGERPRINT_SOURCE}" HEADER app/music/EmbeddedFingerprint.h NAMESPACE EmbeddedFingerprint FILES
    module "${BMS_FINGERPRINT_MODULE}")
