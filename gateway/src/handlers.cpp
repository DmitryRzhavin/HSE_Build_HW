#include "handlers.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <memory>
#include <stdexcept>

#include <userver/clients/http/component.hpp>
#include <userver/clients/http/response.hpp>
#include <userver/formats/json/serialize.hpp>
#include <userver/formats/json/value.hpp>
#include <userver/formats/json/value_builder.hpp>
#include <userver/http/content_type.hpp>
#include <userver/server/http/http_status.hpp>

#include "report_text.hpp"

namespace vyshbuild::gateway {

namespace {

namespace json = userver::formats::json;
using userver::server::http::HttpRequest;
using userver::server::http::HttpStatus;

constexpr std::int64_t kMaxFileSize = 50LL * 1024 * 1024;

std::string EnvOr(const char* name, const char* fallback) {
  const char* value = std::getenv(name);
  return (value && *value) ? value : fallback;
}

HttpStatus Status(int code) { return static_cast<HttpStatus>(code); }

std::string PercentEncode(std::string_view in) {
  static constexpr char kHex[] = "0123456789ABCDEF";
  std::string out;
  for (const char ch : in) {
    const auto c = static_cast<unsigned char>(ch);
    if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
      out.push_back(ch);
    } else {
      out.push_back('%');
      out.push_back(kHex[c >> 4]);
      out.push_back(kHex[c & 15]);
    }
  }
  return out;
}

bool HasZipExtension(std::string name) {
  std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return name.size() > 4 && name.compare(name.size() - 4, 4, ".zip") == 0;
}

std::string Reply(const HttpRequest& request, HttpStatus status,
                  const json::Value& value) {
  request.SetResponseStatus(status);
  request.GetHttpResponse().SetContentType(
      userver::http::content_type::kApplicationJson);
  return json::ToString(value);
}

std::string Fail(const HttpRequest& request, HttpStatus status,
                 std::string_view code, std::string_view message) {
  json::ValueBuilder b;
  b["error"] = std::string{code};
  b["message"] = std::string{message};
  return Reply(request, status, b.ExtractValue());
}

std::string PassThroughJson(const HttpRequest& request, const Upstream& up) {
  request.SetResponseStatus(Status(up.status));
  request.GetHttpResponse().SetContentType(
      userver::http::content_type::kApplicationJson);
  return up.body;
}

std::string PlainText(const HttpRequest& request, HttpStatus status,
                      const std::string& text) {
  request.SetResponseStatus(status);
  request.GetHttpResponse().SetContentType(
      userver::http::ContentType{"text/plain; charset=utf-8"});
  return text;
}

Upstream FromResponse(
    const std::shared_ptr<userver::clients::http::Response>& response) {
  Upstream up;
  up.reachable = true;
  up.status = static_cast<int>(response->status_code());
  up.body = response->body();
  return up;
}

Upstream Unreachable(const std::exception& ex) {
  Upstream up;
  up.error = ex.what();
  return up;
}

std::string ReadStaticFile(const std::string& name) {
  const std::string path = EnvOr("STATIC_DIR", "/app/static") + "/" + name;
  std::ifstream in(path, std::ios::binary);
  if (!in) throw std::runtime_error("cannot open " + path);
  return std::string(std::istreambuf_iterator<char>(in),
                     std::istreambuf_iterator<char>());
}

}  // namespace

// ---------------- GatewayHandlerBase ----------------

GatewayHandlerBase::GatewayHandlerBase(
    const userver::components::ComponentConfig& config,
    const userver::components::ComponentContext& context)
    : HttpHandlerBase(config, context),
      http_client_(
          context.FindComponent<userver::components::HttpClient>()
              .GetHttpClient()),
      store_url_(EnvOr("STORE_URL", "http://store:8080")),
      analyze_url_(EnvOr("ANALYZE_URL", "http://analyze:8080")) {}

Upstream GatewayHandlerBase::Get(const std::string& url) const {
  try {
    return FromResponse(http_client_.CreateRequest()
                            .get(url)
                            .timeout(std::chrono::seconds(10))
                            .perform());
  } catch (const std::exception& ex) {
    return Unreachable(ex);
  }
}

Upstream GatewayHandlerBase::Put(const std::string& url,
                                 const std::string& body) const {
  try {
    return FromResponse(http_client_.CreateRequest()
                            .put(url, body)
                            .timeout(std::chrono::seconds(60))
                            .perform());
  } catch (const std::exception& ex) {
    return Unreachable(ex);
  }
}

Upstream GatewayHandlerBase::Post(const std::string& url,
                                  const std::string& body) const {
  try {
    return FromResponse(http_client_.CreateRequest()
                            .post(url, body)
                            .timeout(std::chrono::seconds(60))
                            .perform());
  } catch (const std::exception& ex) {
    return Unreachable(ex);
  }
}

// ---------------- GET / ----------------

IndexHandler::IndexHandler(const userver::components::ComponentConfig& config,
                           const userver::components::ComponentContext& context)
    : HttpHandlerBase(config, context) {
  const std::string path = EnvOr("STATIC_DIR", "/app/static") + "/index.html";
  std::ifstream in(path, std::ios::binary);
  if (!in) throw std::runtime_error("cannot open " + path);
  html_.assign(std::istreambuf_iterator<char>(in),
               std::istreambuf_iterator<char>());
}

std::string IndexHandler::HandleRequest(
    HttpRequest& request, userver::server::request::RequestContext&) const {
  request.GetHttpResponse().SetContentType(
      userver::http::ContentType{"text/html; charset=utf-8"});
  return html_;
}

// ---------------- GET /docs, GET /openapi.yaml ----------------

DocsHandler::DocsHandler(const userver::components::ComponentConfig& config,
                         const userver::components::ComponentContext& context)
    : HttpHandlerBase(config, context), html_(ReadStaticFile("docs.html")) {}

std::string DocsHandler::HandleRequest(
    HttpRequest& request, userver::server::request::RequestContext&) const {
  request.GetHttpResponse().SetContentType(
      userver::http::ContentType{"text/html; charset=utf-8"});
  return html_;
}

OpenApiHandler::OpenApiHandler(
    const userver::components::ComponentConfig& config,
    const userver::components::ComponentContext& context)
    : HttpHandlerBase(config, context),
      yaml_(ReadStaticFile("openapi.yaml")) {}

std::string OpenApiHandler::HandleRequest(
    HttpRequest& request, userver::server::request::RequestContext&) const {
  request.GetHttpResponse().SetContentType(
      userver::http::ContentType{"application/yaml; charset=utf-8"});
  return yaml_;
}

// ---------------- GET /health ----------------

std::string HealthHandler::HandleRequest(
    HttpRequest& request, userver::server::request::RequestContext&) const {
  const Upstream store = Get(store_url() + "/health");
  const Upstream analyze = Get(analyze_url() + "/health");
  const bool store_up = store.reachable && store.status == 200;
  const bool analyze_up = analyze.reachable && analyze.status == 200;

  json::ValueBuilder b;
  b["gateway"] = "ok";
  b["store"] = store_up ? "up" : "down";
  b["analyze"] = analyze_up ? "up" : "down";
  b["status"] = (store_up && analyze_up) ? "ok" : "degraded";
  return Reply(request, HttpStatus::kOk, b.ExtractValue());
}

// ---------------- POST /submissions ----------------

std::string SubmitHandler::HandleRequest(
    HttpRequest& request, userver::server::request::RequestContext&) const {
  const std::string& student = request.GetArg("student");
  const std::string& assignment_id = request.GetArg("assignment_id");
  const std::string& filename = request.GetArg("filename");
  const std::string& body = request.RequestBody();
  const auto size = static_cast<std::int64_t>(body.size());

  if (student.empty() || student.size() > 100)
    return Fail(request, HttpStatus::kBadRequest, "invalid_student",
                "Укажите, кто сдаёт работу (до 100 символов)");
  if (assignment_id.empty() || assignment_id.size() > 50)
    return Fail(request, HttpStatus::kBadRequest, "invalid_assignment",
                "Укажите задание (до 50 символов)");
  if (!HasZipExtension(filename))
    return Fail(request, HttpStatus::kBadRequest, "invalid_extension",
                "Принимаются только архивы с расширением .zip");
  if (size == 0)
    return Fail(request, HttpStatus::kBadRequest, "empty_file",
                "Размер файла не подходит: файл пустой (0 КБ)");
  if (size > kMaxFileSize)
    return Fail(request, Status(413), "file_too_large",
                "Размер файла не подходит: максимум 50 МБ");

  // Шаг 0. Быстрая проверка Analyze: если он недоступен, ничего не сохраняем.
  const Upstream analyze_alive = Get(analyze_url() + "/health");
  if (!analyze_alive.reachable || analyze_alive.status != 200) {
    return Fail(request, HttpStatus::kServiceUnavailable, "analyze_unavailable",
                "Сервис анализа недоступен. Работа не отправлена, "
                "попробуйте позже.");
  }

  // Шаг 1. Store: сохранить файл и учесть сдачу.
  const std::string store_endpoint =
      store_url() + "/files?student=" + PercentEncode(student) +
      "&assignment_id=" + PercentEncode(assignment_id) +
      "&filename=" + PercentEncode(filename);
  const Upstream stored = Put(store_endpoint, body);

  if (!stored.reachable)
    return Fail(request, HttpStatus::kServiceUnavailable, "store_unavailable",
                "Сервис хранения файлов недоступен. Работа не сохранена, "
                "попробуйте отправить позже.");
  if (stored.status != 200 && stored.status != 201) {
    if (stored.status >= 400 && stored.status < 500)
      return PassThroughJson(request, stored);
    return Fail(request, HttpStatus::kBadGateway, "store_error",
                "Сервис хранения вернул ошибку " +
                    std::to_string(stored.status));
  }

  json::Value submission;
  std::int64_t submission_id = 0;
  try {
    submission = json::FromString(stored.body);
    submission_id = submission["submission_id"].As<std::int64_t>();
  } catch (const std::exception&) {
    return Fail(request, HttpStatus::kBadGateway, "store_bad_response",
                "Сервис хранения вернул непонятный ответ");
  }

  // Шаг 2. Analyze: проверить архив и сохранить отчёт.
  json::ValueBuilder payload;
  payload["submission_id"] = submission_id;
  payload["student"] = student;
  payload["assignment_id"] = assignment_id;
  const Upstream analyzed =
      Post(analyze_url() + "/analyze", json::ToString(payload.ExtractValue()));

  if (!analyzed.reachable) {
    json::ValueBuilder b;
    b["error"] = "analyze_unavailable";
    b["message"] =
        "Файл сохранён, но сервис анализа недоступен. Отправьте работу "
        "повторно чуть позже — предыдущая версия будет заменена.";
    b["submission"] = submission;
    return Reply(request, HttpStatus::kServiceUnavailable, b.ExtractValue());
  }
  if (analyzed.status != 200 && analyzed.status != 201) {
    json::ValueBuilder b;
    b["error"] = "analyze_error";
    b["message"] = "Сервис анализа вернул ошибку " +
                   std::to_string(analyzed.status) +
                   ". Файл сохранён, повторите отправку позже.";
    b["submission"] = submission;
    return Reply(request, HttpStatus::kBadGateway, b.ExtractValue());
  }

  json::ValueBuilder result;
  try {
    result["submission"] = submission;
    result["report"] = json::FromString(analyzed.body);
  } catch (const std::exception&) {
    return Fail(request, HttpStatus::kBadGateway, "analyze_bad_response",
                "Сервис анализа вернул непонятный ответ");
  }
  return Reply(request, Status(stored.status), result.ExtractValue());
}

// ---------------- GET /assignments/{id}/reports ----------------

std::string ReportsJsonHandler::HandleRequest(
    HttpRequest& request, userver::server::request::RequestContext&) const {
  const std::string& assignment_id = request.GetPathArg("assignment_id");
  const Upstream up = Get(analyze_url() + "/assignments/" +
                          PercentEncode(assignment_id) + "/reports");
  if (!up.reachable)
    return Fail(request, HttpStatus::kServiceUnavailable, "analyze_unavailable",
                "Сервис анализа недоступен. Отчёты временно не могут быть показаны.");
  if (up.status != 200)
    return Fail(request, HttpStatus::kBadGateway, "analyze_error",
                "Сервис анализа вернул ошибку " + std::to_string(up.status));
  return PassThroughJson(request, up);
}

// ---------------- GET /assignments/{id}/reports/text ----------------

std::string ReportsTextHandler::HandleRequest(
    HttpRequest& request, userver::server::request::RequestContext&) const {
  const std::string& assignment_id = request.GetPathArg("assignment_id");
  const std::string& student = request.GetArg("student");

  const Upstream up = Get(analyze_url() + "/assignments/" +
                          PercentEncode(assignment_id) + "/reports");
  if (!up.reachable)
    return PlainText(request, HttpStatus::kServiceUnavailable,
                     "$ vyshbuild report --assignment " + assignment_id +
                         "\n[ERROR] Сервис анализа недоступен. "
                         "Попробуйте позже.\nexit code: 2\n");
  if (up.status != 200)
    return PlainText(request, HttpStatus::kBadGateway,
                     "$ vyshbuild report --assignment " + assignment_id +
                         "\n[ERROR] Сервис анализа вернул ошибку " +
                         std::to_string(up.status) + "\nexit code: 2\n");

  try {
    const json::Value list = json::FromString(up.body);
    return PlainText(request, HttpStatus::kOk,
                     RenderAssignmentReport(list, assignment_id, student));
  } catch (const std::exception&) {
    return PlainText(request, HttpStatus::kBadGateway,
                     "[ERROR] Не удалось разобрать ответ сервиса анализа\n"
                     "exit code: 2\n");
  }
}

}  // namespace vyshbuild::gateway
