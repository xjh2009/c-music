#include <core/network/http_trace.hpp>

#include <curl/curl.h>

#include <algorithm>
#include <atomic>
#include <memory>
#include <mutex>
#include <string>

namespace b_music_base_ncm::http_trace {

namespace {

std::atomic<Sink> output = nullptr;
std::uint64_t sequence = 0;
std::mutex output_lock;

std::string url_part(CURLU *url, CURLUPart part) {
  char *value = nullptr;
  if (curl_url_get(url, part, &value, 0) != CURLUE_OK) {
    return {};
  }
  std::unique_ptr<char, decltype(&curl_free)> owned(value, curl_free);
  return owned.get();
}

bool safe_path(std::string_view path) {
  if (path != "/api.php" && path != "/time" && !path.starts_with("/api/") &&
      !path.starts_with("/weapi/") && !path.starts_with("/eapi/") &&
      !path.starts_with("/xeapi/")) {
    return false;
  }
  return path.size() <= 200 && std::ranges::all_of(path, [](char c) {
           return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '/' || c == '_' || c == '-' ||
                  c == '.';
         });
}

std::string destination(std::string_view input, Request::Kind kind) {
  std::unique_ptr<CURLU, decltype(&curl_url_cleanup)> url(curl_url(),
                                                          curl_url_cleanup);
  if (!url || curl_url_set(url.get(), CURLUPART_URL, std::string(input).c_str(),
                           0) != CURLUE_OK) {
    return "(invalid URL)";
  }
  auto host = url_part(url.get(), CURLUPART_HOST);
  if (kind == Request::Kind::Api) {
    const auto path = url_part(url.get(), CURLUPART_PATH);
    if (safe_path(path)) {
      host += path;
    }
  }
  return host;
}

std::string_view label(Request::Kind kind) {
  switch (kind) {
  case Request::Kind::Api:
    return "api";
  case Request::Kind::Audio:
    return "audio";
  case Request::Kind::Download:
    return "download";
  }
  return "http";
}

}

void enable(Sink sink) noexcept { output.store(sink); }

Request::Request(Kind kind, std::string_view method, std::string_view url)
    : sink_(output.load()) {
  if (!sink_) {
    return;
  }
  const auto target = destination(url, kind);
  {
    std::lock_guard lock(output_lock);
    id_ = ++sequence;
    std::string line = "[http #" + std::to_string(id_) + "] > ";
    line.append(label(kind)).append(" ").append(method).append(" ");
    line += target + "\n";
    sink_(line);
  }
  start_ = std::chrono::steady_clock::now();
}

void Request::finish(long status, int transport_code) const {
  if (!sink_) {
    return;
  }
  const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now() - start_);
  std::string line = "[http #" + std::to_string(id_) + "] < ";
  line += status > 0 ? "HTTP " + std::to_string(status) : "no HTTP response";
  line += " " + std::to_string(elapsed.count()) + " ms";
  if (transport_code != CURLE_OK) {
    line += " curl=" + std::to_string(transport_code) + " (";
    line += curl_easy_strerror(static_cast<CURLcode>(transport_code));
    line += ")";
  }
  line += "\n";
  std::lock_guard lock(output_lock);
  sink_(line);
}

}
