#pragma once

#include <string>
#include <string_view>

#include <userver/clients/http/client.hpp>
#include <userver/components/component_config.hpp>
#include <userver/components/component_context.hpp>
#include <userver/engine/task/task_processor_fwd.hpp>
#include <userver/server/handlers/http_handler_base.hpp>
#include <userver/storages/postgres/cluster.hpp>

namespace vyshbuild::analyze {

class HealthHandler final : public userver::server::handlers::HttpHandlerBase {
 public:
  static constexpr std::string_view kName = "handler-health";
  using HttpHandlerBase::HttpHandlerBase;
  std::string HandleRequest(
      userver::server::http::HttpRequest& request,
      userver::server::request::RequestContext&) const override;
};

class AnalyzeHandler final : public userver::server::handlers::HttpHandlerBase {
 public:
  static constexpr std::string_view kName = "handler-analyze";
  AnalyzeHandler(const userver::components::ComponentConfig& config,
                 const userver::components::ComponentContext& context);
  std::string HandleRequest(
      userver::server::http::HttpRequest& request,
      userver::server::request::RequestContext&) const override;

 private:
  userver::storages::postgres::ClusterPtr pg_cluster_;
  userver::clients::http::Client& http_client_;
  userver::engine::TaskProcessor& fs_task_processor_;
  std::string store_url_;
};

class ReportListHandler final
    : public userver::server::handlers::HttpHandlerBase {
 public:
  static constexpr std::string_view kName = "handler-report-list";
  ReportListHandler(const userver::components::ComponentConfig& config,
                    const userver::components::ComponentContext& context);
  std::string HandleRequest(
      userver::server::http::HttpRequest& request,
      userver::server::request::RequestContext&) const override;

 private:
  userver::storages::postgres::ClusterPtr pg_cluster_;
};

class ReportOneHandler final
    : public userver::server::handlers::HttpHandlerBase {
 public:
  static constexpr std::string_view kName = "handler-report-one";
  ReportOneHandler(const userver::components::ComponentConfig& config,
                   const userver::components::ComponentContext& context);
  std::string HandleRequest(
      userver::server::http::HttpRequest& request,
      userver::server::request::RequestContext&) const override;

 private:
  userver::storages::postgres::ClusterPtr pg_cluster_;
};

}  // namespace vyshbuild::analyze
