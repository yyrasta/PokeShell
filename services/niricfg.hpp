// SPDX-License-Identifier: MIT
// Managed niri configuration. PokeShell never rewrites the user's config.kdl. It owns ONE file, pokeshell.kdl, that
// config.kdl pulls in with `include "pokeshell.kdl"` (added only on explicit request, after a backup).
//
// Transaction: schema check -> render -> `niri validate` on the candidate -> backup -> atomic rename. niri live-reloads
// on save; if it reports ConfigLoaded{failed:true} the shell calls rollback() and the previous file is restored.
// The values themselves live in the file as `// ps:key=value` header lines, so the file is its own source of truth.
#pragma once
#include <map>
#include <string>
#include <vector>

namespace ps {

struct NiriField {
  const char* key;
  const char* group;   // UI grouping
  const char* label;
  enum Kind { Bool, Int, Float, Enum, Color } kind;
  const char* def;
  double min, max;
  const char* choices;  // Enum: comma separated
  const char* note;     // shown under the control (limitations)
};

using NiriValues = std::map<std::string, std::string>;

// Per-output settings share the same map under keys "out.<OUTPUT>.mode|scale|transform" (mode "1920x1080@60.000",
// scale "1.5", transform normal|90|180|270|flipped...). Returns false when `key` is not an output key at all;
// otherwise true with `why` empty (valid) or filled (reason it is not).
bool niri_check_out_key(const std::string& key, const std::string& value, std::string& why);

const std::vector<NiriField>& niri_schema();
NiriValues niri_defaults();
// Returns "" when v[key] is valid for the field, else a human readable reason.
std::string niri_check_value(const NiriField& f, const std::string& v);
std::string niri_render(const NiriValues& v);                 // KDL text including the `// ps:` header
NiriValues niri_parse(const std::string& kdl_text);           // reads the header back; unknown/invalid keys dropped

struct NiriApplyResult {
  bool ok = false;
  std::string error, backup;
  bool validated = false;
};

class NiriConfigStore {
 public:
  // cfg_dir: ~/.config/niri, backup_dir: ~/.local/state/pokeshell/backups, niri_bin: "niri" or an override.
  NiriConfigStore(std::string cfg_dir, std::string backup_dir, std::string niri_bin)
      : cfg_dir_(std::move(cfg_dir)), backup_dir_(std::move(backup_dir)), niri_(std::move(niri_bin)) {}

  std::string managed_path() const { return cfg_dir_ + "/pokeshell.kdl"; }
  std::string main_path() const { return cfg_dir_ + "/config.kdl"; }
  NiriValues load() const;           // defaults overlaid by the explicit values (what the UI shows)
  NiriValues load_explicit() const;  // only what the user changed through PokeShell
  NiriApplyResult reset_all();       // forget every override: config.kdl is back in charge
  NiriApplyResult apply(const NiriValues& v);
  bool pending() const { return pending_; }
  void confirm() { pending_ = false; }          // niri accepted the reload
  bool rollback(std::string* err = nullptr);  // restore the backup taken by the last apply()
  std::vector<std::string> backups() const;   // newest first
  bool restore(const std::string& name, std::string* err);

  enum class Include { NoConfig, Missing, Present };
  Include include_state() const;
  bool enable_include(std::string* err);  // backs up config.kdl, appends the include line

  // Runs `niri validate -c <file>`. Returns 1 ok, 0 invalid (err filled), -1 validator unavailable.
  int validate_file(const std::string& path, std::string& err) const;

 private:
  std::string stamp_backup(const std::string& src, const std::string& prefix) const;
  void prune() const;
  std::string cfg_dir_, backup_dir_, niri_;
  bool had_previous_ = false;
  std::string last_backup_;
  bool pending_ = false;
};

}  // namespace ps
