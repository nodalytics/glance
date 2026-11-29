// Win32 control-backend integration test (#23) — the Windows analog of
// tools/x11_itest.cpp. Creates a borderless window with known red/green halves
// and drives the REAL make_win32() backend against it: display_size,
// locate_window, grab (verifies the halves), a synthetic click (verifies the
// WM_LBUTTONDOWN coordinate) and type_text (verifies the WM_CHAR events).
//
// grab is checked strictly (GDI BitBlt works regardless of session). Synthetic
// input (SendInput) needs an interactive desktop, which a CI runner may not
// grant — so click/type are best-effort: delivered input is verified, and
// undelivered input is reported as skipped, not failed. So this is safe in CI
// (compile + grab) and fully exercised on an interactive desktop (the dockur
// Windows VM, where it also proves click/type for real — the point of #23).
//
// Built only where the Win32 backend is (HAS_WIN32); self-skips with exit 0
// when the backend is null or the window cannot be created.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <windowsx.h>  // GET_X_LPARAM / GET_Y_LPARAM

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

#include <opencv2/core.hpp>

#include "control.h"

namespace {

bool g_got_click = false;
int g_click_x = -1, g_click_y = -1;
std::string g_typed;

LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
  switch (msg) {
    case WM_LBUTTONDOWN:
      g_got_click = true;
      g_click_x = GET_X_LPARAM(l);
      g_click_y = GET_Y_LPARAM(l);
      return 0;
    case WM_CHAR:
      if (w >= 32 && w < 127) g_typed.push_back(static_cast<char>(w));
      return 0;
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC dc = BeginPaint(h, &ps);
      RECT rc;
      GetClientRect(h, &rc);
      HBRUSH red = CreateSolidBrush(RGB(255, 0, 0));
      RECT top{0, 0, rc.right, rc.bottom / 2};
      FillRect(dc, &top, red);
      DeleteObject(red);
      HBRUSH grn = CreateSolidBrush(RGB(0, 255, 0));
      RECT bot{0, rc.bottom / 2, rc.right, rc.bottom};
      FillRect(dc, &bot, grn);
      DeleteObject(grn);
      EndPaint(h, &ps);
      return 0;
    }
    case WM_DESTROY:
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProc(h, msg, w, l);
}

// Pump the message queue for up to `ms`, or until `done` is set.
template <typename Pred>
void pump_until(int ms, Pred done) {
  const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
  MSG m;
  while (std::chrono::steady_clock::now() < end) {
    while (PeekMessage(&m, nullptr, 0, 0, PM_REMOVE)) {
      TranslateMessage(&m);
      DispatchMessage(&m);
    }
    if (done()) return;
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
}

int failures = 0;

}  // namespace

#define CHECK(cond, msg)                  \
  do {                                    \
    if (cond) {                           \
      std::printf("  ok: %s\n", msg);     \
    } else {                              \
      std::printf("  FAIL: %s\n", msg);   \
      ++failures;                         \
    }                                     \
    std::fflush(stdout);                  \
  } while (0)

int main() {
  auto be = glance::control::make_win32();
  if (be.name != "win32" || !be.screen || !be.input) {
    std::printf("win32_itest: SKIP (no win32 backend)\n");
    return 0;
  }

  const HINSTANCE inst = GetModuleHandle(nullptr);
  WNDCLASSEX wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = WndProc;
  wc.hInstance = inst;
  wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
  wc.lpszClassName = "GlanceXTest";
  RegisterClassEx(&wc);

  const int WX = 100, WY = 100, WW = 400, WH = 300;
  // WS_POPUP: no border, so the window rect == the painted client area.
  HWND hwnd = CreateWindowEx(WS_EX_TOPMOST, "GlanceXTest", "glance xtest window", WS_POPUP, WX, WY,
                             WW, WH, nullptr, nullptr, inst, nullptr);
  if (!hwnd) {
    std::printf("win32_itest: SKIP (CreateWindowEx failed; no interactive desktop?)\n");
    return 0;
  }
  ShowWindow(hwnd, SW_SHOW);
  SetForegroundWindow(hwnd);
  UpdateWindow(hwnd);
  InvalidateRect(hwnd, nullptr, TRUE);
  pump_until(300, [] { return false; });  // let it map + paint

  RECT wr;
  GetWindowRect(hwnd, &wr);
  const int ax = wr.left, ay = wr.top;
  std::printf("win32_itest: window at abs (%d,%d) %dx%d\n", ax, ay, WW, WH);

  CHECK(be.screen->backend_name() == "win32", "screen backend name is win32");

  int dw = 0, dh = 0;
  CHECK(be.screen->display_size(dw, dh) && dw > 0 && dh > 0, "display_size reports a screen");

  int lx = 0, ly = 0, lw = 0, lh = 0;
  const bool loc = be.screen->locate_window("glance xtest", lx, ly, lw, lh);
  CHECK(loc && lw == WW && lh == WH, "locate_window finds our window with the right size");

  // grab the window region and check the known red/green halves (strict).
  cv::Mat shot;
  const bool g = be.screen->grab(ax, ay, WW, WH, shot);
  CHECK(g && shot.cols == WW && shot.rows == WH && shot.type() == CV_8UC3,
        "grab returns a 400x300 BGR image");
  if (!shot.empty()) {
    const cv::Vec3b top = shot.at<cv::Vec3b>(WH / 4, WW / 2);      // red -> BGR(0,0,255)
    const cv::Vec3b bot = shot.at<cv::Vec3b>(3 * WH / 4, WW / 2);  // green-> BGR(0,255,0)
    CHECK(top[2] > 200 && top[1] < 60 && top[0] < 60, "grab top half reads red");
    CHECK(bot[1] > 200 && bot[2] < 60 && bot[0] < 60, "grab bottom half reads green");
  }

  // Synthetic click (best-effort: a non-interactive session may block SendInput).
  const int cx = 200, cy = 60;
  g_got_click = false;
  be.input->move_to(ax + cx, ay + cy);
  be.input->click(ax + cx, ay + cy, glance::control::Input::Left);
  pump_until(2000, [] { return g_got_click; });
  if (g_got_click) {
    CHECK(std::abs(g_click_x - cx) <= 2 && std::abs(g_click_y - cy) <= 2,
          "synthetic click delivered a WM_LBUTTONDOWN at the coordinate");
  } else {
    std::printf("  (skip: synthetic click not delivered — non-interactive session)\n");
  }

  // Synthetic typing (best-effort).
  SetForegroundWindow(hwnd);
  SetFocus(hwnd);
  g_typed.clear();
  be.input->type_text("a9");
  pump_until(2000, [] { return g_typed.find('a') != std::string::npos &&
                               g_typed.find('9') != std::string::npos; });
  if (!g_typed.empty()) {
    CHECK(g_typed.find('a') != std::string::npos && g_typed.find('9') != std::string::npos,
          "type_text produced WM_CHAR 'a' and '9'");
  } else {
    std::printf("  (skip: synthetic typing not delivered — non-interactive session)\n");
  }

  DestroyWindow(hwnd);
  UnregisterClass("GlanceXTest", inst);

  std::printf(failures ? "win32_itest: FAIL (%d)\n" : "win32_itest: PASS\n", failures);
  return failures ? 1 : 0;
}
