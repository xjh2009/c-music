#include "app/player/HttpStream.h"
#include "app/system/Paths.h"

#include <core/network/http_trace.hpp>
#include <curl/curl.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstring>

namespace {
    constexpr std::int64_t CHUNK = 256 * 1024;
    constexpr std::int64_t AHEAD = 4 * 1024 * 1024;
    constexpr std::int64_t PRELOAD_LIMIT = 1024 * 1024;
    constexpr int RETRIES = 4;

    std::filesystem::path streamDirectory() {
        return Paths::cacheDirectory() / "stream";
    }

    std::FILE* openFile(const std::filesystem::path& path) {
#if defined(_WIN32)
        return _wfopen(path.c_str(), L"w+b");
#else
        return std::fopen(path.c_str(), "w+b");
#endif
    }

    bool seekFile(std::FILE* file, std::int64_t offset) {
#if defined(_WIN32)
        return _fseeki64(file, offset, SEEK_SET) == 0;
#else
        return fseeko(file, (off_t) offset, SEEK_SET) == 0;
#endif
    }

    bool startsWith(const char* data, size_t length, const char* prefix) {
        size_t count = std::strlen(prefix);
        if (length < count) {
            return false;
        }
        for (size_t i = 0; i < count; i++) {
            char c = data[i];
            if (c >= 'A' && c <= 'Z') {
                c = (char) (c - 'A' + 'a');
            }
            if (c != prefix[i]) {
                return false;
            }
        }
        return true;
    }

    std::int64_t parseNumber(const char* text, const char* end) {
        std::int64_t value = 0;
        auto parsed = std::from_chars(text, end, value);
        return parsed.ec == std::errc{} ? value : -1;
    }
}

struct HttpStream::Transfer {
    HttpStream* self = nullptr;
    std::int64_t start = 0;
    std::int64_t offset = 0;
    long status = 0;
};

HttpStream::HttpStream(std::string url, std::int64_t expected, std::string referer, bool preloading)
    : url(std::move(url)),
      referer(std::move(referer)),
      preloading(preloading) {
    static const bool initialized = curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK;
    (void) initialized;
    std::error_code error;
    std::filesystem::create_directories(streamDirectory(), error);
    static std::atomic<unsigned> counter{0};
    auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    path = streamDirectory() / ("s" + std::to_string(stamp) + "_" + std::to_string(counter++) + ".part");
    file = openFile(path);
    if (file == nullptr) {
        failure = true;
        return;
    }
    if (expected > 0) {
        resize(expected);
    }
    worker = std::thread([this] { run(); });
}

HttpStream::~HttpStream() {
    abort();
    if (worker.joinable()) {
        worker.join();
    }
    if (file != nullptr) {
        std::fclose(file);
    }
    std::error_code error;
    std::filesystem::remove(path, error);
}

void HttpStream::purge() {
    std::error_code error;
    std::filesystem::remove_all(streamDirectory(), error);
}

void HttpStream::abort() {
    {
        std::lock_guard<std::mutex> guard(lock);
        stopping = true;
    }
    changed.notify_all();
}

void HttpStream::finishPreload() {
    {
        std::lock_guard guard(lock);
        preloading = false;
    }
    changed.notify_all();
}

void HttpStream::resize(std::int64_t length) {
    if (length == total) {
        return;
    }
    total = length;
    filled.assign((size_t) ((length + CHUNK - 1) / CHUNK), 0);
}

std::int64_t HttpStream::chunkLength(size_t chunk) const {
    return std::min<std::int64_t>(CHUNK, total - (std::int64_t) chunk * CHUNK);
}

std::int64_t HttpStream::nextMissing(std::int64_t from) const {
    if (total < 0) {
        return 0;
    }
    size_t count = filled.size();
    size_t first = (size_t) std::clamp<std::int64_t>(from / CHUNK, 0, (std::int64_t) count);
    for (size_t pass = 0; pass < 2; pass++) {
        size_t begin = pass == 0 ? first : 0;
        size_t end = pass == 0 ? count : first;
        for (size_t chunk = begin; chunk < end; chunk++) {
            if (filled[chunk] < chunkLength(chunk)) {
                return (std::int64_t) chunk * CHUNK + filled[chunk];
            }
        }
    }
    return -1;
}

bool HttpStream::available(std::int64_t offset) const {
    if (total < 0 || offset >= total) {
        return false;
    }
    size_t chunk = (size_t) (offset / CHUNK);
    return filled[chunk] > offset - (std::int64_t) chunk * CHUNK;
}

bool HttpStream::farAway() const {
    if (cursor < 0 || total < 0 || position >= total || available(position)) {
        return false;
    }
    std::int64_t chunkStart = cursor / CHUNK * CHUNK;
    return position < chunkStart || position > cursor + AHEAD;
}

void HttpStream::mark(std::int64_t offset, std::int64_t length) {
    std::int64_t end = offset + length;
    for (std::int64_t at = offset; at < end;) {
        size_t chunk = (size_t) (at / CHUNK);
        if (chunk >= filled.size()) {
            break;
        }
        std::int64_t chunkStart = (std::int64_t) chunk * CHUNK;
        std::int64_t chunkEnd = std::min(end, chunkStart + chunkLength(chunk));
        if (filled[chunk] == at - chunkStart) {
            filled[chunk] = chunkEnd - chunkStart;
        }
        at = chunkStart + CHUNK;
    }
}

size_t HttpStream::onHeader(char* data, size_t size, size_t count, void* user) {
    Transfer* transfer = (Transfer*) user;
    size_t length = size * count;
    const char* end = data + length;
    if (length > 5 && std::strncmp(data, "HTTP/", 5) == 0) {
        const char* space = (const char*) std::memchr(data, ' ', length);
        if (space != nullptr) {
            transfer->status = (long) parseNumber(space + 1, end);
            if (transfer->status == 200) {
                transfer->offset = 0;
            } else if (transfer->status == 206) {
                transfer->offset = transfer->start;
            }
        }
        return length;
    }
    HttpStream* self = transfer->self;
    if (transfer->status == 206 && startsWith(data, length, "content-range:")) {
        const char* slash = (const char*) std::memchr(data, '/', length);
        if (slash != nullptr) {
            std::int64_t whole = parseNumber(slash + 1, end);
            if (whole > 0) {
                std::lock_guard<std::mutex> guard(self->lock);
                self->resize(whole);
            }
        }
    } else if (startsWith(data, length, "content-length:") && transfer->status == 200) {
        const char* value = data + 15;
        while (value < end && *value == ' ') {
            value++;
        }
        std::int64_t whole = parseNumber(value, end);
        if (whole > 0) {
            std::lock_guard<std::mutex> guard(self->lock);
            self->resize(whole);
        }
    }
    return length;
}

size_t HttpStream::onWrite(char* data, size_t size, size_t count, void* user) {
    Transfer* transfer = (Transfer*) user;
    HttpStream* self = transfer->self;
    size_t length = size * count;
    if (transfer->status >= 400) {
        return 0;
    }
    if (transfer->status != 200 && transfer->status != 206) {
        return length;
    }
    std::unique_lock<std::mutex> guard(self->lock);
    if (self->stopping || self->restart || self->total < 0) {
        return 0;
    }
    std::int64_t room = self->total - transfer->offset;
    if (self->preloading) {
        room = std::min(room, PRELOAD_LIMIT - self->preloadBytes);
    }
    size_t usable = (size_t) std::clamp<std::int64_t>(room, 0, (std::int64_t) length);
    if (usable > 0) {
        if (!seekFile(self->file, transfer->offset) || std::fwrite(data, 1, usable, self->file) != usable) {
            return 0;
        }
        self->mark(transfer->offset, (std::int64_t) usable);
        transfer->offset += (std::int64_t) usable;
        self->cursor = transfer->offset;
        if (self->preloading) {
            self->preloadBytes += (std::int64_t) usable;
        }
    }
    if ((self->preloading && self->preloadBytes >= PRELOAD_LIMIT && usable < length) ||
        (transfer->status == 206 && self->farAway())) {
        self->restart = true;
        guard.unlock();
        self->changed.notify_all();
        return 0;
    }
    guard.unlock();
    self->changed.notify_all();
    return length;
}

int HttpStream::onProgress(void* user, long long, long long, long long, long long) {
    Transfer* transfer = (Transfer*) user;
    HttpStream* self = transfer->self;
    if (self->stopping || self->restart) {
        return 1;
    }
    std::lock_guard<std::mutex> guard(self->lock);
    if (transfer->status == 206 && self->farAway()) {
        self->restart = true;
        return 1;
    }
    return 0;
}

bool HttpStream::transfer(std::int64_t start, std::int64_t limit, long& status) {
    CURL* curl = curl_easy_init();
    if (curl == nullptr) {
        return false;
    }
    Transfer state;
    state.self = this;
    state.start = start;
    state.offset = start;
    std::string range = std::to_string(start) + "-";
    if (limit > 0) {
        range += std::to_string(start + limit - 1);
    }
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_RANGE, range.c_str());
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_SUPPRESS_CONNECT_HEADERS, 1L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 512L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 20L);
    if (!referer.empty()) {
        curl_easy_setopt(curl, CURLOPT_REFERER, referer.c_str());
        curl_easy_setopt(curl, CURLOPT_USERAGENT, "Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) "
                                                 "AppleWebKit/605.1.15 (KHTML, like Gecko) Version/17.0 Safari/605.1.15");
    } else {
        curl_easy_setopt(curl, CURLOPT_USERAGENT, "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36");
    }
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, &HttpStream::onHeader);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, &state);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, &HttpStream::onWrite);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &state);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, &HttpStream::onProgress);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &state);
    using b_music_base_ncm::http_trace::Request;
    const Request trace(Request::Kind::Audio, "GET", url);
    CURLcode code = curl_easy_perform(curl);
    long response = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &response);
    curl_easy_cleanup(curl);
    status = response != 0 ? response : state.status;
    trace.finish(status, code);
    return code == CURLE_OK && (status == 200 || status == 206) && state.offset > start;
}

void HttpStream::run() {
    int failures = 0;
    while (true) {
        std::int64_t start = 0;
        std::int64_t limit = 0;
        {
            std::unique_lock<std::mutex> guard(lock);
            changed.wait(guard, [this] { return stopping || !preloading || preloadBytes < PRELOAD_LIMIT; });
            if (stopping) {
                return;
            }
            start = nextMissing(position);
            if (start < 0) {
                changed.notify_all();
                changed.wait(guard, [this] { return stopping || nextMissing(position) >= 0; });
                continue;
            }
            restart = false;
            cursor = start;
            limit = preloading ? PRELOAD_LIMIT - preloadBytes : 0;
        }
        long status = 0;
        bool ok = transfer(start, limit, status);
        std::unique_lock<std::mutex> guard(lock);
        cursor = -1;
        if (stopping) {
            return;
        }
        if (restart || ok) {
            failures = 0;
            continue;
        }
        if (status == 403 || status == 404 || status == 410 || ++failures > RETRIES) {
            failure = true;
            guard.unlock();
            changed.notify_all();
            return;
        }
        changed.wait_for(guard, std::chrono::milliseconds(400 * failures), [this] { return stopping.load(); });
    }
}

int HttpStream::read(std::uint8_t* buffer, int size) {
    std::unique_lock<std::mutex> guard(lock);
    while (true) {
        if (stopping) {
            return -1;
        }
        if (total >= 0 && position >= total) {
            return 0;
        }
        if (available(position)) {
            size_t chunk = (size_t) (position / CHUNK);
            std::int64_t ready = filled[chunk] - (position - (std::int64_t) chunk * CHUNK);
            int wanted = (int) std::min<std::int64_t>(size, ready);
            if (!seekFile(file, position)) {
                return -1;
            }
            size_t got = std::fread(buffer, 1, (size_t) wanted, file);
            position += (std::int64_t) got;
            return (int) got;
        }
        if (failure) {
            return -1;
        }
        changed.notify_all();
        changed.wait_for(guard, std::chrono::milliseconds(100));
    }
}

std::int64_t HttpStream::seek(std::int64_t offset, int whence) {
    std::int64_t length = size();
    std::lock_guard<std::mutex> guard(lock);
    std::int64_t target = whence == SEEK_CUR ? position + offset : whence == SEEK_END ? length + offset : offset;
    if (target < 0 || (length >= 0 && target > length)) {
        return -1;
    }
    position = target;
    changed.notify_all();
    return position;
}

std::int64_t HttpStream::size() {
    std::unique_lock<std::mutex> guard(lock);
    changed.wait_for(guard, std::chrono::seconds(15), [this] { return stopping || failure || total >= 0; });
    return total;
}

float HttpStream::buffered() {
    std::lock_guard<std::mutex> guard(lock);
    if (total <= 0) {
        return 0.0f;
    }
    std::int64_t end = position;
    while (end < total) {
        size_t chunk = (size_t) (end / CHUNK);
        std::int64_t chunkStart = (std::int64_t) chunk * CHUNK;
        if (filled[chunk] <= end - chunkStart) {
            break;
        }
        end = chunkStart + filled[chunk];
        if (filled[chunk] < chunkLength(chunk)) {
            break;
        }
    }
    return (float) ((double) end / (double) total);
}

bool HttpStream::failed() {
    std::lock_guard<std::mutex> guard(lock);
    return failure;
}
