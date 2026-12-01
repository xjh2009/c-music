#pragma once

#include <chrono>
#include <cstdint>
#include <string_view>

namespace b_music_base_ncm::http_trace {

using Sink = void (*)(std::string_view);

void enable(Sink sink) noexcept;

class Request {
public:
  enum class Kind { Api, Audio, Download };

  Request(Kind kind, std::string_view method, std::string_view url);
  void finish(long status, int transport_code) const;

private:
  Sink sink_ = nullptr;
  std::uint64_t id_ = 0;
  std::chrono::steady_clock::time_point start_{};
};

}
