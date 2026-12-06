// SPDX-License-Identifier: MIT
#include "modules/launcher.hpp"

#include <xkbcommon/xkbcommon-keysyms.h>

#include <algorithm>

#include "wlr-layer-shell-unstable-v1-client-protocol.h"

namespace ps {

static constexpr int kRows = 7;

void Launcher::open() {
  if (is_open()) return;
  sh_.close_panel();
  const Theme& th = sh_.theme;
  if (sh_.apps.list().empty()) {
    sh_.apps.reload(sh_.cfg.launcher_extra_dirs);
    sh_.apps.load_usage(sh_.paths.user_data + "/usage.txt");
  }
  Output* out = sh_.dpy.outputs.empty() ? nullptr : sh_.dpy.outputs.front().get();
  // Prefer the output of the focused monitor if Hyprland tells us which one it is.

  // click-away catcher
  catcher_ = std::make_unique<Surface>(sh_.dpy, &sh_.theme);
  SurfaceSpec cs;
  cs.ns = "pokeshell-launcher-catcher";
  cs.layer = ZWLR_LAYER_SHELL_V1_LAYER_TOP;
  cs.anchor = ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
              ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
  cs.exclusive = -1;
  cs.pixel_catcher = true;
  cs.catcher_alpha = th.dark ? 0x40000000u : 0x28000000u;
  cs.output = out;
  catcher_->on_raw_pointer = [this](const PtrEvent& e) {
    if (e.type == PtrEvent::Press) sh_.loop.defer([this] { close(); });
  };
  catcher_->create(cs);

  auto root = std::make_unique<Box>(false, 8);
  root->set_pad(16, 14);
  root->bg = th.bg.with_alpha(std::max(th.bg.a, 0.96f));
  root->border = th.border.with_alpha(std::min(1.f, th.border.a * 1.6f));
  root->radius = th.radius + 4;
  root->stretch = true;

  auto head = std::make_unique<Box>(true, 12);
  head->add(std::make_unique<IconW>(Icon::Search, 20, th.text_dim));
  auto field = std::make_unique<TextField>();
  field->placeholder = "Search apps…   (> runs a command)";
  field->style = TextStyle{17, 500};
  field->color = th.text;
  field->dim = th.text_dim;
  field->caret = th.accent;
  field->flex = 1;
  field_ = head->add(std::move(field));
  field_->on_change = [this](const std::string& t) { set_query(t); };
  field_->on_submit = [this] { launch_selected(); };
  root->adopt(std::move(head));

  struct Sep : Widget {
    Color c;
    Size measure(Painter&) override { return {10, 1}; }
    void draw_self(Painter& p) override { p.fill_rrect(rect, 0, c); }
  };
  auto sep = std::make_unique<Sep>();
  sep->c = th.border;
  root->adopt(std::move(sep));

  list_ = root->add(std::make_unique<Box>(false, 2));
  list_->stretch = true;
  hint_ = root->add(std::make_unique<Label>("↑↓ navigate     ⏎ launch     esc close", TextStyle{11, 500}, th.text_dim));

  card_ = std::make_unique<Surface>(sh_.dpy, &sh_.theme);
  card_->set_root(std::move(root));
  SurfaceSpec s;
  s.ns = "pokeshell-launcher";
  s.layer = ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY;
  s.anchor = 0;  // centred
  s.w = 580;
  s.fit_h = true;
  s.keyboard = ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE;
  s.output = out;
  card_->on_key = [this](const KeyEvent& e) {
    switch (e.sym) {
      case XKB_KEY_Escape: sh_.loop.defer([this] { close(); }); return true;
      case XKB_KEY_Down: case XKB_KEY_Tab: move_selection(1); return true;
      case XKB_KEY_Up: case XKB_KEY_ISO_Left_Tab: move_selection(-1); return true;
      case XKB_KEY_n: if (e.ctrl) { move_selection(1); return true; } break;
      case XKB_KEY_p: if (e.ctrl) { move_selection(-1); return true; } break;
      case XKB_KEY_j: if (e.ctrl) { move_selection(1); return true; } break;
      case XKB_KEY_k: if (e.ctrl) { move_selection(-1); return true; } break;
      default: break;
    }
    return false;
  };
  card_->on_mapped = [this] {
    if (sh_.cfg.blur) card_->set_blur_rounded({0, 0, float(card_->lw()), float(card_->lh())}, sh_.theme.radius + 4);
  };
  card_->create(s);
  set_query("");
}

void Launcher::close() {
  if (!card_ && !catcher_) return;
  field_ = nullptr;
  list_ = nullptr;
  hint_ = nullptr;
  card_.reset();
  catcher_.reset();
  results_.clear();
  sh_.apps.save_usage(sh_.paths.user_data + "/usage.txt");
}

void Launcher::set_query(const std::string& q) {
  query_ = q;
  shell_cmd_ = !q.empty() && q[0] == '>';
  results_ = shell_cmd_ ? std::vector<size_t>{} : sh_.apps.search(q, kRows * 3);
  sel_ = 0;
  if (field_ && field_->text() != q) field_->set_text(q);
  rebuild_rows();
}

void Launcher::move_selection(int d) {
  int n = int(std::min<size_t>(results_.size(), size_t(kRows)));
  if (n == 0) return;
  sel_ = (sel_ + d + n) % n;
  rebuild_rows();
}

void Launcher::rebuild_rows() {
  if (!list_) return;
  const Theme& th = sh_.theme;
  list_->clear_kids();
  const size_t n = std::min<size_t>(results_.size(), size_t(kRows));
  if (shell_cmd_) {
    auto r = std::make_unique<Box>(true, 12);
    r->set_pad(12, 10);
    r->bg = th.accent.with_alpha(0.16f);
    r->radius = th.radius_small + 2;
    r->add(std::make_unique<IconW>(Icon::Play, 16, th.accent));
    r->add(std::make_unique<Label>("Run  " + trim(query_.substr(1)), TextStyle{14, 500}, th.text));
    list_->adopt(std::move(r));
  } else if (n == 0) {
    auto l = std::make_unique<Label>(query_.empty() ? "No applications found" : "No match for “" + query_ + "”", TextStyle{13, 500}, th.text_dim);
    auto r = std::make_unique<Box>(true, 0);
    r->set_pad(12, 14);
    r->adopt(std::move(l));
    list_->adopt(std::move(r));
  }
  for (size_t i = 0; i < n; ++i) {
    const AppEntry& a = sh_.apps.list()[results_[i]];
    auto b = std::make_unique<Button>(true, 12);
    b->set_pad(10, 7);
    b->radius = th.radius_small + 2;
    b->hover_bg = th.text.with_alpha(0.07f);
    b->active = int(i) == sel_;
    b->active_bg = th.accent.with_alpha(0.20f);
    b->add(std::make_unique<AppIconW>(sh_, a.icon, a.name, 30));
    auto col = std::make_unique<Box>(false, 1);
    col->flex = 1;
    col->cross_start = true;
    col->add(std::make_unique<Label>(a.name, TextStyle{14, 600}, th.text))->max_w = 400;
    std::string sub = !a.generic.empty() ? a.generic : a.comment;
    if (!sub.empty()) col->add(std::make_unique<Label>(sub, TextStyle{11, 500}, th.text_dim))->max_w = 400;
    b->adopt(std::move(col));
    if (int(i) == sel_) b->add(std::make_unique<IconW>(Icon::Chevron, 14, th.accent));
    b->on_click = [this, i] {
      sel_ = int(i);
      launch_selected();
    };
    list_->adopt(std::move(b));
  }
  if (hint_) hint_->visible = true;
  if (card_) card_->request_layout();
}

void Launcher::launch_selected() {
  if (shell_cmd_) {
    std::string cmd = trim(query_.substr(1));
    if (!cmd.empty()) Apps::spawn_shell("exec " + cmd);
    sh_.loop.defer([this] { close(); });
    return;
  }
  if (results_.empty() || sel_ >= int(results_.size())) return;
  const AppEntry a = sh_.apps.list()[results_[size_t(sel_)]];
  sh_.apps.bump_usage(a.id);
  if (!Apps::launch(a, sh_.cfg.terminal)) LOGW("launcher", "failed to start %s (%s)", a.name.c_str(), a.exec.c_str());
  sh_.loop.defer([this] { close(); });
}

}  // namespace ps
