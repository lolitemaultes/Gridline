// Gridline — settings store (ST-01). One versioned JSON file in the XDG config
// directory; typed accessors with registered defaults.
#pragma once
#include <map>
#include <string>
#include <vector>
#include "Json.h"

namespace gl {

class Settings {
 public:
  static constexpr int kVersion = 1;

  Settings();  // registers defaults (see Settings.cpp)

  // $GRIDLINE_CONFIG_HOME/gridline/settings.json, else $XDG_CONFIG_HOME/gridline/..., else ~/.config/gridline/....
  static std::string defaultPath();
  // Missing file is not an error (defaults stay). Unknown keys are kept.
  bool load(const std::string& path, std::string* err = nullptr);
  bool save(const std::string& path, std::string* err = nullptr) const;  // atomic

  bool getBool(const std::string& key) const;
  double getNumber(const std::string& key) const;
  std::string getString(const std::string& key) const;
  // Setters reject keys without a registered default of the same type.
  bool set(const std::string& key, bool v);
  bool set(const std::string& key, double v);
  bool set(const std::string& key, int v) { return set(key, static_cast<double>(v)); }
  bool set(const std::string& key, const std::string& v);
  bool set(const std::string& key, const char* v) { return set(key, std::string(v)); }
  void resetToDefaults() { values_ = defaults_; }
  // A different default for a registered number (K-75: the system's sensible value, e.g. on
  // ChromeOS). The current value follows when it was still the old default. False for unknown keys.
  bool setDefault(const std::string& key, double v);
  // Every registered key in order (K-281: the assistant tools list them), and a key's default /
  // current value (nullptr for unknown keys).
  std::vector<std::string> keys() const;
  const Json* defaultValue(const std::string& key) const;
  const Json* value(const std::string& key) const;
  // K-532 (f): load() found the file damaged (not valid JSON). It keeps a copy beside it
  // ("settings.json.damaged-<YYYYMMDD-HHMMSS>", byte for byte; damagedCopy(), "" when none could be
  // written) and refuses to save over the file until damageNoticeShown() (the person has been told);
  // with no copy the file is never saved over this session.
  // K-533: the same for a file written by a newer Gridline ("settings.json.newer-<YYYYMMDD-HHMMSS>";
  // damagedCopy() holds that copy).
  bool damaged() const { return damaged_; }
  bool newer() const { return newer_; }
  const std::string& damagedCopy() const { return damagedCopy_; }
  void damageNoticeShown();

 private:
  const Json* lookup(const std::string& key, Json::Type t) const;
  std::map<std::string, Json> defaults_;
  std::map<std::string, Json> values_;
  bool damaged_ = false, newer_ = false;
  std::string damagedCopy_, heldPath_;
};

}  // namespace gl
