#include <gtest/gtest.h>
#include <unistd.h>
#include <zip.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "analyzer.hpp"

using vyshbuild::analyze::AnalysisResult;
using vyshbuild::analyze::AnalyzeArchive;
using vyshbuild::analyze::Check;
using vyshbuild::analyze::HasMainFunction;

namespace {

using Files = std::vector<std::pair<std::string, std::string>>;

std::string MakeZip(const Files& files) {
  static int counter = 0;
  const auto path = std::filesystem::temp_directory_path() /
                    ("vb_test_" + std::to_string(::getpid()) + "_" +
                     std::to_string(counter++) + ".zip");
  int error = 0;
  zip_t* archive =
      zip_open(path.string().c_str(), ZIP_CREATE | ZIP_TRUNCATE, &error);
  if (!archive) throw std::runtime_error("zip_open failed");

  for (const auto& entry : files) {
    zip_source_t* source = zip_source_buffer(
        archive, entry.second.data(), entry.second.size(), 0);
    if (!source) throw std::runtime_error("zip_source_buffer failed");
    if (zip_file_add(archive, entry.first.c_str(), source, ZIP_FL_OVERWRITE) <
        0) {
      zip_source_free(source);
      throw std::runtime_error("zip_file_add failed");
    }
  }
  if (zip_close(archive) != 0) throw std::runtime_error("zip_close failed");

  std::ifstream in(path, std::ios::binary);
  std::string data((std::istreambuf_iterator<char>(in)),
                   std::istreambuf_iterator<char>());
  std::filesystem::remove(path);
  return data;
}

const Check* FindCheck(const AnalysisResult& result, const std::string& name) {
  for (const auto& check : result.checks) {
    if (check.name == name) return &check;
  }
  return nullptr;
}

bool Passed(const AnalysisResult& result, const std::string& name) {
  const Check* check = FindCheck(result, name);
  return check != nullptr && check->passed;
}

constexpr const char* kGoodMain = "#include <iostream>\nint main() { return 0; }\n";

}  // namespace

// ---------- HasMainFunction ----------

TEST(HasMainFunction, SimpleMain) {
  EXPECT_TRUE(HasMainFunction("int main() { return 0; }"));
}

TEST(HasMainFunction, MainWithArgumentsAndBraceOnNextLine) {
  EXPECT_TRUE(HasMainFunction("int main(int argc, char** argv)\n{\n  return 0;\n}\n"));
}

TEST(HasMainFunction, UnusualSpacing) {
  EXPECT_TRUE(HasMainFunction("int   main  (  )   {}"));
}

TEST(HasMainFunction, VoidParameterAndNoexcept) {
  EXPECT_TRUE(HasMainFunction("int main(void) noexcept { }"));
}

TEST(HasMainFunction, FunctionPointerParameter) {
  EXPECT_TRUE(HasMainFunction("int main(int argc, char* argv[], int (*cb)(int)) { }"));
}

TEST(HasMainFunction, MainAfterOtherFunctions) {
  EXPECT_TRUE(HasMainFunction(
      "#include <iostream>\nint helper() { return 1; }\nint main() { return helper(); }\n"));
}

TEST(HasMainFunction, LineCommentIsIgnored) {
  EXPECT_FALSE(HasMainFunction("// int main() { }\nint helper() { return 1; }\n"));
}

TEST(HasMainFunction, BlockCommentIsIgnored) {
  EXPECT_FALSE(HasMainFunction("/* int main() { } */\nint helper() { return 1; }\n"));
}

TEST(HasMainFunction, StringLiteralIsIgnored) {
  EXPECT_FALSE(HasMainFunction(R"SRC(const char* s = "int main() { }";)SRC"));
}

TEST(HasMainFunction, RawStringLiteralIsIgnored) {
  EXPECT_FALSE(HasMainFunction(R"SRC(const char* s = R"(int main() { })";)SRC"));
}

TEST(HasMainFunction, DeclarationWithoutBodyIsNotEnough) {
  EXPECT_FALSE(HasMainFunction("int main();"));
}

TEST(HasMainFunction, ReturnTypeMustBeInt) {
  EXPECT_FALSE(HasMainFunction("void main() { }"));
}

TEST(HasMainFunction, LongerIdentifiersAreNotMain) {
  EXPECT_FALSE(HasMainFunction("int main_loop() { }"));
  EXPECT_FALSE(HasMainFunction("int mainx() { }"));
  EXPECT_FALSE(HasMainFunction("int domain() { }"));
}

TEST(HasMainFunction, EmptySource) {
  EXPECT_FALSE(HasMainFunction(""));
}

// ---------- AnalyzeArchive ----------

TEST(AnalyzeArchive, ValidArchivePassesAllChecks) {
  const auto result = AnalyzeArchive(MakeZip({{"main.cpp", kGoodMain}, {"README.md", ""}}));
  EXPECT_TRUE(result.success);
  EXPECT_EQ(result.checks.size(), 5U);
  for (const auto& check : result.checks) {
    EXPECT_TRUE(check.passed) << check.name << ": " << check.message;
  }
  EXPECT_EQ(result.main_file, "main.cpp");
  EXPECT_EQ(result.cpp_files, 1);
  EXPECT_EQ(result.files_total, 2);
}

TEST(AnalyzeArchive, ReadmeAndSourcesInSubfolders) {
  const auto result = AnalyzeArchive(MakeZip(
      {{"project/src/app.cc", kGoodMain}, {"project/docs/readme.MD", ""}}));
  EXPECT_TRUE(result.success);
  EXPECT_EQ(result.main_file, "project/src/app.cc");
}

TEST(AnalyzeArchive, UppercaseCppExtensionIsAccepted) {
  const auto result = AnalyzeArchive(MakeZip({{"MAIN.CPP", kGoodMain}, {"README.md", ""}}));
  EXPECT_TRUE(Passed(result, "cpp_sources_present"));
  EXPECT_TRUE(result.success);
}

TEST(AnalyzeArchive, MissingReadmeFailsOnlyReadmeCheck) {
  const auto result = AnalyzeArchive(MakeZip({{"main.cpp", kGoodMain}}));
  EXPECT_FALSE(result.success);
  EXPECT_FALSE(Passed(result, "readme_present"));
  EXPECT_TRUE(Passed(result, "cpp_sources_present"));
  EXPECT_TRUE(Passed(result, "main_function_found"));
}

TEST(AnalyzeArchive, MainOnlyInCommentFailsMainCheck) {
  const auto result = AnalyzeArchive(
      MakeZip({{"main.cpp", "// int main() { }\nint x;\n"}, {"README.md", ""}}));
  EXPECT_FALSE(result.success);
  EXPECT_TRUE(Passed(result, "cpp_sources_present"));
  EXPECT_FALSE(Passed(result, "main_function_found"));
  EXPECT_TRUE(result.main_file.empty());
}

TEST(AnalyzeArchive, NoCppFiles) {
  const auto result = AnalyzeArchive(MakeZip({{"README.md", ""}, {"notes.txt", "hi"}}));
  EXPECT_FALSE(result.success);
  EXPECT_FALSE(Passed(result, "cpp_sources_present"));
  EXPECT_FALSE(Passed(result, "main_function_found"));
  EXPECT_EQ(result.cpp_files, 0);
}

TEST(AnalyzeArchive, MainInSecondSourceFile) {
  const auto result = AnalyzeArchive(MakeZip({{"a.cpp", "int f() { return 1; }\n"},
                                              {"b.cpp", "int main() { }\n"},
                                              {"README.md", ""}}));
  EXPECT_TRUE(result.success);
  EXPECT_EQ(result.main_file, "b.cpp");
  EXPECT_EQ(result.cpp_files, 2);
}

TEST(AnalyzeArchive, PathTraversalIsRejected) {
  const auto result = AnalyzeArchive(
      MakeZip({{"../evil.cpp", kGoodMain}, {"README.md", ""}}));
  EXPECT_FALSE(result.success);
  EXPECT_FALSE(Passed(result, "safe_archive"));
}

TEST(AnalyzeArchive, OversizedSourceFileIsNotScanned) {
  const std::string big = std::string(6 * 1024 * 1024, ' ') + "int main() { }\n";
  const auto result = AnalyzeArchive(MakeZip({{"big.cpp", big}, {"README.md", ""}}));
  EXPECT_TRUE(Passed(result, "cpp_sources_present"));
  EXPECT_FALSE(Passed(result, "main_function_found"));
  EXPECT_FALSE(result.success);
}

TEST(AnalyzeArchive, GarbageIsNotAnArchive) {
  const auto result = AnalyzeArchive("this is not a zip archive");
  EXPECT_FALSE(result.success);
  EXPECT_FALSE(Passed(result, "archive_readable"));
  EXPECT_EQ(result.checks.size(), 5U);
}

TEST(AnalyzeArchive, EmptyInputIsNotAnArchive) {
  const auto result = AnalyzeArchive("");
  EXPECT_FALSE(result.success);
  EXPECT_FALSE(Passed(result, "archive_readable"));
}
