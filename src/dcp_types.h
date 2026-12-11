#pragma once

#include <functional>
#include <string>

namespace dctool {

/// Called with a 0-100 percentage and a short human-readable phase. Progress
/// is advisory; a failure is always reported through the result object.
using DcpProgress = std::function<void(int, const std::string&)>;

}  // namespace dctool
