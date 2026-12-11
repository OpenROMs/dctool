#include "tool_resolver.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <sstream>

#include "common.h"

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#else
#include <unistd.h>
#endif

namespace dctool {
namespace {

std::string env(const char* name) {
  const char* value = std::getenv(name);
  return value ? std::string(value) : std::string();
}

std::string executable_dir() {
#ifdef _WIN32
  wchar_t buffer[32768];
  const DWORD length = GetModuleFileNameW(nullptr, buffer, 32768);
  if (length == 0) return {};
  return to_utf8(std::filesystem::path(buffer).parent_path());
#elif defined(__APPLE__)
  uint32_t size = 0;
  _NSGetExecutablePath(nullptr, &size);
  std::string buffer(size, '\0');
  if (_NSGetExecutablePath(buffer.data(), &size) != 0) return {};
  return std::filesystem::path(buffer).parent_path().string();
#else
  std::error_code ec;
  const std::filesystem::path path = std::filesystem::read_symlink("/proc/self/exe", ec);
  if (ec) return {};
  return path.parent_path().string();
#endif
}

std::string executable_name(const std::string& tool) {
#ifdef _WIN32
  return tool + ".exe";
#else
  return tool;
#endif
}

std::string path_lookup(const std::string& name) {
  const std::string path = !env("PATH").empty() ? env("PATH") : env("Path");
#ifdef _WIN32
  const char separator = ';';
#else
  const char separator = ':';
#endif
  std::stringstream stream(path);
  std::string directory;
  while (std::getline(stream, directory, separator)) {
    if (directory.empty()) continue;
    std::error_code ec;
    const std::filesystem::path candidate =
        from_utf8(directory) / from_utf8(name);
    if (std::filesystem::is_regular_file(candidate, ec)) return to_utf8(candidate);
  }
  return {};
}

}  // namespace

ToolResolver::ToolResolver() : executable_dir_(executable_dir()) {}

void ToolResolver::set_override(const std::string& tool, const std::string& path) {
  override_tool_ = tool;
  override_path_ = path;
}

std::string ToolResolver::find(const std::string& tool) const {
  if (tool == override_tool_ && !override_path_.empty()) return override_path_;

  std::string key = "DCTOOL_" + upper_ascii(tool);
  std::replace(key.begin(), key.end(), '-', '_');
  std::replace(key.begin(), key.end(), '.', '_');
  const std::string from_env = env(key.c_str());
  if (!from_env.empty()) return from_env;

  const std::string name = executable_name(tool);
  if (!executable_dir_.empty()) {
    std::error_code ec;
    const std::filesystem::path beside =
        from_utf8(executable_dir_) / from_utf8(name);
    if (std::filesystem::is_regular_file(beside, ec)) return to_utf8(beside);
  }

  const std::string from_path = path_lookup(name);
  if (!from_path.empty()) return from_path;
  return {};
}

}  // namespace dctool
