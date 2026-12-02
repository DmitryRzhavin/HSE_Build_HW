#pragma once

#include <string>
#include <vector>

namespace vyshbuild::analyze {

struct Check {
  std::string name;
  bool passed;
  std::string message;
};

struct AnalysisResult {
  bool success = false;
  std::vector<Check> checks;
  int files_total = 0;
  int cpp_files = 0;
  std::string main_file;
};

// Ищет определение int main(...) { ... } в тексте, игнорируя комментарии и литералы.
bool HasMainFunction(const std::string& source);

// Анализирует zip-архив, лежащий в памяти.
AnalysisResult AnalyzeArchive(const std::string& zip_data);

}  // namespace vyshbuild::analyze
