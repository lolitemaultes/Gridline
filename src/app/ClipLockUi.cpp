// Gridline — K-581: a locked playlist track in the interface (see ClipLockUi.h).
#include "ClipLockUi.h"
#include "App.h"
#include "ToastText.h"
#include "../core/I18n.h"

namespace gl::cliplockui {

void install(App& a) {
  App* ap = &a;
  a.doc.onLocked = [ap](const std::string& track, const std::string& kept) {
    if (!kept.empty()) {  // a pattern or a clip's channel: several deleted at once give one notice with the names
      const std::string head = i18n::tr("Not deleted, because a locked track uses it");
      for (Toast& t : ap->toasts)
        if (t.warning && t.english.rfind(head + ": ", 0) == 0 && t.until > ap->now) {
          t.until = ap->now + toast::lifetime(false);
          if ((t.english.substr(head.size()) + ",").find(" " + kept + ",") != std::string::npos) return;
          t.english += ", " + kept, t.text += ", " + kept;
          return;
        }
      ap->warn(head + ": " + kept);
      return;
    }
    const std::string text = "This track is locked: " + track;  // (App::notify translates up to the colon)
    for (Toast& t : ap->toasts)  // a drag asks every frame: one notice
      if (t.warning && t.english == text && t.until > ap->now) {
        t.until = ap->now + toast::lifetime(false);
        return;
      }
    ap->warn(text);
  };
}

bool placedElsewhere(App& a, const std::vector<ObjectId>& clips, const std::vector<int>& from, bool launched) {
  const Song& s = a.doc.song();
  std::vector<std::pair<int, int>> went;
  for (size_t i = 0; i < clips.size() && i < from.size(); ++i) {
    const Clip* c = from[i] >= 0 ? s.clip(clips[i]) : nullptr;
    if (c && std::find(went.begin(), went.end(), std::make_pair(from[i], c->track)) == went.end()) went.emplace_back(from[i], c->track);
  }
  if (went.empty()) return false;
  for (const auto& [locked, to] : went) {  // a card for each: a card shows one line of this kind whole
    char b[512];
    std::snprintf(b, sizeof b, launched ? i18n::tr("%s is locked: the recording went to the playlist, on %s") : i18n::tr("%s is locked: the recording went to %s"), playlistTrackName(s, static_cast<size_t>(locked)).c_str(),
                  playlistTrackName(s, static_cast<size_t>(to)).c_str());
    a.notify(b);
  }
  return true;
}

Rows::Rows(App& a, ObjectId clip) : a_(a), locked_(cliplock::locked(a.doc.song(), clip)) {
  if (!locked_) return;
  from_ = ImGui::GetCursorScreenPos();
  ImGui::BeginDisabled();
}

Rows::Rows(App& a, ObjectId clip, ImVec2 from, ImVec2 to) : Rows(a, clip) {
  box_ = true, from_ = from, to_ = to;
  if (!locked_) return;
  // Knobs, segments and graphs draw themselves without the disabled fade: here it is laid over everything drawn, evenly.
  ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha / std::max(0.01f, ImGui::GetStyle().DisabledAlpha));
  vtx_ = ImGui::GetWindowDrawList()->VtxBuffer.Size;
}

Rows::~Rows() {
  if (!locked_) return;
  if (box_) {
    ImGui::PopStyleVar();
    const float k = ImGui::GetStyle().DisabledAlpha;
    ImVector<ImDrawVert>& v = ImGui::GetWindowDrawList()->VtxBuffer;
    for (int i = vtx_; i < v.Size; ++i) {
      const ImU32 al = (v[i].col >> IM_COL32_A_SHIFT) & 0xFF;
      v[i].col = (v[i].col & ~IM_COL32_A_MASK) | (static_cast<ImU32>(static_cast<float>(al) * k + 0.5f) << IM_COL32_A_SHIFT);
    }
  }
  ImGui::EndDisabled();
  const ImVec2 m = ImGui::GetIO().MousePos;
  const bool over = box_ ? m.x >= from_.x && m.x < to_.x && m.y >= from_.y && m.y < to_.y : m.y >= from_.y && m.y < ImGui::GetCursorScreenPos().y;
  if (over && ImGui::IsWindowHovered()) a_.setHint(i18n::tr("Track locked"));
}

}  // namespace gl::cliplockui
