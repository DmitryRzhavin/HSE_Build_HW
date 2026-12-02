#include "analyzer.hpp"

#include <zip.h>

#include <algorithm>
#include <cctype>
#include <cstdint>

namespace vyshbuild::analyze {

namespace {

constexpr zip_int64_t kMaxEntries = 5000;
constexpr zip_uint64_t kMaxTotalUncompressed = 300ULL * 1024 * 1024;
constexpr zip_uint64_t kMaxSourceFile = 5ULL * 1024 * 1024;

bool IsIdent(char c) {
  return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
}

bool IsSpace(char c) { return std::isspace(static_cast<unsigned char>(c)); }

std::string Lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return s;
}

std::string Basename(const std::string& path) {
  const auto pos = path.find_last_of('/');
  return pos == std::string::npos ? path : path.substr(pos + 1);
}

bool EndsWith(const std::string& s, const std::string& suffix) {
  return s.size() >= suffix.size() &&
         s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

bool IsCppFile(const std::string& name) {
  const std::string l = Lower(name);
  return EndsWith(l, ".cpp") || EndsWith(l, ".cc") || EndsWith(l, ".cxx");
}

// Имена файлов из zip бывают в cp866/cp1251: делаем безопасную UTF-8 строку.
std::string SanitizeUtf8(const std::string& in) {
  std::string out;
  out.reserve(in.size());
  size_t i = 0;
  const size_t n = in.size();
  while (i < n) {
    const unsigned char c = static_cast<unsigned char>(in[i]);
    size_t len = 0;
    if (c < 0x80) len = 1;
    else if (c >= 0xC2 && c <= 0xDF) len = 2;
    else if (c >= 0xE0 && c <= 0xEF) len = 3;
    else if (c >= 0xF0 && c <= 0xF4) len = 4;
    bool ok = len > 0 && i + len <= n;
    for (size_t k = 1; ok && k < len; ++k) {
      ok = (static_cast<unsigned char>(in[i + k]) & 0xC0) == 0x80;
    }
    if (ok && c >= 0x20) {
      out.append(in, i, len);
      i += len;
    } else {
      out.push_back('?');
      ++i;
    }
  }
  return out;
}

std::string StripCommentsAndLiterals(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  const size_t n = s.size();
  size_t i = 0;
  while (i < n) {
    const char c = s[i];
    if (c == '/' && i + 1 < n && s[i + 1] == '/') {
      while (i < n && s[i] != '\n') ++i;
      out.push_back(' ');
      continue;
    }
    if (c == '/' && i + 1 < n && s[i + 1] == '*') {
      i += 2;
      while (i + 1 < n && !(s[i] == '*' && s[i + 1] == '/')) ++i;
      i = std::min(n, i + 2);
      out.push_back(' ');
      continue;
    }
    if (c == 'R' && i + 1 < n && s[i + 1] == '"' && (i == 0 || !IsIdent(s[i - 1]))) {
      const size_t d = i + 2;
      const size_t p = s.find('(', d);
      if (p != std::string::npos && p - d <= 16) {
        const std::string closing = ")" + s.substr(d, p - d) + "\"";
        const size_t e = s.find(closing, p + 1);
        i = (e == std::string::npos) ? n : e + closing.size();
        out.push_back(' ');
        continue;
      }
    }
    if (c == '\'' && i > 0 && std::isxdigit(static_cast<unsigned char>(s[i - 1]))) {
      out.push_back(c);  // разделитель разрядов 1'000
      ++i;
      continue;
    }
    if (c == '"' || c == '\'') {
      const char quote = c;
      ++i;
      while (i < n && s[i] != quote) {
        if (s[i] == '\\') ++i;
        ++i;
      }
      ++i;
      out.push_back(' ');
      continue;
    }
    out.push_back(c);
    ++i;
  }
  return out;
}

std::string ReadEntry(zip_t* za, zip_int64_t index, zip_uint64_t size) {
  zip_file_t* file = zip_fopen_index(za, static_cast<zip_uint64_t>(index), 0);
  if (!file) return {};
  std::string buffer(size, '\0');
  const zip_int64_t got = zip_fread(file, buffer.data(), size);
  zip_fclose(file);
  if (got < 0) return {};
  buffer.resize(static_cast<size_t>(got));
  return buffer;
}

}  // namespace

bool HasMainFunction(const std::string& source) {
  const std::string s = StripCommentsAndLiterals(source);
  const size_t n = s.size();
  size_t pos = 0;
  while ((pos = s.find("main", pos)) != std::string::npos) {
    const size_t start = pos;
    pos += 4;
    if (start > 0 && IsIdent(s[start - 1])) continue;
    if (pos < n && IsIdent(s[pos])) continue;

    size_t b = start;
    while (b > 0 && IsSpace(s[b - 1])) --b;
    if (b < 3 || s.compare(b - 3, 3, "int") != 0) continue;
    if (b > 3 && IsIdent(s[b - 4])) continue;

    size_t p = pos;
    while (p < n && IsSpace(s[p])) ++p;
    if (p >= n || s[p] != '(') continue;

    int depth = 0;
    size_t q = p;
    for (; q < n; ++q) {
      if (s[q] == '(') {
        ++depth;
      } else if (s[q] == ')') {
        if (--depth == 0) break;
      }
    }
    if (q >= n) continue;
    ++q;
    while (q < n && IsSpace(s[q])) ++q;
    if (q < n && s.compare(q, 8, "noexcept") == 0) {
      q += 8;
      while (q < n && IsSpace(s[q])) ++q;
    }
    if (q < n && s[q] == '{') return true;
  }
  return false;
}

AnalysisResult AnalyzeArchive(const std::string& data) {
  AnalysisResult res;
  auto add = [&res](std::string name, bool ok, std::string message) {
    res.checks.push_back({std::move(name), ok, std::move(message)});
  };
  auto finish = [&res]() {
    res.success = std::all_of(res.checks.begin(), res.checks.end(),
                              [](const Check& c) { return c.passed; });
    return res;
  };

  if (data.empty()) {
    add("archive_readable", false, "Архив пустой (0 байт)");
    add("safe_archive", false, "Не проверялось: архив не открылся");
    add("readme_present", false, "Не проверялось: архив не открылся");
    add("cpp_sources_present", false, "Не проверялось: архив не открылся");
    add("main_function_found", false, "Не проверялось: архив не открылся");
    return finish();
  }

  zip_error_t err;
  zip_error_init(&err);
  zip_source_t* src =
      zip_source_buffer_create(data.data(), data.size(), 0, &err);
  zip_t* za = nullptr;
  if (src) {
    za = zip_open_from_source(src, ZIP_RDONLY, &err);
    if (!za) zip_source_free(src);
  }
  if (!za) {
    add("archive_readable", false,
        std::string{"Архив не удалось открыть: "} + zip_error_strerror(&err));
    zip_error_fini(&err);
    add("safe_archive", false, "Не проверялось: архив не открылся");
    add("readme_present", false, "Не проверялось: архив не открылся");
    add("cpp_sources_present", false, "Не проверялось: архив не открылся");
    add("main_function_found", false, "Не проверялось: архив не открылся");
    return finish();
  }
  zip_error_fini(&err);
  add("archive_readable", true, "Архив успешно открыт");

  const zip_int64_t entries = zip_get_num_entries(za, 0);
  bool safe = true;
  std::string safe_message = "Опасных путей и признаков zip-бомбы нет";
  if (entries > kMaxEntries) {
    safe = false;
    safe_message = "Слишком много файлов в архиве (лимит 5000)";
  }

  bool readme = false;
  std::string readme_path;
  zip_uint64_t total = 0;

  for (zip_int64_t i = 0; safe && i < entries; ++i) {
    zip_stat_t st;
    zip_stat_init(&st);
    if (zip_stat_index(za, static_cast<zip_uint64_t>(i), 0, &st) != 0) continue;
    if (!(st.valid & ZIP_STAT_NAME) || st.name == nullptr) continue;
    const std::string name = st.name;
    if (name.empty() || name.back() == '/') continue;

    ++res.files_total;
    if (st.valid & ZIP_STAT_SIZE) total += st.size;
    if (total > kMaxTotalUncompressed) {
      safe = false;
      safe_message = "Распакованный размер превышает 300 МБ";
      break;
    }
    if (name.front() == '/' || name.find("..") != std::string::npos) {
      safe = false;
      safe_message = "Обнаружен небезопасный путь в архиве";
      break;
    }

    if (!readme && Lower(Basename(name)) == "readme.md") {
      readme = true;
      readme_path = SanitizeUtf8(name);
    }

    if (IsCppFile(name)) {
      ++res.cpp_files;
      if (res.main_file.empty() && (st.valid & ZIP_STAT_SIZE) &&
          st.size > 0 && st.size <= kMaxSourceFile) {
        const std::string code = ReadEntry(za, i, st.size);
        if (HasMainFunction(code)) res.main_file = SanitizeUtf8(name);
      }
    }
  }
  zip_discard(za);

  add("safe_archive", safe, safe_message);
  add("readme_present", readme,
      readme ? "Найден README.md: " + readme_path : "README.md не найден");
  add("cpp_sources_present", res.cpp_files > 0,
      res.cpp_files > 0
          ? "Найдено файлов C++: " + std::to_string(res.cpp_files)
          : "Не найдено файлов .cpp/.cc/.cxx");
  add("main_function_found", !res.main_file.empty(),
      !res.main_file.empty() ? "int main(...) найден в " + res.main_file
                             : "Определение int main(...) { } не найдено");
  return finish();
}

}  // namespace vyshbuild::analyze
