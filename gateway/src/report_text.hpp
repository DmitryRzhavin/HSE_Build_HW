#pragma once

#include <string>

#include <userver/formats/json/value.hpp>

namespace vyshbuild::gateway {

// Формирует отчёт в стиле терминала по JSON-ответу Analyze
// (GET /assignments/{id}/reports). Если student_filter непустой,
// показываются только отчёты этого студента.
std::string RenderAssignmentReport(const userver::formats::json::Value& list,
                                   const std::string& assignment_id,
                                   const std::string& student_filter);

}  // namespace vyshbuild::gateway
