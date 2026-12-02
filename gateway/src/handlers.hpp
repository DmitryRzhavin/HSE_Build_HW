#pragma once

#include <string>
#include <string_view>

#include <userver/clients/http/client.hpp>
#include <userver/components/component_config.hpp>
#include <userver/components/component_context.hpp>
#include <userver/server/handlers/http_handler_base.hpp>

namespace vyshbuild::gateway {

// Результат синхронного вызова нижестоящего сервиса.
struct Upstream {
  bool reachable = false;  // удалось ли вообще получить ответ
  int status = 0;
  std::string body;
  std::string error;       // текст исключения, если сервис недоступен
};

class GatewayHandlerBase : public userver::server::handlers::HttpHandlerBase {
 public:
  GatewayHandlerBase(const userver::components::ComponentConfig& config,
                     const userver::components::ComponentContext& context);

 protected:
  Upstream Get(const std::string& url) const;
  Upstream Put(const std::string& url, const std::string& body) const;
  Upstream Post(const std::string& url, const std::string& body) const;

  const std::string& store_url() const { return store_url_; }
  const std::string& analyze_url() const { return analyze_url_; }

 private:
  userver::clients::http::Client& http_client_;
  std::string store_url_;
  std::string analyze_url_;
};

class IndexHandler final : public userver::server::handlers::HttpHandlerBase {
 public:
  static constexpr std::string_view kName = "handler-index";
  IndexHandler(const userver::components::ComponentConfig& config,
               const userver::components::ComponentContext& context);
  std::string HandleRequest(
      userver::server::http::HttpRequest& request,
      userver::server::request::RequestContext&) const override;

 private:
  std::string html_;
};

class DocsHandler final : public userver::server::handlers::HttpHandlerBase {
 public:
  static constexpr std::string_view kName = "handler-docs";
  DocsHandler(const userver::components::ComponentConfig& config,
              const userver::components::ComponentContext& context);
  std::string HandleRequest(
      userver::server::http::HttpRequest& request,
      userver::server::request::RequestContext&) const override;

 private:
  std::string html_;
};

class OpenApiHandler final : public userver::server::handlers::HttpHandlerBase {
 public:
  static constexpr std::string_view kName = "handler-openapi";
  OpenApiHandler(const userver::components::ComponentConfig& config,
                 const userver::components::ComponentContext& context);
  std::string HandleRequest(
      userver::server::http::HttpRequest& request,
      userver::server::request::RequestContext&) const override;

 private:
  std::string yaml_;
};

class HealthHandler final : public GatewayHandlerBase {
 public:
  static constexpr std::string_view kName = "handler-health";
  using GatewayHandlerBase::GatewayHandlerBase;
  std::string HandleRequest(
      userver::server::http::HttpRequest& request,
      userver::server::request::RequestContext&) const override;
};

class SubmitHandler final : public GatewayHandlerBase {
 public:
  static constexpr std::string_view kName = "handler-submit";
  using GatewayHandlerBase::GatewayHandlerBase;
  std::string HandleRequest(
      userver::server::http::HttpRequest& request,
      userver::server::request::RequestContext&) const override;
};

class ReportsJsonHandler final : public GatewayHandlerBase {
 public:
  static constexpr std::string_view kName = "handler-reports-json";
  using GatewayHandlerBase::GatewayHandlerBase;
  std::string HandleRequest(
      userver::server::http::HttpRequest& request,
      userver::server::request::RequestContext&) const override;
};

class ReportsTextHandler final : public GatewayHandlerBase {
 public:
  static constexpr std::string_view kName = "handler-reports-text";
  using GatewayHandlerBase::GatewayHandlerBase;
  std::string HandleRequest(
      userver::server::http::HttpRequest& request,
      userver::server::request::RequestContext&) const override;
};

}  // namespace vyshbuild::gateway
