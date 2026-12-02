#include "handlers.hpp"

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <tuple>
#include <vector>

#include <userver/clients/http/component.hpp>
#include <userver/clients/http/response.hpp>
#include <userver/formats/common/type.hpp>
#include <userver/formats/json/serialize.hpp>
#include <userver/formats/json/value.hpp>
#include <userver/formats/json/value_builder.hpp>
#include <userver/http/content_type.hpp>
#include <userver/server/http/http_status.hpp>
#include <userver/storages/postgres/component.hpp>
#include <userver/utils/async.hpp>

#include "analyzer.hpp"

namespace vyshbuild::analyze {

namespace {

namespace json = userver::formats::json;
using userver::server::http::HttpRequest;
using userver::server::http::HttpStatus;
using userver::storages::postgres::ClusterHostType;

using ReportRow =
    std::tuple<std::string, std::string, std::int64_t, bool, std::string,
               std::int32_t, std::string, std::string, std::int32_t,
               std::int32_t, std::string>;

const std::string kReportColumns = R"SQL(student, assignment_id, submission_id, success, status, version, to_char(analyzed_at AT TIME ZONE 'UTC', 'YYYY-MM-DD"T"HH24:MI:SS"Z"'), checks::text, files_total, cpp_files, main_file)SQL";

const userver::storages::postgres::Query kUpsertReport{
    R"SQL(
INSERT INTO reports (submission_id, student, assignment_id, success, status,
                     checks, files_total, cpp_files, main_file, version, analyzed_at)
VALUES ($1, $2, $3, $4, $5, $6::jsonb, $7, $8, $9, 1, now())
ON CONFLICT (student, assignment_id) DO UPDATE SET
    submission_id = EXCLUDED.submission_id,
    success       = EXCLUDED.success,
    status        = EXCLUDED.status,
    checks        = EXCLUDED.checks,
    files_total   = EXCLUDED.files_total,
    cpp_files     = EXCLUDED.cpp_files,
    main_file     = EXCLUDED.main_file,
    version       = reports.version + 1,
    analyzed_at   = now()
RETURNING )SQL" + kReportColumns};

const userver::storages::postgres::Query kSelectByAssignment{
    "SELECT " + kReportColumns +
    " FROM reports WHERE assignment_id = $1 ORDER BY student"};

const userver::storages::postgres::Query kSelectOne{
    "SELECT " + kReportColumns +
    " FROM reports WHERE student = $1 AND assignment_id = $2"};

std::string ErrorJson(std::string_view code, std::string_view message) {
  json::ValueBuilder b;
  b["error"] = std::string{code};
  b["message"] = std::string{message};
  return json::ToString(b.ExtractValue());
}

std::string Fail(const HttpRequest& request, HttpStatus status,
                 std::string_view code, std::string_view message) {
  request.SetResponseStatus(status);
  request.GetHttpResponse().SetContentType(
      userver::http::content_type::kApplicationJson);
  return ErrorJson(code, message);
}

json::Value ReportToJson(const ReportRow& row) {
  json::ValueBuilder b;
  b["student"] = std::get<0>(row);
  b["assignment_id"] = std::get<1>(row);
  b["submission_id"] = std::get<2>(row);
  b["success"] = std::get<3>(row);
  b["status"] = std::get<4>(row);
  b["version"] = static_cast<int>(std::get<5>(row));
  b["analyzed_at"] = std::get<6>(row);
  b["checks"] = json::FromString(std::get<7>(row));
  b["files_total"] = static_cast<int>(std::get<8>(row));
  b["cpp_files"] = static_cast<int>(std::get<9>(row));
  b["main_file"] = std::get<10>(row);
  return b.ExtractValue();
}

std::string ChecksToJsonString(const AnalysisResult& result) {
  json::ValueBuilder arr(userver::formats::common::Type::kArray);
  for (const auto& check : result.checks) {
    json::ValueBuilder item;
    item["name"] = check.name;
    item["passed"] = check.passed;
    item["message"] = check.message;
    arr.PushBack(std::move(item));
  }
  return json::ToString(arr.ExtractValue());
}

}  // namespace

// ---------------- /health ----------------

std::string HealthHandler::HandleRequest(
    HttpRequest& request, userver::server::request::RequestContext&) const {
  request.GetHttpResponse().SetContentType(
      userver::http::content_type::kApplicationJson);
  return R"({"service":"analyze","status":"ok"})";
}

// ---------------- POST /analyze ----------------

AnalyzeHandler::AnalyzeHandler(
    const userver::components::ComponentConfig& config,
    const userver::components::ComponentContext& context)
    : HttpHandlerBase(config, context),
      pg_cluster_(context.FindComponent<userver::components::Postgres>(
                          "analyze-database")
                      .GetCluster()),
      http_client_(
          context.FindComponent<userver::components::HttpClient>()
              .GetHttpClient()),
      fs_task_processor_(context.GetTaskProcessor("fs-task-processor")) {
  const char* env = std::getenv("STORE_URL");
  store_url_ = env ? env : "http://store:8080";
}

std::string AnalyzeHandler::HandleRequest(
    HttpRequest& request, userver::server::request::RequestContext&) const {
  std::int64_t submission_id = 0;
  std::string student;
  std::string assignment_id;
  try {
    const auto body = json::FromString(request.RequestBody());
    submission_id = body["submission_id"].As<std::int64_t>();
    student = body["student"].As<std::string>();
    assignment_id = body["assignment_id"].As<std::string>();
  } catch (const std::exception&) {
    return Fail(request, HttpStatus::kBadRequest, "invalid_json",
                "Ожидается JSON: submission_id, student, assignment_id");
  }
  if (submission_id <= 0 || student.empty() || assignment_id.empty()) {
    return Fail(request, HttpStatus::kBadRequest, "invalid_fields",
                "submission_id, student и assignment_id обязательны");
  }

  // Синхронный вызов Store.
  std::shared_ptr<userver::clients::http::Response> response;
  try {
    response = http_client_.CreateRequest()
                   .get(store_url_ + "/files/" + std::to_string(submission_id))
                   .timeout(std::chrono::seconds(15))
                   .retry(2)
                   .perform();
  } catch (const std::exception& ex) {
    return Fail(request, HttpStatus::kServiceUnavailable, "store_unavailable",
                std::string{"File Storing Service недоступен: "} + ex.what());
  }
  const int store_code = static_cast<int>(response->status_code());
  if (store_code == 404) {
    return Fail(request, HttpStatus::kNotFound, "submission_not_found",
                "Store не нашёл файл этой сдачи");
  }
  if (store_code != 200) {
    return Fail(request, HttpStatus::kBadGateway, "store_error",
                "Store ответил неожиданным кодом " + std::to_string(store_code));
  }
  const std::string archive = response->body();

  // Анализ архива выполняем на отдельном пуле (CPU/блокирующая работа).
  const AnalysisResult result =
      userver::utils::Async(fs_task_processor_, "analyze_archive",
                            [&archive] { return AnalyzeArchive(archive); })
          .Get();

  const std::string status = result.success ? "SUCCESS" : "FAILED";
  const auto row =
      pg_cluster_
          ->Execute(ClusterHostType::kMaster, kUpsertReport, submission_id,
                    student, assignment_id, result.success, status,
                    ChecksToJsonString(result),
                    static_cast<std::int32_t>(result.files_total),
                    static_cast<std::int32_t>(result.cpp_files),
                    result.main_file)
          .AsSingleRow<ReportRow>(userver::storages::postgres::kRowTag);

  request.SetResponseStatus(std::get<5>(row) > 1 ? HttpStatus::kOk
                                                 : HttpStatus::kCreated);
  request.GetHttpResponse().SetContentType(
      userver::http::content_type::kApplicationJson);
  return json::ToString(ReportToJson(row));
}

// ---------------- GET /assignments/{assignment_id}/reports ----------------

ReportListHandler::ReportListHandler(
    const userver::components::ComponentConfig& config,
    const userver::components::ComponentContext& context)
    : HttpHandlerBase(config, context),
      pg_cluster_(context.FindComponent<userver::components::Postgres>(
                          "analyze-database")
                      .GetCluster()) {}

std::string ReportListHandler::HandleRequest(
    HttpRequest& request, userver::server::request::RequestContext&) const {
  const std::string& assignment_id = request.GetPathArg("assignment_id");
  const auto rows =
      pg_cluster_->Execute(ClusterHostType::kMaster, kSelectByAssignment,
                           assignment_id)
          .AsContainer<std::vector<ReportRow>>(
              userver::storages::postgres::kRowTag);

  json::ValueBuilder reports(userver::formats::common::Type::kArray);
  int passed = 0;
  for (const auto& row : rows) {
    if (std::get<3>(row)) ++passed;
    reports.PushBack(ReportToJson(row));
  }

  json::ValueBuilder out;
  out["assignment_id"] = assignment_id;
  out["total"] = static_cast<int>(rows.size());
  out["passed"] = passed;
  out["failed"] = static_cast<int>(rows.size()) - passed;
  out["reports"] = reports.ExtractValue();

  request.GetHttpResponse().SetContentType(
      userver::http::content_type::kApplicationJson);
  return json::ToString(out.ExtractValue());
}

// ---------------- GET /reports?student=&assignment_id= ----------------

ReportOneHandler::ReportOneHandler(
    const userver::components::ComponentConfig& config,
    const userver::components::ComponentContext& context)
    : HttpHandlerBase(config, context),
      pg_cluster_(context.FindComponent<userver::components::Postgres>(
                          "analyze-database")
                      .GetCluster()) {}

std::string ReportOneHandler::HandleRequest(
    HttpRequest& request, userver::server::request::RequestContext&) const {
  const std::string& student = request.GetArg("student");
  const std::string& assignment_id = request.GetArg("assignment_id");
  if (student.empty() || assignment_id.empty()) {
    return Fail(request, HttpStatus::kBadRequest, "invalid_params",
                "Нужны параметры student и assignment_id");
  }
  const auto res = pg_cluster_->Execute(ClusterHostType::kMaster, kSelectOne,
                                        student, assignment_id);
  if (res.IsEmpty()) {
    return Fail(request, HttpStatus::kNotFound, "report_not_found",
                "Отчёт для этой сдачи не найден");
  }
  const auto row = res.AsSingleRow<ReportRow>(userver::storages::postgres::kRowTag);
  request.GetHttpResponse().SetContentType(
      userver::http::content_type::kApplicationJson);
  return json::ToString(ReportToJson(row));
}

}  // namespace vyshbuild::analyze
