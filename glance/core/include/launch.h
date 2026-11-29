#pragma once

#include <string>

namespace glance {

// Start an application detached from this process — the platform primitive
// behind a flow's {"launch":"path"} step (flow.h). Returns false + sets err
// when it could not be started. Platform-specific, like the screen backends:
// Windows uses ShellExecute (launches like a double-click, resolving paths with
// spaces); POSIX forks + execs. The null/no-op case still returns a clear error.
bool spawn_detached(const std::string& path, std::string& err);

}  // namespace glance
