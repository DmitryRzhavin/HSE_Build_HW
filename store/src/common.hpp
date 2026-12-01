#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include <userver/formats/json/serialize.hpp>
#include <userver/formats/json/value_builder.hpp>

namespace vyshbuild::store {

inline constexpr std::string_view kStorageDir = "/data/files";
inline constexpr std::int64_t kMaxFileSize = 50LL * 1024 * 1024;  // 50 МБ

inline std::string ErrorJson(std::string_view code, std::string_view message) {
  userver::formats::json::ValueBuilder builder;
  builder["error"] = std::string{code};
  builder["message"] = std::string{message};
  return userver::formats::json::ToString(builder.ExtractValue());
}

}  // namespace vyshbuild::store
