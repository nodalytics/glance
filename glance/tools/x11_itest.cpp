// X11 control-backend integration test (#12).
//
// Compiler checks only prove the X11 backend builds; this proves it WORKS. It
// creates an override-redirect window on the current X display (no window
// manager needed), then drives the REAL glance X11 backend (make_x11()) against
// it and checks each primitive end to end:
//   - display_size()  reports the server's screen,
//   - locate_window() finds the window by title with the right size,
//   - grab()          returns the window's pixels (known red/green halves),
//   - click()         delivers a ButtonPress at the clicked coordinate,
//   - type_text()     delivers the expected KeyPress events.
//
// It opens its own X connection for the window + event checking; the backend
// opens its own. Both talk to the same server, so XTest injections from the
// backend are delivered to this test's window. Run it under a live X server
// (Xvfb on headless hosts / CI). It self-skips with exit 0 when no display is
// openable, so registering it as a test never breaks a headless build.
//
// Linux/X11 only (built only when CMake found X11). It uses POSIX nanosleep for
// the event-wait loop — fine here, this translation unit never compiles on
// Windows/macOS.

#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include <ctime>
#include <cstdio>
#include <cstdlib>
#include <string>

#include <opencv2/core.hpp>

#include "control.h"

namespace {

int failures = 0;

#define CHECK(cond, msg)                                               \
  do {                                                                 \
    if (cond) {                                                        \
      std::printf("  ok: %s\n", msg);                                  \
    } else {                                                           \
      std::printf("  FAIL: %s\n", msg);                                \
      ++failures;                                                      \
    }                                                                  \
    std::fflush(stdout);                                               \
  } while (0)

void sleep_ms(long ms) {
  struct timespec ts {};
  ts.tv_sec = ms / 1000;
  ts.tv_nsec = (ms % 1000) * 1000L * 1000L;
  nanosleep(&ts, nullptr);
}

}  // namespace

int main() {
  Display* dpy = XOpenDisplay(nullptr);
  if (dpy == nullptr) {
    std::printf("x11_itest: no openable X display (DISPLAY unset/unreachable) — skipping\n");
    return 0;
  }

  const int screen = DefaultScreen(dpy);
  const Window root = RootWindow(dpy, screen);

  const int WX = 100, WY = 100, WW = 400, WH = 300;
  XSetWindowAttributes attr {};
  attr.override_redirect = True;  // own our placement/stacking; no WM reparenting
  attr.background_pixel = 0x000000;
  attr.event_mask = ButtonPressMask | KeyPressMask | ExposureMask;
  Window win = XCreateWindow(dpy, root, WX, WY, WW, WH, 0, CopyFromParent, InputOutput,
                             CopyFromParent, CWOverrideRedirect | CWBackPixel | CWEventMask, &attr);
  XStoreName(dpy, win, "glance xtest window");
  XMapRaised(dpy, win);
  XSync(dpy, False);

  // Known pattern for the grab check: top half red, bottom half green. Pixel
  // values are the RGB directly (Xvfb's default visual is 24-bit TrueColor).
  GC gc = XCreateGC(dpy, win, 0, nullptr);
  XSetForeground(dpy, gc, 0xFF0000);
  XFillRectangle(dpy, win, gc, 0, 0, WW, WH / 2);
  XSetForeground(dpy, gc, 0x00FF00);
  XFillRectangle(dpy, win, gc, 0, WH / 2, WW, WH - WH / 2);
  XSync(dpy, False);
  sleep_ms(50);  // let the server settle the map+draw before the backend grabs

  int ax = 0, ay = 0;
  Window child = 0;
  XTranslateCoordinates(dpy, win, root, 0, 0, &ax, &ay, &child);  // absolute origin

  std::printf("x11_itest: window at abs (%d,%d) %dx%d\n", ax, ay, WW, WH);

  auto be = glance::control::make_x11();
  CHECK(be.name == "x11" && be.screen && be.input, "make_x11 backend present");
  CHECK(be.screen && be.screen->backend_name() == "x11", "screen backend name is x11");

  int dw = 0, dh = 0;
  CHECK(be.screen && be.screen->display_size(dw, dh) && dw > 0 && dh > 0,
        "display_size reports a screen");

  int lx = 0, ly = 0, lw = 0, lh = 0;
  const bool loc = be.screen && be.screen->locate_window("glance xtest", lx, ly, lw, lh);
  CHECK(loc && lw == WW && lh == WH, "locate_window finds our window with the right size");

  cv::Mat shot;
  const bool g = be.screen && be.screen->grab(ax, ay, WW, WH, shot);
  CHECK(g && shot.cols == WW && shot.rows == WH && shot.type() == CV_8UC3,
        "grab returns a 400x300 BGR image");
  if (!shot.empty()) {
    const cv::Vec3b top = shot.at<cv::Vec3b>(WH / 4, WW / 2);      // expect red  -> BGR(0,0,255)
    const cv::Vec3b bot = shot.at<cv::Vec3b>(3 * WH / 4, WW / 2);  // expect green-> BGR(0,255,0)
    CHECK(top[2] > 200 && top[1] < 60 && top[0] < 60, "grab top half reads red");
    CHECK(bot[1] > 200 && bot[2] < 60 && bot[0] < 60, "grab bottom half reads green");
  }

  // Inject a click inside the window and confirm a ButtonPress arrives there.
  const int cx = 200, cy = 60;
  XSync(dpy, True);  // drain any pending events first
  be.input->move_to(ax + cx, ay + cy);
  be.input->click(ax + cx, ay + cy, glance::control::Input::Left);
  XSync(dpy, False);
  bool got_click = false;
  int ex = -999, ey = -999;
  for (int i = 0; i < 200 && !got_click; ++i) {
    while (XPending(dpy)) {
      XEvent ev;
      XNextEvent(dpy, &ev);
      if (ev.type == ButtonPress) {
        got_click = true;
        ex = ev.xbutton.x;
        ey = ev.xbutton.y;
      }
    }
    if (!got_click) sleep_ms(10);
  }
  CHECK(got_click, "synthetic click delivered a ButtonPress to the window");
  if (got_click)
    CHECK(std::abs(ex - cx) <= 2 && std::abs(ey - cy) <= 2,
          "ButtonPress landed at the clicked coordinate");

  // Focus the window and type; confirm the expected KeyPress events arrive.
  XSetInputFocus(dpy, win, RevertToParent, CurrentTime);
  XSync(dpy, True);  // drain
  be.input->type_text("a9");
  XSync(dpy, False);
  std::string typed;
  for (int i = 0; i < 200 && typed.size() < 2; ++i) {
    while (XPending(dpy)) {
      XEvent ev;
      XNextEvent(dpy, &ev);
      if (ev.type == KeyPress) {
        const KeySym ks = XLookupKeysym(&ev.xkey, 0);
        typed.push_back((ks >= 32 && ks < 127) ? static_cast<char>(ks) : '?');
      }
    }
    if (typed.size() < 2) sleep_ms(10);
  }
  CHECK(typed.find('a') != std::string::npos && typed.find('9') != std::string::npos,
        "type_text produced KeyPress 'a' and '9'");

  XFreeGC(dpy, gc);
  XDestroyWindow(dpy, win);
  XCloseDisplay(dpy);

  std::printf(failures ? "x11_itest: FAIL (%d)\n" : "x11_itest: PASS\n", failures);
  return failures ? 1 : 0;
}
