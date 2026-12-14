// SPDX-License-Identifier: MIT
#include "services/audio.hpp"

#include <sys/eventfd.h>

#include <algorithm>

#ifdef PS_HAVE_PULSE
#include <pulse/pulseaudio.h>
#endif

namespace ps {

#ifdef PS_HAVE_PULSE
struct Audio::Impl {
  pa_threaded_mainloop* ml = nullptr;
  pa_context* ctx = nullptr;
  int efd = -1;
  std::mutex m;
  // shared with the pulse thread (guarded by m)
  float volume = 0;
  bool muted = false, ready = false, dirty = false;
  pa_cvolume cv{};
  std::string sink;
  bool have_sink = false;
  // input side + device lists
  float in_volume = 0;
  bool in_muted = false, have_source = false;
  pa_cvolume in_cv{};
  std::string source, def_sink, def_source;
  std::vector<AudioDevice> sinks, sources;

  void post() {
    dirty = true;
    uint64_t one = 1;
    (void)!write(efd, &one, sizeof one);
  }
  static void sink_info(pa_context*, const pa_sink_info* i, int eol, void* u) {
    auto* s = static_cast<Impl*>(u);
    if (eol || !i) return;
    std::lock_guard<std::mutex> g(s->m);
    s->cv = i->volume;
    s->volume = float(pa_cvolume_avg(&i->volume)) / float(PA_VOLUME_NORM);
    s->muted = i->mute;
    s->sink = i->name;
    s->have_sink = true;
    s->ready = true;
    s->post();
  }
  static void source_info(pa_context*, const pa_source_info* i, int eol, void* u) {
    auto* s = static_cast<Impl*>(u);
    if (eol || !i) return;
    std::lock_guard<std::mutex> g(s->m);
    s->in_cv = i->volume;
    s->in_volume = float(pa_cvolume_avg(&i->volume)) / float(PA_VOLUME_NORM);
    s->in_muted = i->mute;
    s->source = i->name;
    s->have_source = true;
    s->post();
  }
  static void sink_list(pa_context*, const pa_sink_info* i, int eol, void* u) {
    auto* s = static_cast<Impl*>(u);
    std::lock_guard<std::mutex> g(s->m);
    if (eol) {
      s->post();
      return;
    }
    if (i) s->sinks.push_back({i->name, i->description ? i->description : i->name, s->def_sink == i->name});
  }
  static void source_list(pa_context*, const pa_source_info* i, int eol, void* u) {
    auto* s = static_cast<Impl*>(u);
    std::lock_guard<std::mutex> g(s->m);
    if (eol) {
      s->post();
      return;
    }
    if (i && i->monitor_of_sink == PA_INVALID_INDEX) s->sources.push_back({i->name, i->description ? i->description : i->name, s->def_source == i->name});
  }
  static void server_info(pa_context* c, const pa_server_info* i, void* u) {
    auto* s = static_cast<Impl*>(u);
    if (!i) return;
    {
      std::lock_guard<std::mutex> g(s->m);
      s->def_sink = i->default_sink_name ? i->default_sink_name : "";
      s->def_source = i->default_source_name ? i->default_source_name : "";
      s->sinks.clear();
      s->sources.clear();
    }
    if (i->default_sink_name) pa_operation_unref(pa_context_get_sink_info_by_name(c, i->default_sink_name, sink_info, s));
    if (i->default_source_name) pa_operation_unref(pa_context_get_source_info_by_name(c, i->default_source_name, source_info, s));
    pa_operation_unref(pa_context_get_sink_info_list(c, sink_list, s));
    pa_operation_unref(pa_context_get_source_info_list(c, source_list, s));
  }
  static void subscribe_cb(pa_context* c, pa_subscription_event_type_t t, uint32_t, void* u) {
    auto f = t & PA_SUBSCRIPTION_EVENT_FACILITY_MASK;
    if (f == PA_SUBSCRIPTION_EVENT_SINK || f == PA_SUBSCRIPTION_EVENT_SOURCE || f == PA_SUBSCRIPTION_EVENT_SERVER)
      pa_operation_unref(pa_context_get_server_info(c, server_info, u));
  }
  static void state_cb(pa_context* c, void* u) {
    auto* s = static_cast<Impl*>(u);
    if (pa_context_get_state(c) == PA_CONTEXT_READY) {
      pa_context_set_subscribe_callback(c, subscribe_cb, s);
      pa_operation_unref(pa_context_subscribe(c, pa_subscription_mask_t(PA_SUBSCRIPTION_MASK_SINK | PA_SUBSCRIPTION_MASK_SOURCE | PA_SUBSCRIPTION_MASK_SERVER), nullptr, nullptr));
      pa_operation_unref(pa_context_get_server_info(c, server_info, s));
    }
  }
};

bool Audio::start() {
  impl_ = new Impl;
  impl_->efd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
  efd_.reset(impl_->efd);
  impl_->ml = pa_threaded_mainloop_new();
  if (!impl_->ml) return false;
  pa_proplist* pl = pa_proplist_new();
  pa_proplist_sets(pl, PA_PROP_APPLICATION_NAME, "PokeShell");
  impl_->ctx = pa_context_new_with_proplist(pa_threaded_mainloop_get_api(impl_->ml), "PokeShell", pl);
  pa_proplist_free(pl);
  pa_context_set_state_callback(impl_->ctx, Impl::state_cb, impl_);
  if (pa_context_connect(impl_->ctx, nullptr, PA_CONTEXT_NOFAIL, nullptr) < 0) {
    LOGW("audio", "no pulse/pipewire-pulse server");
    return false;
  }
  pa_threaded_mainloop_start(impl_->ml);
  loop_.add_fd(efd_.get(), EPOLLIN, [this](uint32_t) { drain(); });
  return true;
}

void Audio::drain() {
  uint64_t n;
  (void)!read(efd_.get(), &n, sizeof n);
  float v, iv;
  bool m, r, im, hi;
  std::vector<AudioDevice> sk, sr;
  {
    std::lock_guard<std::mutex> g(impl_->m);
    v = impl_->volume;
    m = impl_->muted;
    r = impl_->ready;
    iv = impl_->in_volume;
    im = impl_->in_muted;
    hi = impl_->have_source;
    sk = impl_->sinks;
    sr = impl_->sources;
    impl_->dirty = false;
  }
  auto same = [](const std::vector<AudioDevice>& a, const std::vector<AudioDevice>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
      if (a[i].name != b[i].name || a[i].is_default != b[i].is_default) return false;
    return true;
  };
  bool diff = v != volume_ || m != muted_ || r != ready_ || iv != in_volume_ || im != in_muted_ || hi != have_in_ || !same(sk, sinks_) || !same(sr, sources_);
  in_volume_ = iv;
  in_muted_ = im;
  have_in_ = hi;
  // the pulse thread clears the lists on every server event and refills them; ignore a half-built (empty) snapshot
  if (!sk.empty()) sinks_ = std::move(sk);
  if (!sr.empty()) sources_ = std::move(sr);
  volume_ = v;
  muted_ = m;
  ready_ = r;
  if (diff) changed.emit();
}

void Audio::set_volume(float v) {
  if (!impl_ || !ready_) return;
  v = std::clamp(v, 0.f, 1.5f);
  pa_threaded_mainloop_lock(impl_->ml);
  pa_cvolume cv;
  {
    std::lock_guard<std::mutex> g(impl_->m);
    cv = impl_->cv;
    if (!impl_->have_sink) {
      pa_threaded_mainloop_unlock(impl_->ml);
      return;
    }
  }
  pa_cvolume_set(&cv, cv.channels ? cv.channels : 2, pa_volume_t(v * float(PA_VOLUME_NORM)));
  std::string sink;
  {
    std::lock_guard<std::mutex> g(impl_->m);
    sink = impl_->sink;
  }
  pa_operation_unref(pa_context_set_sink_volume_by_name(impl_->ctx, sink.c_str(), &cv, nullptr, nullptr));
  pa_threaded_mainloop_unlock(impl_->ml);
  volume_ = v;
  user_changed.emit();
  changed.emit();
}

void Audio::set_in_volume(float v) {
  if (!impl_ || !have_in_) return;
  v = std::clamp(v, 0.f, 1.f);
  pa_threaded_mainloop_lock(impl_->ml);
  pa_cvolume cv;
  std::string src;
  {
    std::lock_guard<std::mutex> g(impl_->m);
    cv = impl_->in_cv;
    src = impl_->source;
  }
  pa_cvolume_set(&cv, cv.channels ? cv.channels : 1, pa_volume_t(v * float(PA_VOLUME_NORM)));
  pa_operation_unref(pa_context_set_source_volume_by_name(impl_->ctx, src.c_str(), &cv, nullptr, nullptr));
  pa_threaded_mainloop_unlock(impl_->ml);
  in_volume_ = v;
  changed.emit();
}

void Audio::toggle_in_mute() {
  if (!impl_ || !have_in_) return;
  pa_threaded_mainloop_lock(impl_->ml);
  std::string src;
  {
    std::lock_guard<std::mutex> g(impl_->m);
    src = impl_->source;
  }
  pa_operation_unref(pa_context_set_source_mute_by_name(impl_->ctx, src.c_str(), !in_muted_, nullptr, nullptr));
  pa_threaded_mainloop_unlock(impl_->ml);
  in_muted_ = !in_muted_;
  changed.emit();
}

void Audio::set_default_sink(const std::string& name) {
  if (!impl_ || !ready_) return;
  pa_threaded_mainloop_lock(impl_->ml);
  pa_operation_unref(pa_context_set_default_sink(impl_->ctx, name.c_str(), nullptr, nullptr));
  pa_threaded_mainloop_unlock(impl_->ml);
}

void Audio::set_default_source(const std::string& name) {
  if (!impl_ || !ready_) return;
  pa_threaded_mainloop_lock(impl_->ml);
  pa_operation_unref(pa_context_set_default_source(impl_->ctx, name.c_str(), nullptr, nullptr));
  pa_threaded_mainloop_unlock(impl_->ml);
}

void Audio::toggle_mute() {
  if (!impl_ || !ready_) return;
  pa_threaded_mainloop_lock(impl_->ml);
  std::string sink;
  {
    std::lock_guard<std::mutex> g(impl_->m);
    sink = impl_->sink;
  }
  pa_operation_unref(pa_context_set_sink_mute_by_name(impl_->ctx, sink.c_str(), !muted_, nullptr, nullptr));
  pa_threaded_mainloop_unlock(impl_->ml);
  muted_ = !muted_;
  user_changed.emit();
  changed.emit();
}

Audio::~Audio() {
  if (!impl_) return;
  if (efd_) loop_.remove_fd(efd_.get());
  if (impl_->ml) {
    pa_threaded_mainloop_lock(impl_->ml);
    if (impl_->ctx) {
      pa_context_disconnect(impl_->ctx);
      pa_context_unref(impl_->ctx);
    }
    pa_threaded_mainloop_unlock(impl_->ml);
    pa_threaded_mainloop_stop(impl_->ml);
    pa_threaded_mainloop_free(impl_->ml);
  }
  delete impl_;
}
#else
struct Audio::Impl {};
bool Audio::start() { return false; }
void Audio::drain() {}
void Audio::set_volume(float) {}
void Audio::toggle_mute() {}
void Audio::set_in_volume(float) {}
void Audio::toggle_in_mute() {}
void Audio::set_default_sink(const std::string&) {}
void Audio::set_default_source(const std::string&) {}
Audio::~Audio() {}
#endif

}  // namespace ps
