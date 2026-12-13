// SPDX-License-Identifier: MIT
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include <sys/stat.h>
#include <sys/timerfd.h>
#include <sys/wait.h>

#include <thread>

#include "core/config.hpp"
#include "core/json.hpp"
#include "core/loop.hpp"
#include "core/util.hpp"
#include "ipc/ipc.hpp"
#include "modules/lock.hpp"
#include "services/apps.hpp"
#include "services/battery.hpp"
#include "services/hypr.hpp"
#include "core/scale.hpp"
#include "services/niri.hpp"
#include "services/niricfg.hpp"
#include "services/notifd.hpp"

using namespace ps;

TEST_CASE("json: parse and dump round trip") {
  auto j = Json::parse(R"({"a":[1,2.5,"x\né",true,null],"b":{"c":-3}})");
  REQUIRE(j);
  CHECK((*j)["a"].arr().size() == 5);
  CHECK((*j)["a"].arr()[2].as_str() == "x\n\xc3\xa9");
  CHECK((*j)["b"]["c"].as_int() == -3);
  auto again = Json::parse(j->dump());
  REQUIRE(again);
  CHECK(again->dump() == j->dump());
}
TEST_CASE("json: rejects malformed input") {
  for (const char* bad : {"", "{", "[1,", "{\"a\":}", "{\"a\" 1}", "[1] x", "\"unterminated", "nul"}) CHECK_FALSE(Json::parse(bad));
  std::string deep(200, '[');
  CHECK_FALSE(Json::parse(deep));  // depth guard
}

TEST_CASE("color: parse") {
  Color c;
  CHECK(c.parse("#ff8000"));
  CHECK(c.r == doctest::Approx(1.0f));
  CHECK(c.g == doctest::Approx(0.50196f).epsilon(0.01));
  CHECK(c.a == doctest::Approx(1.0f));
  CHECK(c.parse("#00000080"));
  CHECK(c.a == doctest::Approx(0.50196f).epsilon(0.01));
  Color before = c;
  CHECK_FALSE(c.parse("red"));
  CHECK_FALSE(c.parse("#12345"));
  CHECK_FALSE(c.parse("#gggggg"));
  CHECK(c.a == before.a);  // untouched on failure
}

TEST_CASE("config: defaults, overrides, clamping, syntax errors") {
  Config c;
  std::string err;
  CHECK(parse_config("", c, err));
  CHECK(c.layout == "capsule");
  CHECK(parse_config("[general]\ntheme='tidepool'\nlayout='dock'\n[effects]\nsprite_period_ms = 5\n", c, err));
  CHECK(c.theme == "tidepool");
  CHECK(c.layout == "dock");
  CHECK(c.sprite_period_ms == 250);  // a config typo can never create a fast timer
  CHECK_FALSE(parse_config("[general\n", c, err));
  CHECK_FALSE(err.empty());
}

TEST_CASE("theme: colours, metrics, bad values fall back") {
  Theme t;
  std::string err;
  CHECK(parse_theme("name='x'\n[colors]\naccent='#112233'\ntext='nonsense'\n[metrics]\nradius=100\nunit=0\n", t, err));
  CHECK(t.accent.r == doctest::Approx(0x11 / 255.f));
  CHECK(t.text.r == doctest::Approx(Theme{}.text.r));  // bad colour ignored
  CHECK(t.radius == 32);                                // clamped
  CHECK(t.unit == 2);
  CHECK_FALSE(parse_theme("[colors", t, err));
}

TEST_CASE("layout: bars parse, invalid edge repaired") {
  Layout l;
  std::string err;
  CHECK(parse_layout("id='t'\n[[bar]]\nid='a'\nedge='diagonal'\nthickness=1000\nstart=['clock']\n[[bar]]\nedge='left'\nmargin=[1,2,3,4]\n", l, err));
  REQUIRE(l.bars.size() == 2);
  CHECK(l.bars[0].edge == "top");
  CHECK(l.bars[0].thickness == 128);
  CHECK(l.bars[0].start.size() == 1);
  CHECK(l.bars[1].margin[3] == 4);
  CHECK(l.bars[1].id == "bar1");
}

TEST_CASE("state: round trip") {
  Config c;
  c.theme = "tidepool";
  c.layout = "sidebar";
  c.wallpaper = "/x/y.png";
  std::string txt = serialize_state(c, true), err;
  Config d;
  bool dnd = false;
  CHECK(parse_state(txt, d, dnd, err));
  CHECK(d.theme == "tidepool");
  CHECK(d.layout == "sidebar");
  CHECK(d.wallpaper == "/x/y.png");
  CHECK(dnd);
}

TEST_CASE("loop: timers coalesce and repeat, cancel works, idle sleeps") {
  EventLoop loop;
  int a = 0, b = 0, rep = 0;
  loop.add_timer(20, 0, [&] { ++a; }, 30);
  loop.add_timer(35, 0, [&] { ++b; }, 30);  // within a's slack window => same wakeup
  auto id = loop.add_timer(10, 0, [&] { FAIL("cancelled timer fired"); });
  loop.cancel_timer(id);
  loop.add_timer(15, 15, [&] { ++rep; }, 5);
  uint64_t w0 = loop.wakeups();
  uint64_t t0 = mono_ms();
  while (mono_ms() - t0 < 120) loop.run_once(60);
  CHECK(a == 1);
  CHECK(b == 1);
  CHECK(rep >= 5);
  CHECK(loop.timer_count() == 1);  // only the repeating one remains
  CHECK(loop.wakeups() - w0 < 40);
}
TEST_CASE("loop: no timers => epoll_wait blocks for the full timeout") {
  EventLoop loop;
  uint64_t t0 = mono_ms();
  loop.run_once(80);
  CHECK(mono_ms() - t0 >= 70);
  CHECK(loop.timer_count() == 0);
}
TEST_CASE("loop: deferred callbacks run once, in order, including nested") {
  EventLoop loop;
  std::string order;
  loop.defer([&] {
    order += "a";
    loop.defer([&] { order += "c"; });
  });
  loop.defer([&] { order += "b"; });
  loop.run_once(0);
  CHECK(order == "abc");
}

TEST_CASE("hypr: event parsing and workspace/client/monitor json") {
  std::string n, d;
  CHECK(Hypr::parse_event("workspacev2>>3,code", n, d));
  CHECK(n == "workspacev2");
  CHECK(d == "3,code");
  CHECK(Hypr::parse_event("windowtitlev2>>0xabc,a>>b", n, d));
  CHECK(d == "0xabc,a>>b");
  CHECK_FALSE(Hypr::parse_event("garbage", n, d));
  CHECK_FALSE(Hypr::parse_event(">>x", n, d));
  auto ws = Hypr::parse_workspaces(*Json::parse(R"([{"id":2,"name":"2","monitor":"DP-1","windows":3},{"id":1,"name":"1","monitor":"DP-1","windows":0}])"));
  REQUIRE(ws.size() == 2);
  CHECK(ws[0].id == 1);  // sorted
  CHECK(ws[1].windows == 3);
  std::string focused;
  auto m = Hypr::parse_monitors_active(*Json::parse(R"([{"name":"A","focused":false,"activeWorkspace":{"id":1}},{"name":"B","focused":true,"activeWorkspace":{"id":7}}])"), focused);
  CHECK(focused == "B");
  CHECK(m["B"] == 7);
  auto cl = Hypr::parse_clients(*Json::parse(R"([{"address":"0x1","class":"foot","title":"t","workspace":{"id":4}},{"address":"0x2","class":"","title":""}])"));
  REQUIRE(cl.size() == 1);
  CHECK(cl[0].workspace == 4);
}

TEST_CASE("apps: desktop entry parsing") {
  AppEntry a;
  std::string txt = "[Desktop Entry]\nType=Application\nName=Files\nName[de]=Dateien\nExec=nautilus --new-window %U\nIcon=org.gnome.Nautilus\n[Desktop Action x]\nName=Other\n";
  CHECK(Apps::parse_desktop(txt, "files", "", a));
  CHECK(a.name == "Files");
  CHECK(a.exec == "nautilus --new-window");
  CHECK(Apps::parse_desktop(txt, "files", "de", a));
  CHECK(a.name == "Dateien");
  CHECK_FALSE(Apps::parse_desktop("[Desktop Entry]\nType=Application\nName=X\nExec=x\nNoDisplay=true\n", "x", "", a));
  CHECK_FALSE(Apps::parse_desktop("[Desktop Entry]\nType=Link\nName=X\nExec=x\n", "x", "", a));
  CHECK_FALSE(Apps::parse_desktop("[Desktop Entry]\nType=Application\nExec=x\n", "x", "", a));
  CHECK(Apps::strip_field_codes("a %f b %% c %U") == "a  b % c");
}
TEST_CASE("apps: fuzzy ranking prefers exact > prefix > word > substring > subsequence") {
  int exact = Apps::fuzzy_score("firefox", "Firefox"), pre = Apps::fuzzy_score("fire", "Firefox"), word = Apps::fuzzy_score("fox", "Mozilla fox"),
      sub = Apps::fuzzy_score("ref", "Firefox"), seq = Apps::fuzzy_score("ffx", "Firefox"), none = Apps::fuzzy_score("zzz", "Firefox");
  CHECK(exact > pre);
  CHECK(pre > word);
  CHECK(word > sub);
  CHECK(sub > seq);
  CHECK(seq > 0);
  CHECK(none == 0);
}

TEST_CASE("notifd: markup stripping") {
  CHECK(NotifD::strip_markup("<b>Hi</b> &amp; <i>bye</i>") == "Hi & bye");
  CHECK(NotifD::strip_markup("a<br/>b") == "a\nb");
  CHECK(NotifD::strip_markup("1 < 2 and 3 > 2") == "1 < 2 and 3 > 2");
  CHECK(NotifD::strip_markup("<a href=\"x\">link</a>") == "link");
}

TEST_CASE("ipc: dispatch, errors, exceptions") {
  EventLoop loop;
  IpcServer s(loop);
  s.on("echo", [](const Json& a) { return a; });
  s.on("boom", [](const Json&) -> Json { throw std::runtime_error("nope"); });
  auto r = Json::parse(s.handle_line(R"({"cmd":"echo","args":{"x":1}})"));
  CHECK((*r)["ok"].as_bool());
  CHECK((*r)["data"]["x"].as_int() == 1);
  r = Json::parse(s.handle_line(R"({"cmd":"boom"})"));
  CHECK_FALSE((*r)["ok"].as_bool());
  CHECK((*r)["error"].as_str() == "nope");
  r = Json::parse(s.handle_line(R"({"cmd":"missing"})"));
  CHECK_FALSE((*r)["ok"].as_bool());
  r = Json::parse(s.handle_line("not json"));
  CHECK_FALSE((*r)["ok"].as_bool());
}

TEST_CASE("ipc: real socket round trip") {
  EventLoop loop;
  IpcServer s(loop);
  s.on("ping", [](const Json&) { return Json("pong"); });
  std::string path = "/tmp/ps-test-" + std::to_string(getpid()) + ".sock";
  REQUIRE(s.start(path));
  Json reply;
  bool done = false;
  std::thread t;  // client in a thread so the loop can serve it
  pid_t pid = fork();
  if (pid == 0) {
    Json req;
    req.set("cmd", "ping");
    bool ok = ipc_request(path, req, reply);
    _exit(ok && reply["data"].as_str() == "pong" ? 0 : 1);
  }
  uint64_t t0 = mono_ms();
  int st = -1;
  while (mono_ms() - t0 < 2000 && !done) {
    loop.run_once(50);
    if (waitpid(pid, &st, WNOHANG) == pid) done = true;
  }
  CHECK(done);
  CHECK(WIFEXITED(st));
  CHECK(WEXITSTATUS(st) == 0);
}

TEST_CASE("battery: sysfs parsing from a fake tree") {
  char tmpl[] = "/tmp/ps-bat-XXXXXX";
  std::string root = mkdtemp(tmpl);
  mkdir((root + "/BAT0").c_str(), 0755);
  mkdir((root + "/AC").c_str(), 0755);
  write_file_atomic(root + "/BAT0/type", "Battery\n");
  write_file_atomic(root + "/BAT0/capacity", "42\n");
  write_file_atomic(root + "/BAT0/status", "Discharging\n");
  write_file_atomic(root + "/BAT0/energy_now", "20000000\n");
  write_file_atomic(root + "/BAT0/power_now", "10000000\n");
  write_file_atomic(root + "/AC/type", "Mains\n");
  write_file_atomic(root + "/AC/online", "0\n");
  EventLoop loop;
  Battery b(loop);
  b.set_sysfs_root(root);
  CHECK(b.start());
  CHECK(b.percent() == 42);
  CHECK_FALSE(b.charging());
  CHECK(b.minutes_left() == 120);
  write_file_atomic(root + "/BAT0/status", "Charging\n");
  write_file_atomic(root + "/AC/online", "1\n");
  b.read_now();
  CHECK(b.charging());
  CHECK(b.plugged());
}

TEST_CASE("lock: dot count is bounded") {
  CHECK(lock_dot_count(0) == 0);
  CHECK(lock_dot_count(5) == 5);
  CHECK(lock_dot_count(1000) == 24);
}

TEST_CASE("config: GUI overrides round-trip through state.toml") {
  Config c;
  c.accent = "#cba6f7";
  c.radius = 12;
  c.opacity = 0.8f;
  c.ws_style = "pills";
  c.bar_scale = 1.2f;
  c.hidden_modules = {"clock", "battery"};
  c.gui_keys = {"accent", "radius", "opacity", "ws_style", "bar_scale", "hidden_modules"};
  std::string txt = serialize_state(c, false);
  Config back;
  bool dnd = true;
  std::string err;
  REQUIRE(parse_state(txt, back, dnd, err));
  CHECK(back.accent == "#cba6f7");
  CHECK(back.radius == doctest::Approx(12));
  CHECK(back.opacity == doctest::Approx(0.8f));
  CHECK(back.ws_style == "pills");
  CHECK(back.bar_scale == doctest::Approx(1.2f));
  CHECK(back.module_hidden("clock"));
  CHECK(back.module_hidden("battery"));
  CHECK_FALSE(back.module_hidden("volume"));
}

TEST_CASE("config: apply_theme_overrides changes accent, radius and opacity") {
  Theme th;
  Config c;
  c.accent = "#ff0000";
  c.radius = 20;
  c.opacity = 0.5f;
  apply_theme_overrides(th, c);
  CHECK(th.accent.r == doctest::Approx(1.0f));
  CHECK(th.accent.g == doctest::Approx(0.0f));
  CHECK(th.radius == doctest::Approx(20));
  CHECK(th.bg.a == doctest::Approx(0.5f));
}

TEST_CASE("apps: launcher categories come from XDG Categories") {
  AppEntry a;
  a.categories = "Utility;TextEditor;Development;";
  CHECK(Apps::category_of(a) == "Development");
  a.categories = "Network;WebBrowser;";
  CHECK(Apps::category_of(a) == "Internet");
  a.categories = "Game;ActionGame;";
  CHECK(Apps::category_of(a) == "Games");
  a.categories = "";
  CHECK(Apps::category_of(a) == "Other");
}

TEST_CASE("niri: event stream state machine") {
  EventLoop loop;
  Niri n(loop);
  n.enable_test_mode();
  n.handle_event_line(R"({"WorkspacesChanged":{"workspaces":[
    {"id":11,"idx":1,"name":null,"output":"A","is_urgent":false,"is_active":true,"is_focused":true,"active_window_id":5},
    {"id":12,"idx":2,"name":null,"output":"A","is_urgent":false,"is_active":false,"is_focused":false,"active_window_id":null},
    {"id":21,"idx":1,"name":null,"output":"B","is_urgent":false,"is_active":true,"is_focused":false,"active_window_id":null}]}})");
  n.handle_event_line(R"({"WindowsChanged":{"windows":[
    {"id":5,"title":"term","app_id":"foot","workspace_id":11,"is_focused":true},
    {"id":6,"title":"web","app_id":"firefox","workspace_id":12,"is_focused":false}]}})");
  REQUIRE(n.workspaces().size() == 3);
  CHECK(n.per_output_workspaces());
  CHECK(n.active_title() == "term");
  CHECK(n.active_class() == "foot");
  CHECK(n.active_workspace("A") == 1);
  CHECK(n.active_workspace("B") == 1);
  CHECK(n.clients().size() == 2);
  n.handle_event_line(R"({"WorkspaceActivated":{"id":12,"focused":true}})");
  CHECK(n.active_workspace("A") == 2);
  n.handle_event_line(R"({"WindowFocusChanged":{"id":6}})");
  CHECK(n.active_title() == "web");
  n.handle_event_line(R"({"WindowClosed":{"id":6}})");
  CHECK(n.clients().size() == 1);
  n.handle_event_line(R"({"WindowFocusChanged":{"id":null}})");
  CHECK(n.active_title().empty());
  n.handle_event_line("not json");           // must not throw
  n.handle_event_line(R"({"SomethingNew":{}})");  // unknown events ignored
  CHECK(n.workspaces().size() == 3);
}

TEST_CASE("niricfg: schema, render and parse round trip") {
  // nothing set -> nothing written: the user's config.kdl stays in charge
  auto empty = niri_render({});
  CHECK(empty.find("layout") == std::string::npos);
  CHECK(empty.find("input") == std::string::npos);
  CHECK(empty.find("animations") == std::string::npos);
  // only touched keys appear
  auto one = niri_render({{"gaps", "12"}});
  CHECK(one.find("gaps 12") != std::string::npos);
  CHECK(one.find("focus-ring") == std::string::npos);
  CHECK(one.find("touchpad") == std::string::npos);
  CHECK(niri_render({{"no_csd", "false"}}).find("prefer-no-csd false") != std::string::npos);
  NiriValues d;
  d["gaps"] = "24";
  d["no_csd"] = "true";
  d["ring_on"] = "false";
  d["ring_active"] = "#ff8800";
  auto t2 = niri_render(d);
  CHECK(t2.find("gaps 24") != std::string::npos);
  CHECK(t2.find("prefer-no-csd") != std::string::npos);
  CHECK(t2.find("focus-ring {") != std::string::npos);
  CHECK(t2.find("        off\n") != std::string::npos);
  auto back = niri_parse(t2);
  CHECK(back["gaps"] == "24");
  CHECK(back["ring_active"] == "#ff8800");
  // invalid values never reach the file
  NiriValues bad = {{"gaps", "999"}, {"ring_active", "red; }}\" evil"}, {"center_focused", "sideways"}};
  auto t3 = niri_render(bad);
  CHECK(t3.find("999") == std::string::npos);
  CHECK(t3.find("evil") == std::string::npos);
  CHECK(t3.find("sideways") == std::string::npos);
  // balanced braces in every render
  CHECK(std::count(t3.begin(), t3.end(), '{') == std::count(t3.begin(), t3.end(), '}'));
}

TEST_CASE("niricfg: apply / validate / backup / rollback / restore / include") {
  char tmpl[] = "/tmp/ps-niricfg-XXXXXX";
  std::string root = mkdtemp(tmpl);
  std::string cfg = root + "/niri", bk = root + "/bk";
  mkdir(cfg.c_str(), 0755);
  NiriConfigStore st(cfg, bk, std::string(getenv("PS_SRC") ? getenv("PS_SRC") : ".") + "/tools/fake_niri_bin.sh");
  // 1) first apply: validated and written, no previous file => no backup
  auto r = st.apply({{"gaps", "20"}});
  REQUIRE(r.ok);
  CHECK(r.validated);
  CHECK(r.backup.empty());
  CHECK(st.load()["gaps"] == "20");
  // 2) second apply makes a backup of the first
  r = st.apply({{"gaps", "30"}});
  REQUIRE(r.ok);
  CHECK_FALSE(r.backup.empty());
  CHECK(st.load()["gaps"] == "30");
  // 3) out of range / unknown rejected, file untouched
  CHECK_FALSE(st.apply({{"gaps", "500"}}).ok);
  CHECK_FALSE(st.apply({{"nonsense", "1"}}).ok);
  CHECK(st.load()["gaps"] == "30");
  // 4) niri reload failed -> rollback restores the previous values
  CHECK(st.pending());
  CHECK(st.rollback());
  CHECK(st.load()["gaps"] == "20");
  CHECK_FALSE(st.pending());
  // 5) restore from a backup
  auto names = st.backups();
  REQUIRE_FALSE(names.empty());
  std::string err;
  CHECK_FALSE(st.restore("../../etc/passwd", &err));
  CHECK(st.restore(names.front(), &err));
  // 6) missing validator: nothing written
  NiriConfigStore nov(cfg, bk, "/nonexistent/niri-bin");
  auto nr = nov.apply({{"gaps", "5"}});
  CHECK_FALSE(nr.ok);
  CHECK(nr.error.find("cannot validate") != std::string::npos);
  CHECK(st.load()["gaps"] != "5");
  // 7) include: never touches config.kdl until asked; backs it up first; idempotent; keeps user content byte for byte
  CHECK(st.include_state() == NiriConfigStore::Include::NoConfig);
  const std::string mine = "// my config\ninput { keyboard { xkb { layout \"us\" } } }\n";
  write_file_atomic(cfg + "/config.kdl", mine);
  CHECK(st.include_state() == NiriConfigStore::Include::Missing);
  CHECK(st.enable_include(&err));
  CHECK(st.include_state() == NiriConfigStore::Include::Present);
  std::string after;
  read_file(cfg + "/config.kdl", after);
  CHECK(after.rfind(mine, 0) == 0);
  CHECK(st.enable_include(&err));
  std::string again;
  read_file(cfg + "/config.kdl", again);
  CHECK(again == after);
  // 8) only touched keys persist; reset_all forgets them
  CHECK(st.load_explicit().count("gaps") == 1);
  CHECK(st.load_explicit().count("ring_width") == 0);
  CHECK(st.reset_all().ok);
  CHECK(st.load_explicit().empty());
  CHECK(st.load()["gaps"] == "16");
  std::string rm = "rm -rf " + root;
  (void)!system(rm.c_str());
}

TEST_CASE("niricfg: per-output settings") {
  NiriValues v = {{"out.eDP-1.mode", "1920x1080@60.000"}, {"out.eDP-1.scale", "1.5"}, {"out.eDP-1.transform", "90"}};
  auto t = niri_render(v);
  CHECK(t.find("output \"eDP-1\" {") != std::string::npos);
  CHECK(t.find("mode \"1920x1080@60.000\"") != std::string::npos);
  CHECK(t.find("scale 1.5") != std::string::npos);
  CHECK(t.find("transform \"90\"") != std::string::npos);
  auto back = niri_parse(t);
  CHECK(back["out.eDP-1.scale"] == "1.5");
  // hostile names / values never reach the KDL
  NiriValues bad = {{"out.x\" { evil.mode", "1920x1080"}, {"out.eDP-1.scale", "9"}, {"out.eDP-1.mode", "1920x1080\"; evil"}, {"out.eDP-1.transform", "sideways"}};
  auto b = niri_render(bad);
  CHECK(b.find("evil") == std::string::npos);
  CHECK(b.find("output \"") == std::string::npos);
  std::string why;
  CHECK_FALSE(niri_check_out_key("gaps", "1", why));
  CHECK(niri_check_out_key("out.A.scale", "9", why));
  CHECK_FALSE(why.empty());
}

TEST_CASE("scale: 0..100 percent mapping is safe and monotonic") {
  for (ScaleRange r : {kBarScaleRange, kPanelScaleRange, kFontScaleRange}) {
    CHECK(scale_from_pct(0, r) == doctest::Approx(r.lo));
    CHECK(scale_from_pct(50, r) == doctest::Approx(1.0));
    CHECK(scale_from_pct(100, r) == doctest::Approx(r.hi));
    CHECK(scale_from_pct(-40, r) == doctest::Approx(r.lo));   // out of range input is clamped
    CHECK(scale_from_pct(900, r) == doctest::Approx(r.hi));
    CHECK(scale_from_pct(0, r) > 0.5f);                        // 0 % never means a zero-size UI
    float prev = -1;
    for (int p = 0; p <= 100; ++p) {
      float s = scale_from_pct(float(p), r);
      CHECK(s > prev);
      prev = s;
      CHECK(std::lround(pct_from_scale(s, r)) == p);           // slider, buttons and label agree
    }
    CHECK(scale_clamp(0.f, r) == doctest::Approx(r.lo));       // a hand-edited 0.0 in the config is lifted to the minimum
    CHECK(scale_clamp(-3.f, r) == doctest::Approx(r.lo));
    CHECK(scale_clamp(std::nanf(""), r) == doctest::Approx(1.0));
  }
}
