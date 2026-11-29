#include "launch.h"

// Platform process-launch, behind #if guards (like the screen_*.cpp backends).
// Only exercised live; the flow tests inject a fake launcher.

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#  include <shellapi.h>
#else
#  include <unistd.h>
#endif

namespace glance {

bool spawn_detached(const std::string& path, std::string& err) {
#if defined(_WIN32)
  // ShellExecute launches like a double-click: resolves the executable, handles
  // spaces in the path, and does not block on the child.
  const HINSTANCE h = ShellExecuteA(nullptr, "open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
  if (reinterpret_cast<INT_PTR>(h) <= 32) {
    err = "ShellExecute failed to launch " + path;
    return false;
  }
  return true;
#else
  // POSIX (Linux/macOS): fork a detached child that execs the target. `glance
  // flow` is a single-threaded CLI at this point, so fork+exec is safe here.
  const pid_t pid = fork();
  if (pid < 0) {
    err = "fork failed";
    return false;
  }
  if (pid == 0) {
    setsid();
#  if defined(__APPLE__)
    // "--" stops `open` treating a path that starts with '-' as a flag.
    execlp("open", "open", "--", path.c_str(), static_cast<char*>(nullptr));
#  else
    execlp(path.c_str(), path.c_str(), static_cast<char*>(nullptr));
#  endif
    _exit(127);  // exec failed
  }
  return true;  // parent: best-effort (the child reports exec failure via exit)
#endif
}

}  // namespace glance
