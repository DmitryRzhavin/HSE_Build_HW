#include <string>
#include <string_view>

#include <userver/components/minimal_server_component_list.hpp>
#include <userver/http/content_type.hpp>
#include <userver/server/handlers/http_handler_base.hpp>
#include <userver/utils/daemon_run.hpp>

namespace vyshbuild::store {

class HealthHandler final : public userver::server::handlers::HttpHandlerBase {
 public:
  static constexpr std::string_view kName = "handler-health";

  using HttpHandlerBase::HttpHandlerBase;

  std::string HandleRequest(
      userver::server::http::HttpRequest& request,
      userver::server::request::RequestContext&) const override {
    request.GetHttpResponse().SetContentType(
        userver::http::content_type::kApplicationJson);
    return R"({"service":"store","status":"ok"})";
  }
};

}  // namespace vyshbuild::store

int main(int argc, char* argv[]) {
  const auto component_list =
      userver::components::MinimalServerComponentList()
          .Append<vyshbuild::store::HealthHandler>();
  return userver::utils::DaemonMain(argc, argv, component_list);
}
