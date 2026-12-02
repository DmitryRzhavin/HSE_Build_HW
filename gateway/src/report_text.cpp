#include "report_text.hpp"

#include <cstdint>
#include <sstream>

namespace vyshbuild::gateway {

namespace json = userver::formats::json;

namespace {

std::string Pad(std::string s, std::size_t width) {
  if (s.size() < width) s.append(width - s.size(), ' ');
  return s;
}

}  // namespace

std::string RenderAssignmentReport(const json::Value& list,
                                   const std::string& assignment_id,
                                   const std::string& student_filter) {
  const std::string rule(64, '=');
  const std::string thin(64, '-');

  std::ostringstream body;
  int total = 0;
  int passed = 0;

  for (const auto& report : list["reports"]) {
    const std::string student = report["student"].As<std::string>();
    if (!student_filter.empty() && student != student_filter) continue;

    ++total;
    const bool ok = report["success"].As<bool>();
    if (ok) ++passed;

    body << "\n" << (ok ? "[ OK ]  " : "[FAIL]  ") << student << "\n";
    body << "   сдача #" << report["submission_id"].As<std::int64_t>()
         << "  попытка " << report["version"].As<int>() << "  "
         << report["analyzed_at"].As<std::string>() << "\n";

    for (const auto& check : report["checks"]) {
      const bool check_ok = check["passed"].As<bool>();
      body << "   " << (check_ok ? "[+] " : "[-] ")
           << Pad(check["name"].As<std::string>(), 22)
           << check["message"].As<std::string>() << "\n";
    }

    body << "   файлов: " << report["files_total"].As<int>()
         << ", C++: " << report["cpp_files"].As<int>();
    const std::string main_file = report["main_file"].As<std::string>("");
    if (!main_file.empty()) body << ", main: " << main_file;
    body << "\n" << thin << "\n";
  }

  std::ostringstream out;
  out << "$ vyshbuild report --assignment " << assignment_id;
  if (!student_filter.empty()) out << " --student \"" << student_filter << "\"";
  out << "\n" << rule << "\n";
  out << " ВышBuild :: build report :: " << assignment_id << "\n";
  out << rule << "\n";

  if (total == 0) {
    out << "\nОтчётов не найдено.\n";
  } else {
    out << body.str();
  }

  out << "\n" << rule << "\n";
  out << " итого: " << total << "   собралось: " << passed
      << "   не собралось: " << (total - passed) << "\n";
  out << rule << "\n";
  out << "exit code: " << ((total > 0 && passed == total) ? 0 : 1) << "\n";
  return out.str();
}

}  // namespace vyshbuild::gateway
