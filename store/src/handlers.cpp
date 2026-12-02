#include "handlers.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <tuple>

#include <userver/crypto/hash.hpp>
#include <userver/formats/json/serialize.hpp>
#include <userver/formats/json/value_builder.hpp>
#include <userver/http/content_type.hpp>
#include <userver/server/http/http_status.hpp>
#include <userver/storages/postgres/component.hpp>
#include <userver/utils/async.hpp>

#include "common.hpp"

namespace vyshbuild::store {

namespace {

using userver::server::http::HttpRequest;
using userver::server::http::HttpStatus;
using userver::storages::postgres::ClusterHostType;

const userver::storages::postgres::Query kSelectHashForUpdate{
    "SELECT content_sha256 FROM submissions "
    "WHERE student = $1 AND assignment_id = $2 FOR UPDATE"};

const userver::storages::postgres::Query kUpsertSubmission{R"(
INSERT INTO submissions (student, assignment_id, original_filename, size_bytes, content_sha256, version, submitted_at)
VALUES ($1, $2, $3, $4, $5, 1, now())
ON CONFLICT (student, assignment_id) DO UPDATE SET
    original_filename = EXCLUDED.original_filename,
    size_bytes        = EXCLUDED.size_bytes,
    content_sha256    = EXCLUDED.content_sha256,
    version           = submissions.version + 1,
    submitted_at      = now()
RETURNING id, version,
          to_char(submitted_at AT TIME ZONE 'UTC', 'YYYY-MM-DD"T"HH24:MI:SS"Z"')
)"};

const userver::storages::postgres::Query kSelectSubmission{
    "SELECT size_bytes FROM submissions WHERE id = $1"};

std::string FilePath(std::int64_t id) {
  return std::string{kStorageDir} + "/" + std::to_string(id) + ".zip";
}

std::string Fail(const HttpRequest& request, HttpStatus status,
                 std::string_view code, std::string_view message) {
  request.SetResponseStatus(status);
  request.GetHttpResponse().SetContentType(
      userver::http::content_type::kApplicationJson);
  return ErrorJson(code, message);
}

bool HasZipExtension(std::string name) {
  std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return name.size() > 4 && name.compare(name.size() - 4, 4, ".zip") == 0;
}

bool LooksLikeZip(const std::string& data) {
  return data.size() >= 4 && data[0] == 'P' && data[1] == 'K' &&
         (data[2] == 3 || data[2] == 5);
}

void WriteFileAtomically(const std::string& path, const std::string& data) {
  namespace fs = std::filesystem;
  fs::create_directories(fs::path(path).parent_path());
  const std::string tmp = path + ".tmp";
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    if (!out) throw std::runtime_error("cannot open " + tmp);
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
    out.flush();
    if (!out) throw std::runtime_error("write failed for " + tmp);
  }
  fs::rename(tmp, path);
}

std::string ReadFile(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) throw std::runtime_error("cannot open " + path);
  return std::string(std::istreambuf_iterator<char>(in),
                     std::istreambuf_iterator<char>());
}

}  // namespace

// ---------------- /health ----------------

std::string HealthHandler::HandleRequest(
    HttpRequest& request, userver::server::request::RequestContext&) const {
  request.GetHttpResponse().SetContentType(
      userver::http::content_type::kApplicationJson);
  return R"({"service":"store","status":"ok"})";
}

// ---------------- PUT /files ----------------

FilePutHandler::FilePutHandler(
    const userver::components::ComponentConfig& config,
    const userver::components::ComponentContext& context)
    : HttpHandlerBase(config, context),
      pg_cluster_(context.FindComponent<userver::components::Postgres>(
                          "store-database")
                      .GetCluster()),
      fs_task_processor_(context.GetTaskProcessor("fs-task-processor")) {}

std::string FilePutHandler::HandleRequest(
    HttpRequest& request, userver::server::request::RequestContext&) const {
  const std::string& student = request.GetArg("student");
  const std::string& assignment_id = request.GetArg("assignment_id");
  const std::string& filename = request.GetArg("filename");
  const std::string& body = request.RequestBody();
  const auto size = static_cast<std::int64_t>(body.size());

  if (student.empty() || student.size() > 100)
    return Fail(request, HttpStatus::kBadRequest, "invalid_student",
                "Параметр student обязателен (до 100 символов)");
  if (assignment_id.empty() || assignment_id.size() > 50)
    return Fail(request, HttpStatus::kBadRequest, "invalid_assignment",
                "Параметр assignment_id обязателен (до 50 символов)");
  if (!HasZipExtension(filename))
    return Fail(request, HttpStatus::kBadRequest, "invalid_extension",
                "Принимаются только архивы с расширением .zip");
  if (size == 0)
    return Fail(request, HttpStatus::kBadRequest, "empty_file",
                "Файл пустой (0 байт)");
  if (size > kMaxFileSize)
    return Fail(request, static_cast<HttpStatus>(413), "file_too_large",
                "Размер файла превышает 50 МБ");
  if (!LooksLikeZip(body))
    return Fail(request, HttpStatus::kBadRequest, "not_a_zip",
                "Содержимое файла не похоже на zip-архив");

  const std::string content_sha256 = userver::crypto::hash::Sha256(body);

  auto transaction = pg_cluster_->Begin(
      "vb_put_submission", ClusterHostType::kMaster, {});

  // Запрет повторной отправки того же файла подряд.
  const auto existing =
      transaction.Execute(kSelectHashForUpdate, student, assignment_id);
  if (!existing.IsEmpty() &&
      existing.AsSingleRow<std::string>() == content_sha256) {
    transaction.Rollback();
    return Fail(request, static_cast<HttpStatus>(409), "duplicate_submission",
                "Такая же работа уже сдана: файл совпадает с предыдущей "
                "отправкой. Измените работу и отправьте снова.");
  }

  const auto row =
      transaction
          .Execute(kUpsertSubmission, student, assignment_id, filename, size,
                   content_sha256)
          .AsSingleRow<std::tuple<std::int64_t, std::int32_t, std::string>>(
              userver::storages::postgres::kRowTag);
  const std::int64_t id = std::get<0>(row);
  const std::int32_t version = std::get<1>(row);
  const std::string submitted_at = std::get<2>(row);

  try {
    const std::string path = FilePath(id);
    userver::utils::Async(fs_task_processor_, "store_write_file",
                          [&path, &body] { WriteFileAtomically(path, body); })
        .Get();
  } catch (const std::exception& ex) {
    transaction.Rollback();
    return Fail(request, HttpStatus::kInternalServerError, "storage_error",
                std::string{"Не удалось сохранить файл: "} + ex.what());
  }
  transaction.Commit();

  userver::formats::json::ValueBuilder result;
  result["submission_id"] = id;
  result["student"] = student;
  result["assignment_id"] = assignment_id;
  result["filename"] = filename;
  result["size_bytes"] = size;
  result["version"] = static_cast<int>(version);
  result["submitted_at"] = submitted_at;
  result["replaced"] = version > 1;

  request.SetResponseStatus(version > 1 ? HttpStatus::kOk
                                        : HttpStatus::kCreated);
  request.GetHttpResponse().SetContentType(
      userver::http::content_type::kApplicationJson);
  return userver::formats::json::ToString(result.ExtractValue());
}

// ---------------- GET /files/{id} ----------------

FileGetHandler::FileGetHandler(
    const userver::components::ComponentConfig& config,
    const userver::components::ComponentContext& context)
    : HttpHandlerBase(config, context),
      pg_cluster_(context.FindComponent<userver::components::Postgres>(
                          "store-database")
                      .GetCluster()),
      fs_task_processor_(context.GetTaskProcessor("fs-task-processor")) {}

std::string FileGetHandler::HandleRequest(
    HttpRequest& request, userver::server::request::RequestContext&) const {
  const std::string& id_str = request.GetPathArg("id");
  std::int64_t id = 0;
  const auto [ptr, ec] =
      std::from_chars(id_str.data(), id_str.data() + id_str.size(), id);
  if (ec != std::errc{} || ptr != id_str.data() + id_str.size() || id <= 0)
    return Fail(request, HttpStatus::kBadRequest, "invalid_id",
                "id должен быть положительным числом");

  const auto res = pg_cluster_->Execute(ClusterHostType::kMaster,
                                        kSelectSubmission, id);
  if (res.IsEmpty())
    return Fail(request, HttpStatus::kNotFound, "not_found",
                "Сдача с таким id не найдена");

  std::string content;
  try {
    const std::string path = FilePath(id);
    content = userver::utils::Async(fs_task_processor_, "store_read_file",
                                    [&path] { return ReadFile(path); })
                  .Get();
  } catch (const std::exception&) {
    return Fail(request, HttpStatus::kNotFound, "file_missing",
                "Запись есть, но файл в хранилище не найден");
  }

  auto& response = request.GetHttpResponse();
  response.SetContentType(userver::http::ContentType{"application/zip"});
  response.SetHeader(std::string_view{"Content-Disposition"},
                     "attachment; filename=\"submission-" +
                         std::to_string(id) + ".zip\"");
  return content;
}

}  // namespace vyshbuild::store
