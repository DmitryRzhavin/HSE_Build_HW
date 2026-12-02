#include <userver/clients/dns/component.hpp>
#include <userver/clients/http/component.hpp>
#include <userver/clients/http/component_core.hpp>
#include <userver/clients/http/middlewares/pipeline_component.hpp>
#include <userver/components/minimal_server_component_list.hpp>
#include <userver/testsuite/testsuite_support.hpp>
#include <userver/utils/daemon_run.hpp>

#include "handlers.hpp"

int main(int argc, char* argv[]) {
  const auto component_list =
      userver::components::MinimalServerComponentList()
          .Append<vyshbuild::gateway::IndexHandler>()
          .Append<vyshbuild::gateway::DocsHandler>()
          .Append<vyshbuild::gateway::OpenApiHandler>()
          .Append<vyshbuild::gateway::HealthHandler>()
          .Append<vyshbuild::gateway::SubmitHandler>()
          .Append<vyshbuild::gateway::ReportsJsonHandler>()
          .Append<vyshbuild::gateway::ReportsTextHandler>()
          .Append<userver::components::HttpClient>()
          .Append<userver::components::HttpClientCore>()
          .Append<userver::clients::http::MiddlewarePipelineComponent>()
          .Append<userver::components::TestsuiteSupport>()
          .Append<userver::clients::dns::Component>();
  return userver::utils::DaemonMain(argc, argv, component_list);
}
