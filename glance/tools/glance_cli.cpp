// glance — the command-line front end.
//
//   glance serve [--package SPEC | --mapping FILE] [--host H] [--port N]
//   glance pkg list [--json] | info NAME | install SRC [--force] | remove NAME
//             | validate DIR | paths
//   glance health | info | state | packages              [--url URL]
//   glance capture IMAGE                                  [--url URL]
//   glance read-card IMAGE [--slot NAME]                  [--url URL]
//   glance version
//
// Client commands talk to a running server over the HTTP API (default URL
// http://127.0.0.1:8000, or $GLANCE_URL) and print its JSON. Admin input
// injection (/click, /key, ...) is deliberately not exposed here: that is the
// Qt admin app's job (or plain HTTP for integrations).

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include <httplib.h>
#include <nlohmann/json.hpp>

#include "app_server.h"
#include "control.h"
#include "control_service.h"
#include "flow.h"
#include "kestrel_provision.h"
#include "launch.h"
#include "packages.h"
#include "scraper.h"
#include "watch.h"

#ifndef GLANCE_VERSION
#define GLANCE_VERSION "0.0.0"
#endif

namespace pk = glance::packages;

namespace {

struct Args {
  std::vector<std::string> pos;
  std::map<std::string, std::string> opt;
  bool flag(const std::string& k) const { return opt.count(k) > 0; }
  std::string get(const std::string& k, const std::string& d = "") const {
    auto it = opt.find(k);
    return it == opt.end() ? d : it->second;
  }
};

// Flags that take no value.
bool is_switch(const std::string& k) { return k == "json" || k == "force" || k == "help"; }

Args parse(int argc, char** argv, int from) {
  Args a;
  for (int i = from; i < argc; ++i) {
    std::string s = argv[i];
    if (s.rfind("--", 0) == 0) {
      std::string k = s.substr(2);
      const auto eq = k.find('=');
      if (eq != std::string::npos) {
        a.opt[k.substr(0, eq)] = k.substr(eq + 1);
      } else if (is_switch(k) || i + 1 >= argc) {
        a.opt[k] = "1";
      } else {
        a.opt[k] = argv[++i];
      }
    } else {
      a.pos.push_back(s);
    }
  }
  return a;
}

int usage(int code = 2) {
  std::fprintf(code == 0 ? stdout : stderr,
               "glance %s — screen-reading + control engine\n\n"
               "usage:\n"
               "  glance serve [--package SPEC | --mapping FILE] [--host H] [--port N]\n"
               "  glance flow FLOW.json [TEMPLATE-DIR] [--threshold T]   run a popup-robust control flow\n"
               "  glance pkg list [--json]        installed packages (built-in + user + $GLANCE_PACKAGES_PATH)\n"
               "  glance pkg info NAME\n"
               "  glance pkg install DIR|GIT-URL [--force]\n"
               "  glance pkg remove NAME\n"
               "  glance pkg validate DIR\n"
               "  glance pkg paths                the package search path\n"
               "  glance health|info|state|packages [--url URL]\n"
               "  glance capture IMAGE [--url URL]\n"
               "  glance read-card IMAGE [--slot NAME] [--url URL]\n"
               "  glance version\n\n"
               "SPEC is a package name, optionally with a mapping: acr, acr:6max.\n"
               "URL defaults to $GLANCE_URL or http://127.0.0.1:8000.\n",
               GLANCE_VERSION);
  return code;
}

// ---------------------------------------------------------------- serve

int cmd_serve(const Args& a) {
  if (a.flag("help")) return usage(0);
  glance::ServeOptions o;
  o.package_spec = a.get("package");
  o.mapping_path = a.get("mapping");
  if (!a.pos.empty() && o.package_spec.empty() && o.mapping_path.empty()) o.package_spec = a.pos[0];
  if (o.package_spec.empty() && o.mapping_path.empty()) o.package_spec = "acr";  // the default package
  if (!o.package_spec.empty() && !o.mapping_path.empty()) {
    std::fprintf(stderr, "glance serve: give --package or --mapping, not both\n");
    return 2;
  }
  o.host = a.get("host", o.host);
  if (a.flag("port")) o.port = std::atoi(a.get("port").c_str());
  return glance::serve(o);
}

// ---------------------------------------------------------------- pkg

int cmd_pkg(const Args& a) {
  if (a.pos.empty()) return usage();
  const std::string sub = a.pos[0];
  std::string err;
  if (sub == "list") {
    std::vector<std::string> problems;
    const auto list = pk::list_packages(&problems);
    if (a.flag("json")) {
      nlohmann::json j = nlohmann::json::array();
      for (const auto& p : list) j.push_back(p.to_json());
      std::printf("%s\n", j.dump(2).c_str());
    } else {
      if (list.empty()) std::printf("no packages installed\n");
      for (const auto& p : list)
        std::printf("%-16s %-9s %-8s %s\n", p.name.c_str(), p.version.c_str(), p.source.c_str(),
                    p.description.c_str());
    }
    for (const auto& pr : problems) std::fprintf(stderr, "warning: %s\n", pr.c_str());
    return 0;
  }
  if (sub == "info" && a.pos.size() == 2) {
    auto p = pk::find_package(a.pos[1]);
    if (!p) {
      std::fprintf(stderr, "glance: no installed package named '%s'\n", a.pos[1].c_str());
      return 1;
    }
    nlohmann::json j = p->to_json();
    nlohmann::json maps = nlohmann::json::object();
    for (const auto& [n, path] : p->mappings) maps[n] = path;
    j["mappings"] = maps;
    std::printf("%s\n", j.dump(2).c_str());
    return 0;
  }
  if (sub == "install" && a.pos.size() == 2) {
    auto p = pk::install_package(a.pos[1], a.flag("force"), err);
    if (!p) {
      std::fprintf(stderr, "glance: install failed: %s\n", err.c_str());
      return 1;
    }
    std::printf("installed %s %s into %s\n", p->name.c_str(), p->version.c_str(), p->dir.c_str());
    return 0;
  }
  if (sub == "remove" && a.pos.size() == 2) {
    if (!pk::remove_package(a.pos[1], err)) {
      std::fprintf(stderr, "glance: %s\n", err.c_str());
      return 1;
    }
    std::printf("removed %s\n", a.pos[1].c_str());
    return 0;
  }
  if (sub == "validate" && a.pos.size() == 2) {
    auto p = pk::load_package(a.pos[1], err);
    if (!p) {
      std::fprintf(stderr, "invalid: %s\n", err.c_str());
      return 1;
    }
    std::printf("ok: %s %s (%zu mapping(s), default '%s')\n", p->name.c_str(), p->version.c_str(),
                p->mappings.size(), p->default_mapping.c_str());
    return 0;
  }
  if (sub == "paths") {
    for (const auto& sd : pk::search_path()) std::printf("%-8s %s\n", sd.source.c_str(), sd.path.c_str());
    return 0;
  }
  return usage();
}

// ---------------------------------------------------------------- client

std::string base_url(const Args& a) {
  std::string u = a.get("url");
  if (u.empty()) {
    const char* e = std::getenv("GLANCE_URL");
    u = e ? e : "http://127.0.0.1:8000";
  }
  while (!u.empty() && u.back() == '/') u.pop_back();
  return u;
}

int print_response(const httplib::Result& r, const std::string& what) {
  if (!r) {
    std::fprintf(stderr, "glance: %s: cannot reach server (%s)\n", what.c_str(),
                 httplib::to_string(r.error()).c_str());
    return 1;
  }
  const auto j = nlohmann::json::parse(r->body, nullptr, false);
  if (!j.is_discarded())
    std::printf("%s\n", j.dump(2).c_str());
  else
    std::printf("%s\n", r->body.c_str());
  return r->status >= 200 && r->status < 300 ? 0 : 1;
}

bool read_file(const std::string& path, std::string& out) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;
  out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  return true;
}

std::string content_type_for(const std::string& path) {
  auto ends = [&](const char* e) {
    const std::string s(e);
    return path.size() >= s.size() && path.compare(path.size() - s.size(), s.size(), s) == 0;
  };
  return ends(".jpg") || ends(".jpeg") || ends(".JPG") || ends(".JPEG") ? "image/jpeg" : "image/png";
}

int cmd_client(const std::string& cmd, const Args& a) {
  httplib::Client cli(base_url(a));
  cli.set_connection_timeout(5);
  cli.set_read_timeout(60);
  if (cmd == "health" || cmd == "info" || cmd == "state" || cmd == "packages")
    return print_response(cli.Get("/" + cmd), cmd);
  if ((cmd == "capture" || cmd == "read-card") && a.pos.size() == 1) {
    std::string body;
    if (!read_file(a.pos[0], body)) {
      std::fprintf(stderr, "glance: cannot read %s\n", a.pos[0].c_str());
      return 1;
    }
    std::string path = cmd == "capture" ? "/capture" : "/recognize-card";
    if (cmd == "read-card" && a.flag("slot")) path += "?slot=" + httplib::encode_uri_component(a.get("slot"));
    return print_response(cli.Post(path, body, content_type_for(a.pos[0])), cmd);
  }
  return usage();
}

// Split "a,b,c" into a set (empty entries dropped). Used for the flow
// allowlists (--allow-secret, --allow-launch).
std::set<std::string> csv_set(const std::string& csv) {
  std::set<std::string> out;
  size_t i = 0;
  while (i < csv.size()) {
    const size_t j = csv.find(',', i);
    std::string s = csv.substr(i, j == std::string::npos ? std::string::npos : j - i);
    if (!s.empty()) out.insert(std::move(s));
    if (j == std::string::npos) break;
    i = j + 1;
  }
  return out;
}

// ---------------------------------------------------------------- flow
//
// Run a popup-robust flow (flow.h) with glance's own control backend — the
// north-star "glance operates the app" path. The flow is a JSON array of steps;
// templates are loaded from TEMPLATE-DIR (default: the flow file's directory).
// {"type_secret":"NAME"} reads NAME from the environment, so credentials are
// injected at run time and never live in the flow file. This is local input
// injection (not a client command), so it lives here rather than over HTTP.
int cmd_flow(const Args& a) {
  if (a.pos.empty() || a.flag("help")) {
    std::fprintf(stderr,
                 "usage: glance flow PACKAGE[:FLOW] | FLOW.json [TEMPLATE-DIR] [--threshold T]\n"
                 "                   [--allow-secret NAME[,NAME...]] [--allow-launch PATH[,PATH...]]\n"
                 "  Runs a popup-robust, template-anchored flow with the control backend.\n"
                 "  PACKAGE[:FLOW] resolves a flow shipped in a package (e.g. acr, acr:login);\n"
                 "  FLOW.json runs a flow file directly. Templates load from the flow's folder\n"
                 "  (or TEMPLATE-DIR). A flow is untrusted: a {\"type_secret\":\"NAME\"} step reads\n"
                 "  an env var only if NAME is in --allow-secret, and a {\"launch\":\"PATH\"} step\n"
                 "  runs an executable only if PATH is in --allow-launch.\n");
    return 2;
  }
  // The flow is either a file on disk or a package spec (acr / acr:login).
  std::string flow_file;
  if (std::filesystem::is_regular_file(a.pos[0])) {
    flow_file = a.pos[0];
  } else {
    std::string rerr;
    auto rf = pk::resolve_flow(a.pos[0], rerr);
    if (!rf) {
      std::fprintf(stderr, "glance flow: '%s' is neither a file nor a package flow (%s)\n",
                   a.pos[0].c_str(), rerr.c_str());
      return 1;
    }
    flow_file = *rf;
  }
  std::string body;
  if (!read_file(flow_file, body)) {
    std::fprintf(stderr, "glance flow: cannot read %s\n", flow_file.c_str());
    return 1;
  }
  nlohmann::json steps;
  try {
    steps = nlohmann::json::parse(body);
  } catch (const std::exception& e) {
    std::fprintf(stderr, "glance flow: %s is not valid JSON: %s\n", flow_file.c_str(), e.what());
    return 1;
  }
  if (!steps.is_array()) {
    std::fprintf(stderr, "glance flow: %s must be a JSON array of steps\n", flow_file.c_str());
    return 1;
  }
  const std::string tdir =
      a.pos.size() >= 2 ? a.pos[1] : std::filesystem::path(flow_file).parent_path().string();

  // A flow is untrusted content (packages install from arbitrary sources). Two
  // of its steps touch the host directly, so each is gated by an explicit
  // allowlist, the flow's requests are shown, and the run is refused if any
  // request is not approved:
  //   {"type_secret":"NAME"}  reads an env var -> --allow-secret NAME[,NAME...]
  //   {"launch":"PATH"}       runs an executable -> --allow-launch PATH[,PATH...]
  const std::set<std::string> allowed_secret = csv_set(a.get("allow-secret"));
  const std::set<std::string> allowed_launch = csv_set(a.get("allow-launch"));

  auto gate = [&steps](const char* key, const std::set<std::string>& allowed, const char* noun,
                       const char* flag) -> bool {
    std::set<std::string> requested;
    for (const auto& step : steps)
      if (step.is_object() && step.contains(key) && step[key].is_string())
        requested.insert(step[key].get<std::string>());
    if (requested.empty()) return true;
    std::fprintf(stderr, "glance flow: this flow %s:\n", noun);
    bool blocked = false;
    for (const auto& r : requested) {
      const bool ok = allowed.count(r) > 0;
      std::fprintf(stderr, "  %s %s\n", ok ? "[allowed]" : "[BLOCKED]", r.c_str());
      if (!ok) blocked = true;
    }
    if (blocked)
      std::fprintf(stderr, "glance flow: refusing to run — approve each with %s\n", flag);
    return !blocked;
  };
  if (!gate("type_secret", allowed_secret, "reads these secrets", "--allow-secret NAME[,NAME...]"))
    return 1;
  if (!gate("launch", allowed_launch, "launches these executables", "--allow-launch PATH[,PATH...]"))
    return 1;

  auto backend = glance::control::make_default();
  const double thr = a.flag("threshold") ? std::atof(a.get("threshold").c_str()) : 0.08;
  glance::FlowRunner runner(backend, tdir, thr);
  runner.set_secret_resolver([&allowed_secret](const std::string& name, bool& found) {
    if (allowed_secret.count(name) == 0) {  // defense in depth: never read a non-allowed env var
      found = false;
      return std::string();
    }
    const char* v = std::getenv(name.c_str());
    found = (v != nullptr);
    return found ? std::string(v) : std::string();
  });
  runner.set_launcher([&allowed_launch](const std::string& path, std::string& err) {
    if (allowed_launch.count(path) == 0) {  // defense in depth: never run a non-allowed path
      err = "launch not allowed: " + path;
      return false;
    }
    return glance::spawn_detached(path, err);
  });

  const auto results = runner.run(steps);
  nlohmann::json out = nlohmann::json::array();
  bool all_ok = true;
  for (const auto& r : results) {
    out.push_back({{"request", r.request}, {"ok", r.ok}, {"error", r.error}, {"detail", r.detail}});
    if (!r.ok) all_ok = false;
  }
  std::printf("%s\n", out.dump(2).c_str());
  std::fprintf(stderr, "glance flow: backend=%s steps=%zu %s\n", backend.name.c_str(), results.size(),
               all_ok ? "all ok" : "SOME FAILED");
  return all_ok ? 0 : 1;
}

// ---------------------------------------------------------------- watch
//
// Auto-detect tables: the human drives the app (lobby, buy-in, opening a table);
// glance polls for the mapping's window and, the moment a poker table is on
// screen, locks on and reports the parsed state — then the /act API or a play
// flow takes over. Local (drives the backend directly), like `flow`. Prints one
// JSON event per line: table_opened / table_updated / table_closed.
int cmd_watch(const Args& a) {
  if (a.flag("help")) {
    std::fprintf(stderr,
                 "usage: glance watch [PACKAGE | --mapping FILE] [--window TITLE]\n"
                 "                    [--poll-ms MS] [--max-polls N]\n"
                 "                    [--kestrel URL --kestrel-token-file F [--connector NAME] [--hands N]]\n"
                 "  Watches for the mapping's table window and reports table_opened/\n"
                 "  _updated/_closed, one JSON object per line. The human drives the\n"
                 "  lobby; glance picks up at the table. N=0 (default) runs until killed.\n"
                 "  With --kestrel, glance also provisions a Kestrel session when a table\n"
                 "  opens (POST URL/v1/sessions {connector}) and stops it on close. The\n"
                 "  token is read from a FILE (never argv); URL must be http:// (local).\n"
                 "  --connector defaults to 'glance-table'.\n");
    return 2;
  }
  std::string mapping_path = a.get("mapping");
  std::string spec = a.get("package");
  if (!a.pos.empty() && spec.empty() && mapping_path.empty()) spec = a.pos[0];
  if (spec.empty() && mapping_path.empty()) spec = "acr";  // the default package
  if (!spec.empty() && !mapping_path.empty()) {
    std::fprintf(stderr, "glance watch: give a package or --mapping, not both\n");
    return 2;
  }
  if (!spec.empty()) {
    std::string err;
    auto path = pk::resolve_mapping(spec, err);
    if (!path) {
      std::fprintf(stderr, "glance watch: %s\n", err.c_str());
      return 1;
    }
    mapping_path = *path;
  }
  glance::TableScraper scraper;
  if (!scraper.load_mapping(mapping_path)) {
    std::fprintf(stderr, "glance watch: failed to load mapping %s: %s\n", mapping_path.c_str(),
                 scraper.error().c_str());
    return 1;
  }
  glance::ControlService control(&scraper);
  std::string title = a.get("window");
  if (title.empty()) title = scraper.mapping().window_title();
  const int poll_ms = a.flag("poll-ms") ? std::atoi(a.get("poll-ms").c_str()) : 500;
  const int max_polls = a.flag("max-polls") ? std::atoi(a.get("max-polls").c_str()) : 0;

  // Optional Kestrel provisioning: start a session when a table opens, stop it
  // on close (the "glance provisions the table to Kestrel" arrow). The token is
  // read from a file, never argv; the URL must be http:// (local — glance's
  // httplib has no TLS). glance + Kestrel on the same ACR machine is the case.
  std::optional<glance::KestrelProvisioner> provisioner;
  const std::string kurl = a.get("kestrel");
  if (!kurl.empty()) {
    const std::string connector = a.flag("connector") ? a.get("connector") : std::string("glance-table");
    const int hands = a.flag("hands") ? std::atoi(a.get("hands").c_str()) : 0;
    std::string token;
    const std::string token_file = a.get("kestrel-token-file");
    if (!token_file.empty()) {
      std::ifstream in(token_file);
      if (!in) {
        std::fprintf(stderr, "glance watch: cannot read --kestrel-token-file %s\n", token_file.c_str());
        return 1;
      }
      std::getline(in, token);
      while (!token.empty() && (token.back() == '\n' || token.back() == '\r' ||
                                token.back() == ' ' || token.back() == '\t'))
        token.pop_back();
    }
    auto starter = [kurl, token, hands](const std::string& connector_name) -> std::string {
      httplib::Client cli(kurl.c_str());
      cli.set_connection_timeout(5, 0);
      httplib::Headers h;
      if (!token.empty()) h.emplace("X-Kestrel-Token", token);
      nlohmann::json body;
      body["connector"] = connector_name;
      if (hands > 0) body["hands"] = hands;
      auto r = cli.Post("/v1/sessions", h, body.dump(), "application/json");
      if (!r || r->status / 100 != 2) {
        const std::string why = r ? ("HTTP " + std::to_string(r->status))
                                  : httplib::to_string(r.error());
        std::fprintf(stderr, "glance watch: kestrel start_session failed (%s)\n", why.c_str());
        return std::string();
      }
      const auto j = nlohmann::json::parse(r->body, nullptr, /*allow_exceptions=*/false);
      if (!j.is_discarded()) {
        for (const char* k : {"table", "id", "session", "session_id"})
          if (j.contains(k) && j[k].is_number_integer())
            return std::to_string(j[k].get<long long>());
      }
      std::fprintf(stderr, "glance watch: kestrel start_session: no session id in reply\n");
      return std::string();
    };
    auto stopper = [kurl, token](const std::string& id) {
      httplib::Client cli(kurl.c_str());
      cli.set_connection_timeout(5, 0);
      httplib::Headers h;
      if (!token.empty()) h.emplace("X-Kestrel-Token", token);
      cli.Delete(("/v1/sessions/" + id).c_str(), h);
    };
    provisioner.emplace(connector, starter, stopper);
    std::fprintf(stderr, "glance watch: provisioning to kestrel %s (connector '%s')\n", kurl.c_str(),
                 connector.c_str());
  }

  auto grab = [&](nlohmann::json& out) -> bool {
    bool found = false;
    std::string err;
    const bool ok = title.empty() ? control.grab_desktop(found, &err)
                                   : control.grab_window(title, found, &err);
    if (!ok || !found) return false;
    if (const glance::TableState* st = scraper.last_state()) out = glance::to_json(*st);
    return true;
  };
  auto emit = [&provisioner](const glance::WatchEvent& e) {
    nlohmann::json j;
    j["event"] = e.kind == glance::WatchEvent::Kind::kOpened    ? "table_opened"
                 : e.kind == glance::WatchEvent::Kind::kUpdated ? "table_updated"
                                                               : "table_closed";
    if (!e.state.is_null()) j["state"] = e.state;
    std::printf("%s\n", j.dump().c_str());
    std::fflush(stdout);
    // Provision Kestrel on open / stop on close (no-op unless --kestrel given).
    if (provisioner) provisioner->on_event(e);
  };
  auto sleep = [](int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); };

  std::fprintf(stderr, "glance watch: backend=%s window='%s' poll=%dms — waiting for a table...\n",
               control.backend_name().c_str(), title.c_str(), poll_ms);
  glance::TableWatcher watcher(grab, emit, sleep);
  watcher.run(poll_ms, max_polls);
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) return usage();
  const std::string cmd = argv[1];
  const Args a = parse(argc, argv, 2);
  if (cmd == "-h" || cmd == "--help" || cmd == "help") return usage(0);
  if (cmd == "version" || cmd == "--version") {
    std::printf("glance %s\n", GLANCE_VERSION);
    return 0;
  }
  if (cmd == "serve") return cmd_serve(a);
  if (cmd == "flow") return cmd_flow(a);
  if (cmd == "watch") return cmd_watch(a);
  if (cmd == "pkg") return cmd_pkg(a);
  if (cmd == "health" || cmd == "info" || cmd == "state" || cmd == "packages" || cmd == "capture" ||
      cmd == "read-card")
    return cmd_client(cmd, a);
  return usage();
}
