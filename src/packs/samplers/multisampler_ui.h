// Gridline: the Multisampler editor (gl.multisampler), 980 x 690 design (K-401 Option A). Included by
// samplers_ui.cpp inside its anonymous namespace, after the zone helpers (MsEd, commitMap, addFiles, zoneMenu,
// the SFZ view and the SoundFont patch list).
//   title band (wordmark; Add, From URL, Folder, SF2, SFZ, Auto-map, Drums, Clear, Factory at its right);
//   zones: where they come from (factory set, SoundFont patch, files), the zone list and the key x velocity
//     map (drag a zone to move it, its edges to resize, wheel to zoom, drop samples on the list or on a key,
//     right-click for the zone menu) with the keyboard under it that plays the channel;
//   the selected zone: Sample (the waveform with start, loop and end markers to drag, the loop mode, reverse,
//     root, tune, gain, pan, loop crossfade and key tracking), Mapping (keys, velocities, round-robin group,
//     choke group, the zone's own low-pass) and Envelope (the zone's own amp envelope or the program's);
//   voice (volume, velocity, transpose, fine, glide, play mode, voices, round robin, interpolation); the filter
//     with its response (the engine's state-variable filter at the cutoff; dashed: the mod envelope's peak);
//     the LFO with its shape; the amp and mod envelopes drawn with the engine's law (linear attack, hold,
//     exponential decay and release reaching -60 dB at the set time).
// An SFZ instrument plays as it is: the title band stays, the SFZ view takes the rest (sfz_ui.h).

namespace msui {

using dusk::Canvas;
using samplerui::noteName;

constexpr float kW = 980.0f, kH = 690.0f;

// Per-person view state (never in the plugin state, never synced or undone).
struct View {
  int tab = 0, scroll = 0;
  bool patches = false;  // a SoundFont's patch list in place of the map
};
std::map<uint64_t, View> gView;

std::string fmtSec(double s) {
  char b[24];
  if (s < 0.9995) std::snprintf(b, sizeof b, "%d ms", static_cast<int>(std::lround(s * 1000.0)));
  else std::snprintf(b, sizeof b, "%.2f s", s);
  return b;
}
std::string fmtHz(double hz) {
  char b[24];
  if (hz < 999.5) std::snprintf(b, sizeof b, "%d Hz", static_cast<int>(std::lround(hz)));
  else std::snprintf(b, sizeof b, "%.1f kHz", hz / 1000.0);
  return b;
}
std::string fmtPct(double v) { return std::to_string(static_cast<int>(std::lround(v * 100.0))) + "%"; }

// ---------------------------------------------------------------- zones card
void zonesCard(App& a, const PluginTarget& t, const Canvas& cv, const PluginState& st, ZoneMap& m, MsEd& ed, View& v) {
  const auto& C = cv.c;
  const auto& P = theme::pal();
  const ImU32 colSel = C.hot, colZone = theme::litRole(theme::role::kGraph);
  ImGuiIO& io = ImGui::GetIO();
  dusk::card(cv, 12, 48, 580, 312);
  const bool blank = st.data.find_first_not_of(" \t\r\n") == std::string::npos;
  const bool sf2 = !m.sf2Path.empty();
  char right[64];
  std::snprintf(right, sizeof right, "%s", i18n::plural(static_cast<long>(m.zones.size()), "%d zone", "%d zones").c_str());
  dusk::caption(cv, 22, 56, 560, "ZONES", right);
  // Where the zones come from.
  if (blank) {
    samplerui::line(cv, 22, 77, 90, "Factory set", C.textDim, 10.0f);
    duskx::comboFieldCompact(a, t, cv, MsFactorySet, 112, 74, 200, 22, nullptr, C.hot, 10.0f);
    samplerui::line(cv, 324, 77, 258, "drop samples to make your own", C.textDim, 9.5f);
  } else if (sf2) {
    auto f = loadSf2(m.sf2Path);
    int cur = -1;
    if (f)
      for (size_t i = 0; i < f->presets.size(); ++i)
        if (f->presets[i].bank == m.sf2Bank && f->presets[i].program == m.sf2Program) cur = static_cast<int>(i);
    auto pick = [&](int i) {
      if (!f || i < 0 || i >= static_cast<int>(f->presets.size())) return;
      ZoneMap nm = sf2PresetMap(m.sf2Path, static_cast<size_t>(i));
      ed.sel = 0;
      commitMap(a, t, nm, "change soundfont preset");
    };
    if (samplerui::actionButton(a, cv, "##sfp", 22, 74, 24, 22, "<", "Previous patch of this SoundFont")) pick(cur - 1);
    if (samplerui::actionButton(a, cv, "##sfn", 50, 74, 24, 22, ">", "Next patch of this SoundFont")) pick(cur + 1);
    const std::string title = m.sf2Name + "  (" + fs::u8path(m.sf2Path).filename().u8string() + ")";
    if (samplerui::actionButton(a, cv, "##sf2name", 78, 74, 380, 22, title.c_str(), "Click: choose a patch of this SoundFont from its list") && f &&
        !f->presets.empty())
      ImGui::OpenPopup("##sf2pop");
    ImGui::SetNextWindowSizeConstraints(ImVec2(cv.d(260), 0), ImVec2(cv.d(420), cv.d(360)));
    if (ImGui::BeginPopup("##sf2pop")) {
      DwUi& ui = gDw[t.key()];
      if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
      ImGui::SetNextItemWidth(-1);
      ImGui::InputTextWithHint("##sf2find", i18n::tr("Find a patch"), ui.sf2Filter, sizeof ui.sf2Filter);
      const std::string want = lowerCopy(ui.sf2Filter);
      ImGui::BeginChild("##sf2rows", ImVec2(0, cv.d(300)));
      if (f)
        for (size_t i = 0; i < f->presets.size(); ++i) {
          const Sf2Preset& pr = f->presets[i];
          char row[96];
          std::snprintf(row, sizeof row, "%03d:%03d  %s##sf2p%zu", pr.bank, pr.program, pr.name.c_str(), i);
          if (!want.empty() && lowerCopy(row).find(want) == std::string::npos) continue;
          const bool now = static_cast<int>(i) == cur;
          if (ImGui::Selectable(row, now)) {
            pick(static_cast<int>(i));
            ImGui::CloseCurrentPopup();
          }
          if (now && ImGui::IsWindowAppearing()) ImGui::SetScrollHereY(0.4f);
        }
      ImGui::EndChild();
      ImGui::EndPopup();
    }
    if (samplerui::dataToggle(a, cv, "##patches", 466, 74, 116, 22, "Patch list", v.patches, C.hot,
                              "Patch list: the SoundFont's patches in place of the key map", true, 9.8f))
      v.patches = !v.patches;
  } else {
    samplerui::line(cv, 22, 77, 560, "Zones from sample files: drop more on the list or on a key", C.textDim, 9.5f);
  }
  const int n = static_cast<int>(m.zones.size());
  // ---- list
  {
    auto [l0, l1] = dusk::well(cv, 22, 104, 196, 248);
    const float rowH = cv.d(22.0f);
    const int rows = static_cast<int>((l1.y - l0.y - cv.d(4.0f)) / rowH);
    ImGui::SetCursorScreenPos(l0);
    ImGui::InvisibleButton("##zlist", ImVec2(l1.x - l0.x, l1.y - l0.y));
    a11ytree::node(a11y::Role::Image, i18n::tr("Zone list"));  // K-475 A8g: pointer edits
    const bool hov = ImGui::IsItemHovered();
    if (hov && io.MouseWheel != 0.0f) v.scroll -= io.MouseWheel > 0 ? 1 : -1;
    v.scroll = gl::clampSafe(v.scroll, 0, std::max(0, n - rows));
    const int hit = hov ? v.scroll + static_cast<int>((io.MousePos.y - l0.y - cv.d(2.0f)) / rowH) : -1;
    const bool onRow = hit >= 0 && hit < n;
    if (ImGui::IsItemClicked() && onRow) ed.sel = hit;
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right) && onRow) {
      ed.sel = hit;
      ImGui::OpenPopup("##zmenu");
    }
    if (ImGui::BeginPopup("##zmenu")) {
      zoneMenu(a, t, m, ed, ed.sel);
      ImGui::EndPopup();
    }
    if (ImGui::BeginDragDropTarget()) {
      msAcceptAudioDrop(a, t, ed.autoMapOnAdd, -1);
      ImGui::EndDragDropTarget();
    }
    cv.dl->PushClipRect(l0, l1, true);
    if (n == 0) {
      samplerui::line(cv, 32, 116, 176, "No zones.", C.textDim, 10.0f);
      samplerui::line(cv, 32, 134, 176, "Drop samples here, or use", C.textDim, 10.0f);
      samplerui::line(cv, 32, 152, 176, "Add, Folder, SF2 or SFZ.", C.textDim, 10.0f);
    }
    for (int r = 0; r < rows && v.scroll + r < n; ++r) {
      const int i = v.scroll + r;
      const Zone& z = m.zones[static_cast<size_t>(i)];
      const ImVec2 r0(l0.x + cv.d(3.0f), l0.y + cv.d(2.0f) + rowH * static_cast<float>(r)), r1(l1.x - cv.d(3.0f), r0.y + rowH - cv.d(2.0f));
      const bool sel = i == ed.sel;
      if (sel) cv.dl->AddRectFilled(r0, r1, theme::withAlpha(colSel, C.dark ? 0.22f : 0.18f), cv.d(3.0f));
      else if (i == hit) cv.dl->AddRectFilled(r0, r1, theme::withAlpha(C.text, 0.06f), cv.d(3.0f));
      cv.dl->AddRectFilled(ImVec2(r0.x + cv.d(2.0f), r0.y + cv.d(4.0f)), ImVec2(r0.x + cv.d(4.0f), r1.y - cv.d(4.0f)), sel ? colSel : colZone);
      const std::string rg = noteName(z.lo) + "-" + noteName(z.hi);
      ImGui::PushFont(app().fontMono, cv.font(9.0f));
      const float rw = ui::TextSizeExact(rg.c_str()).x;
      cv.dl->AddText(ImVec2(r1.x - cv.d(5.0f) - rw, theme::textTop(ImGui::GetFont(), cv.font(9.0f), r0.y, r1.y - r0.y)), sel ? C.text : C.textDim, rg.c_str());
      ImGui::PopFont();
      ImGui::PushFont(sel ? app().fontBold : nullptr, cv.font(10.0f));
      theme::textEllipsis(cv.dl, ImGui::GetFont(), cv.font(10.0f), ImVec2(r0.x + cv.d(10.0f), theme::textTop(ImGui::GetFont(), cv.font(10.0f), r0.y, r1.y - r0.y)),
                          r1.x - r0.x - cv.d(22.0f) - rw, sel ? C.textHi : C.text, zoneLabel(z).c_str());
      ImGui::PopFont();
      // "Zone 1" for the item hooks (the dev "atitem"): the row is drawn, the list's button takes its clicks, so a
      // plain rect (no id: no nav, no hover) after the list's own item names where the row is.
      if (ImGuiContext& g = *ImGui::GetCurrentContext(); g.TestEngineHookItems) {
        ImGui::ItemAdd(ImRect(r0, r1), 0);
        const std::string rowLabel = "Zone " + std::to_string(i + 1);
        IMGUI_TEST_ENGINE_ITEM_INFO(0, rowLabel.c_str(), g.LastItemData.StatusFlags);
      }
    }
    cv.dl->PopClipRect();
    if (hov) {
      if (onRow) {
        const Zone& z = m.zones[static_cast<size_t>(hit)];
        a.setHint(keycaps::fill(i18n::N_("%s   keys %s to %s, velocity %s to %s, root %s   (click to select, right-click for the zone menu, drop samples)"),
                                {zoneLabel(z), noteName(z.lo), noteName(z.hi), std::to_string(z.vlo), std::to_string(z.vhi), noteName(z.root)}));
      } else {
        a.setHint("Drop samples here to add zones");
      }
    }
  }
  if (sf2 && v.patches) {  // K-279: the SoundFont's patch list in place of the map
    ImGui::SetCursorScreenPos(cv.p(226, 104));
    dwPatchList(a, t, m, ed, gDw[t.key()], cv.sz(356, 248));
    return;
  }
  // ---- map
  auto [m0, m1] = dusk::well(cv, 226, 104, 356, 208);
  const float padR = cv.d(22.0f);
  const float mx0 = m0.x + cv.d(2.0f), mx1 = m1.x - padR, my0 = m0.y + cv.d(2.0f), my1 = m1.y - cv.d(2.0f);
  const float W = mx1 - mx0, H = my1 - my0;
  ed.viewKeys = std::clamp(ed.viewKeys, 24.0f, 128.0f);
  ed.viewLo = gl::clampSafe(ed.viewLo, 0.0f, 128.0f - ed.viewKeys);
  float keyW = W / ed.viewKeys;
  auto kx = [&](double key) { return mx0 + static_cast<float>((key - ed.viewLo) * keyW); };
  auto vy = [&](double vel) { return my1 - static_cast<float>(vel / 128.0) * H; };
  auto keyAt = [&](float x) { return std::clamp(static_cast<int>(std::floor(ed.viewLo + (x - mx0) / keyW)), 0, 127); };
  auto velAt = [&](float y) { return std::clamp(static_cast<int>((my1 - y) / H * 128.0f), 0, 127); };
  ImGui::SetCursorScreenPos(ImVec2(mx0, my0));
  ImGui::InvisibleButton("##zonemap", ImVec2(W, H));
  a11ytree::node(a11y::Role::Image, i18n::tr("Zone map"));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  if (hov && io.MouseWheel != 0) {  // wheel: zoom around the pointer; Shift + wheel: scroll
    if (io.KeyShift) {
      ed.viewLo -= io.MouseWheel * 4;
    } else {
      const float mk = ed.viewLo + (io.MousePos.x - mx0) / keyW;
      const float nk = std::clamp(ed.viewKeys * (io.MouseWheel > 0 ? 0.85f : 1.0f / 0.85f), 24.0f, 128.0f);
      ed.viewLo = mk - (io.MousePos.x - mx0) / W * nk;
      ed.viewKeys = nk;
    }
    ed.viewLo = gl::clampSafe(ed.viewLo, 0.0f, 128.0f - ed.viewKeys);
    keyW = W / ed.viewKeys;
  }
  for (int k = static_cast<int>(ed.viewLo); k <= static_cast<int>(ed.viewLo + ed.viewKeys) && k <= 128; ++k)
    if (k % 12 == 0) cv.dl->AddLine(ImVec2(kx(k), my0), ImVec2(kx(k), my1), C.gridLine);
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  for (int vv = 32; vv < 128; vv += 32) {
    dusk::dashedLine(cv.dl, ImVec2(mx0, vy(vv)), ImVec2(mx1, vy(vv)), C.gridSub, cv.d(2.0f), cv.d(3.0f));
    const std::string s = std::to_string(vv);
    cv.dl->AddText(ImVec2(m1.x - cv.d(4.0f) - ui::TextSizeExact(s.c_str()).x, vy(vv) - cv.d(6.0f)), C.textDim, s.c_str());
  }
  ImGui::PopFont();
  // Hit test: the selected zone first, then the topmost, with its edges.
  int hitZone = -1, hitEdge = 0;
  if (hov && (!act || ImGui::IsItemActivated())) {
    auto test = [&](int i) {
      const Zone& z = m.zones[static_cast<size_t>(i)];
      const float x0 = kx(z.lo), x1 = kx(z.hi + 1), y0 = vy(z.vhi + 1), y1 = vy(z.vlo);
      const ImVec2 mp = io.MousePos;
      const float e = cv.d(4.0f);
      if (mp.x < x0 - e + 1 || mp.x > x1 + e - 1 || mp.y < y0 - e + 1 || mp.y > y1 + e - 1) return false;
      hitZone = i;
      hitEdge = 1;
      if (std::fabs(mp.x - x0) < e) hitEdge = 2;
      else if (std::fabs(mp.x - x1) < e) hitEdge = 3;
      else if (std::fabs(mp.y - y0) < e) hitEdge = 4;
      else if (std::fabs(mp.y - y1) < e) hitEdge = 5;
      return true;
    };
    if (!(ed.sel >= 0 && ed.sel < n && test(ed.sel)))
      for (int i = n - 1; i >= 0; --i)
        if (test(i)) break;
    if (hitEdge == 2 || hitEdge == 3) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    if (hitEdge == 4 || hitEdge == 5) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
  }
  if (ImGui::IsItemActivated()) {
    if (hitZone >= 0) {
      ed.sel = hitZone, ed.drag = hitEdge, ed.dragZone = hitZone;
      ed.orig = m.zones[static_cast<size_t>(hitZone)];
      ed.start = io.MousePos;
    } else {
      ed.drag = 0;
    }
  }
  if (act && ed.drag && ed.dragZone >= 0 && ed.dragZone < n) {
    int dk = static_cast<int>(std::lround((io.MousePos.x - ed.start.x) / keyW));
    int dv = static_cast<int>(std::lround(-(io.MousePos.y - ed.start.y) / H * 128.0f));
    Zone z = ed.orig;
    switch (ed.drag) {
      case 1:
        dk = gl::clampSafe(dk, -z.lo, 127 - z.hi);
        dv = gl::clampSafe(dv, -z.vlo, 127 - z.vhi);
        z.lo += dk, z.hi += dk, z.root = std::clamp(z.root + dk, 0, 127);
        z.vlo += dv, z.vhi += dv;
        break;
      case 2: z.lo = gl::clampSafe(z.lo + dk, 0, z.hi); break;
      case 3: z.hi = gl::clampSafe(z.hi + dk, z.lo, 127); break;
      case 4: z.vhi = gl::clampSafe(z.vhi + dv, z.vlo, 127); break;
      case 5: z.vlo = gl::clampSafe(z.vlo + dv, 0, z.vhi); break;
      default: break;
    }
    if (!(z == m.zones[static_cast<size_t>(ed.dragZone)])) {
      m.zones[static_cast<size_t>(ed.dragZone)] = z;
      commitMap(a, t, m, "edit zone mapping", mergeKey(t, 1000 + ed.drag));
    }
  }
  if (ImGui::IsItemDeactivated()) ed.drag = 0, a.doc.endGesture();
  if (hov && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && hitZone >= 0) {
    ed.sel = hitZone;
    ImGui::OpenPopup("##mapmenu");
  }
  if (ImGui::BeginPopup("##mapmenu")) {
    zoneMenu(a, t, m, ed, ed.sel);
    ImGui::EndPopup();
  }
  if (ImGui::BeginDragDropTarget()) {  // a sample dropped on a key: a zone on that key
    msAcceptAudioDrop(a, t, false, keyAt(io.MousePos.x));
    ImGui::EndDragDropTarget();
  }
  cv.dl->PushClipRect(ImVec2(mx0, my0), ImVec2(mx1, my1), true);
  auto drawZone = [&](int i, bool sel) {
    const Zone& z = m.zones[static_cast<size_t>(i)];
    const ImVec2 a0(kx(z.lo) + 1.0f, vy(z.vhi + 1) + 1.0f), a1(kx(z.hi + 1) - 1.0f, vy(z.vlo) - 1.0f);
    const ImU32 col = sel ? colSel : colZone;
    cv.dl->AddRectFilled(a0, a1, theme::withAlpha(col, sel ? (C.dark ? 0.30f : 0.26f) : (i == hitZone ? 0.22f : 0.13f)), cv.d(2.0f));
    cv.dl->AddRect(a0, a1, theme::withAlpha(col, sel ? 1.0f : 0.65f), cv.d(2.0f), 0, sel ? 1.5f : 1.0f);
    const float rx = kx(z.root + 0.5);
    if (rx > a0.x && rx < a1.x) cv.dl->AddLine(ImVec2(rx, a1.y - cv.d(7.0f)), ImVec2(rx, a1.y), sel ? C.textHi : C.textDim, cv.d(1.5f));
    if (a1.x - a0.x > cv.d(34.0f) && a1.y - a0.y > cv.d(16.0f)) {
      cv.dl->PushClipRect(a0, a1, true);
      ImGui::PushFont(nullptr, cv.font(9.0f));
      cv.dl->AddText(ImVec2(a0.x + cv.d(4.0f), a0.y + cv.d(2.0f)), sel ? C.textHi : C.text, zoneLabel(z).c_str());
      ImGui::PopFont();
      cv.dl->PopClipRect();
    }
  };
  for (int i = 0; i < n; ++i)
    if (i != ed.sel) drawZone(i, false);
  if (ed.sel >= 0 && ed.sel < n) drawZone(ed.sel, true);
  if (hov) {
    cv.dl->AddLine(ImVec2(io.MousePos.x, my0), ImVec2(io.MousePos.x, my1), theme::withAlpha(C.text, 0.15f));
    a.setHint(keycaps::fill(i18n::N_("Key %s, velocity %s   drag a zone to move it, its edges to resize; wheel: zoom, Shift+wheel: scroll; drop samples on a key; right-click: zone menu"),
                            {noteName(keyAt(io.MousePos.x)), std::to_string(velAt(io.MousePos.y))}));
  }
  cv.dl->PopClipRect();
  // ---- keyboard aligned with the map: plays the channel (a drag glides from key to key; lower = louder)
  auto [k0, k1] = dusk::well(cv, 226, 316, 356, 36);
  const float ky0 = k0.y + cv.d(2.0f), ky1 = k1.y - cv.d(2.0f);
  ImGui::SetCursorScreenPos(ImVec2(mx0, ky0));
  ImGui::InvisibleButton("##keys", ImVec2(W, ky1 - ky0));
  gsf::live::item("keyboard");
  const bool khov = ImGui::IsItemHovered();
  cv.dl->PushClipRect(ImVec2(mx0, ky0), ImVec2(mx1, ky1), true);
  for (int k = static_cast<int>(ed.viewLo); k <= static_cast<int>(ed.viewLo + ed.viewKeys) && k < 128; ++k) {
    const bool black = samplerui::isBlackKey(k), held = ed.heldKey == k || ed.kbKey == k;
    const ImU32 c = held ? C.hot : black ? (C.dark ? P.surface950 : P.keyBlack) : (C.dark ? theme::mix(C.cardTop, C.raisedTop, 0.45f) : P.keyWhite);
    cv.dl->AddRectFilled(ImVec2(kx(k), ky0), ImVec2(kx(k + 1) - 1.0f, black ? ky0 + (ky1 - ky0) * 0.62f : ky1), c, 1.0f);
    for (int i = 0; i < n; ++i)
      if (m.zones[static_cast<size_t>(i)].root == k)
        cv.dl->AddTriangleFilled(ImVec2((kx(k) + kx(k + 1)) * 0.5f, ky0 + cv.d(7.0f)), ImVec2(kx(k) + 1.0f, ky0 + cv.d(1.0f)), ImVec2(kx(k + 1) - 1.0f, ky0 + cv.d(1.0f)),
                                 i == ed.sel ? C.hot : colZone);
  }
  // The octaves' names over the finished keys (the keys after a C were painted over its name). Where a key is narrower
  // than its name, the name stands on a plain base below the black keys, as in Folio.
  if (keyW * 12 > cv.d(30.0f)) {
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    for (int k = static_cast<int>(ed.viewLo) / 12 * 12; k <= static_cast<int>(ed.viewLo + ed.viewKeys) && k < 128; k += 12) {
      const std::string nm = noteName(k);
      const ImVec2 b0(kx(k), ky1 - cv.d(12.0f)), b1(kx(k) + cv.d(4.0f) + ui::TextSizeExact(nm.c_str()).x, ky1);
      if (b1.x > kx(k + 1) - 1.0f) cv.dl->AddRectFilled(b0, b1, C.dark ? theme::mix(C.cardTop, C.raisedTop, 0.45f) : P.keyWhite);
      cv.dl->AddText(ImVec2(b0.x + cv.d(2.0f), b0.y), C.dark ? C.text : P.ink, nm.c_str());
      togglelog::noteBox("multisampler::key", nm.c_str(), b0, b1);
    }
    ImGui::PopFont();
  }
  cv.dl->PopClipRect();
  {
    const bool over = khov && io.MousePos.x >= mx0 && io.MousePos.x < mx1;
    const int k = over ? keyAt(io.MousePos.x) : -1;
    const float vel = std::clamp(0.35f + 0.65f * (io.MousePos.y - ky0) / std::max(1.0f, ky1 - ky0), 0.1f, 1.0f);
    keyglide::follow(a, t.isChannel() ? t.owner : kNoId, ImGui::IsItemActive(), k, ed.kbKey, vel);
    keyglide::devNoteStrip("multisampler", ImVec2(mx0, ky0), ImVec2(mx1, ky1), 0, kx(0), keyW, ed.kbKey);
    if (khov) a.setHint(keycaps::fill(i18n::N_("Click or drag across the keys to play %s   (lower on a key = louder; marks: root keys)"), {k >= 0 ? noteName(k) : std::string()}));
  }
}

// ---------------------------------------------------------------- the selected zone
// The engine's amp envelope law (samplers_rt.h Env): linear attack, hold, decay and release exponential
// reaching -60 dB at the set time.
void envCurve(const Canvas& cv, ImVec2 p0, ImVec2 p1, double A, double Hd, double D, double S, double R, ImU32 col, bool fill, bool dashed = false) {
  const double hold = std::max(0.05, (A + Hd + D) * 0.35);
  const double span = std::max(0.05, A + Hd + D + hold + R);
  const float x0 = p0.x + cv.d(5.0f), x1 = p1.x - cv.d(5.0f), top = p0.y + cv.d(6.0f), bot = p1.y - cv.d(5.0f);
  constexpr int N = 140;
  ImVec2 pts[N + 1];
  const double tauD = std::max(1e-4, D / 6.9), tauR = std::max(1e-4, R / 6.9), relAt = A + Hd + D + hold;
  const double atRel = S + (1.0 - S) * std::exp(-(relAt - A - Hd) / tauD);
  for (int i = 0; i <= N; ++i) {
    const double tt = span * i / N;
    double lv;
    if (tt < A) lv = A > 0 ? tt / A : 1.0;
    else if (tt < A + Hd) lv = 1.0;
    else if (tt < relAt) lv = S + (1.0 - S) * std::exp(-(tt - A - Hd) / tauD);
    else lv = atRel * std::exp(-(tt - relAt) / tauR);
    pts[i] = ImVec2(x0 + (x1 - x0) * static_cast<float>(i) / N, bot - static_cast<float>(std::clamp(lv, 0.0, 1.0)) * (bot - top));
  }
  if (fill) dusk::fillUnder(cv.dl, pts, N + 1, bot, col, 0.20f, 0.0f, top);
  if (dashed)
    for (int i = 0; i + 1 <= N; i += 2) cv.dl->AddLine(pts[i], pts[i + 1], col, cv.d(1.3f));
  else
    dusk::glowPoly(cv.dl, pts, N + 1, col, cv.d(1.5f), cv.c.dark);
}

void zoneCard(App& a, const PluginTarget& t, const Canvas& cv, const PluginState& st, ZoneMap& m, MsEd& ed, View& v) {
  const auto& C = cv.c;
  const ImU32 colWave = theme::litRole(theme::role::kGraph), colLoop = C.hot, colAmp = C.led;
  const float x = 600, y = 48, w = 368;
  dusk::card(cv, x, y, w, 312);
  const bool has = ed.sel >= 0 && ed.sel < static_cast<int>(m.zones.size());
  dusk::caption(cv, x + 10, y + 8, w - 20, "SELECTED ZONE", has ? zoneLabel(m.zones[static_cast<size_t>(ed.sel)]).c_str() : "none", C.textDim);
  static const char* tabs[3] = {"Sample", "Mapping", "Envelope"};
  duskx::pageTabs(a, cv, "##ztabs", tabs, 3, v.tab, x + 10, y + 26, w - 20, duskx::familyColour("gl.multisampler"), true);
  if (!has) {
    samplerui::line(cv, x + 10, y + 70, w - 20, "Select a zone in the list or the map.", C.textDim, 10.0f);
    return;
  }
  Zone& z = m.zones[static_cast<size_t>(ed.sel)];
  ImGuiIO& io = ImGui::GetIO();
  if (v.tab == 0) {
    SamplePtr smp = resolveSample(z.path);
    const int64_t n = smp ? static_cast<int64_t>(smp->frames()) : 0;
    auto [w0, w1] = dusk::well(cv, x + 10, y + 56, w - 20, 116);
    const ImVec2 g0(w0.x + cv.d(4.0f), w0.y + cv.d(16.0f)), g1(w1.x - cv.d(4.0f), w1.y - cv.d(14.0f));
    ImGui::SetCursorScreenPos(g0);
    ImGui::InvisibleButton("##wave", ImVec2(g1.x - g0.x, g1.y - g0.y));
    gsf::live::item("zoneWave");
    const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
    if (n > 1) {
      const float ww = g1.x - g0.x;
      auto fx = [&](int64_t f) { return g0.x + static_cast<float>(static_cast<double>(f) / static_cast<double>(n)) * ww; };
      const int64_t endF = z.end > 0 ? std::min<int64_t>(z.end, n) : n;
      const int64_t ls = std::min<int64_t>(z.loopStart, n), le = z.loopEnd > 0 ? std::min<int64_t>(z.loopEnd, n) : n;
      const bool loopOn = z.loop == LoopForward || z.loop == LoopSustain || z.loop == LoopBounce;
      if (loopOn) cv.dl->AddRectFilled(ImVec2(fx(ls), g0.y), ImVec2(fx(le), g1.y), theme::withAlpha(colLoop, 0.14f));
      {
        const float mid = (g0.y + g1.y) * 0.5f, half = (g1.y - g0.y) * 0.46f;
        const int px = std::max(1, static_cast<int>(ww));
        for (int i = 0; i < px; ++i) {
          const int64_t a0 = n * i / px, a1 = std::max(a0 + 1, n * (i + 1) / px);
          float lo = 0, hi = 0;
          const int64_t step = std::max<int64_t>(1, (a1 - a0) / 48);
          for (int64_t f = a0; f < a1 && f < n; f += step) {
            const float s = (smp->left[static_cast<size_t>(f)] + smp->right[static_cast<size_t>(f)]) * 0.5f;
            lo = std::min(lo, s), hi = std::max(hi, s);
          }
          cv.dl->AddLine(ImVec2(g0.x + static_cast<float>(i), mid - hi * half), ImVec2(g0.x + static_cast<float>(i), mid - lo * half + 1.0f), colWave);
        }
      }
      cv.dl->AddRectFilled(g0, ImVec2(fx(z.start), g1.y), theme::withAlpha(C.wellBg, 0.65f));
      cv.dl->AddRectFilled(ImVec2(fx(endF), g0.y), g1, theme::withAlpha(C.wellBg, 0.65f));
      struct Mk {
        int64_t f;
        const char* tag;
        bool on;
      } mk[4] = {{z.start, "S", true}, {ls, "L", loopOn}, {le, "E", loopOn}, {endF, "END", true}};
      ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
      for (int k = 0; k < 4; ++k) {
        if (!mk[k].on) continue;
        const float mx = fx(mk[k].f);
        const ImU32 c = k == 1 || k == 2 ? colLoop : C.text;
        cv.dl->AddLine(ImVec2(mx, g0.y), ImVec2(mx, g1.y), c, ed.marker == k ? cv.d(2.0f) : cv.d(1.2f));
        const ImVec2 ts = ui::TextSizeExact(mk[k].tag);
        const bool low = k == 1 || k == 2;
        const float tx = k >= 2 ? mx - ts.x - cv.d(5.0f) : mx;
        const float ty = low ? g1.y : g0.y - cv.d(12.0f);
        cv.dl->AddRectFilled(ImVec2(tx, ty), ImVec2(tx + ts.x + cv.d(5.0f), ty + cv.d(12.0f)), c, cv.d(2.0f));
        cv.dl->AddText(ImVec2(tx + cv.d(2.5f), ty), C.wellBg, mk[k].tag);
      }
      ImGui::PopFont();
      if (hov && (!act || ImGui::IsItemActivated())) {
        int near = -1;
        float best = cv.d(7.0f);
        for (int k = 0; k < 4; ++k)
          if (mk[k].on && std::fabs(io.MousePos.x - fx(mk[k].f)) < best) best = std::fabs(io.MousePos.x - fx(mk[k].f)), near = k;
        if (near >= 0) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
        if (ImGui::IsItemActivated()) ed.marker = near;
        a.setHint("Drag S and END (start, end) and L and E (loop); click elsewhere to hear the zone");
      }
      if (ImGui::IsItemActivated() && ed.marker < 0) {
        ed.heldKey = z.root;
        preview(a, t, z.root, 0.8f, true);
      }
      if (act && ed.marker >= 0) {
        const int64_t f = gl::clampSafe<int64_t>(static_cast<int64_t>((io.MousePos.x - g0.x) / ww * static_cast<float>(n)), 0, n);
        const Zone o = z;
        switch (ed.marker) {
          case 0: z.start = gl::clampSafe<int64_t>(f, 0, endF - 2); break;
          case 1: z.loopStart = gl::clampSafe<int64_t>(f, 0, le - 2); break;
          case 2:
            z.loopEnd = gl::clampSafe<int64_t>(f, ls + 2, endF);
            if (z.loopEnd >= n) z.loopEnd = 0;
            break;
          default:
            z.end = gl::clampSafe<int64_t>(f, z.start + 2, n);
            if (z.end >= n) z.end = 0;
            break;
        }
        if (!(o == z)) commitMap(a, t, m, "move sample marker", mergeKey(t, 2000 + ed.marker));
      }
    } else {
      samplerui::line(cv, x + 18, y + 59, w - 36, "sample not found", theme::lit(theme::pal().danger), 9.5f, true);
    }
    if (ImGui::IsItemDeactivated()) {
      ed.marker = -1;
      a.doc.endGesture();
      if (ed.heldKey >= 0) preview(a, t, ed.heldKey, 0, false), ed.heldKey = -1;
    }
    // Loop mode and reverse.
    static const char* lm[5] = {"Off", "1-shot", "Forward", "Sustain", "Bounce"};
    const int pick = samplerui::dataSeg(a, cv, "##loop", x + 10, y + 180, 270, 24, lm, 5, std::clamp(z.loop, 0, 4), colLoop, "Loop mode of this zone", 9.6f);
    if (pick >= 0) {
      z.loop = pick;
      if (pick >= LoopForward && z.loopEnd == 0 && z.loopStart == 0 && n > 4) z.loopStart = n / 4;
      commitMap(a, t, m, "zone loop mode");
    }
    const bool revHit = samplerui::dataToggle(a, cv, "##rev", x + 288, y + 180, 70, 24, "Reverse", z.reverse, colLoop, "Play this zone's sample backwards", true, 9.6f); gsf::live::item("reverse"); if (revHit) {
      z.reverse = !z.reverse;
      commitMap(a, t, m, "zone reverse");
    }
    // Zone values.
    const double rate = smp ? smp->sampleRate : 44100.0;
    const float ky = y + 214, cell = 58.0f;
    auto cxAt = [&](int i) { return x + 10.0f + cell * (static_cast<float>(i) + 0.5f) + 1.0f; };
    double d = z.root;
    if (samplerui::freeKnob(a, cv, "root", d, pd("Root key", "note", 0, 127, 60), cxAt(0), ky, 26, "Root", cell - 2, C.hot,
                            [](double q) { return noteName(static_cast<int>(std::lround(q))); }, 1.0))
      z.root = static_cast<int>(std::lround(d)), commitMap(a, t, m, "zone root", mergeKey(t, 1));
    d = z.tune;
    if (samplerui::freeKnob(a, cv, "tune", d, pd("Tune", "ct", -1200, 1200, 0), cxAt(1), ky, 26, "Tune", cell - 2, C.hot, {}, 1.0))
      z.tune = static_cast<float>(d), commitMap(a, t, m, "zone tune", mergeKey(t, 2));
    d = z.gain;
    if (samplerui::freeKnob(a, cv, "gain", d, pd("Gain", "dB", -48, 12, 0), cxAt(2), ky, 26, "Gain", cell - 2, C.hot))
      z.gain = static_cast<float>(d), commitMap(a, t, m, "zone gain", mergeKey(t, 3));
    d = z.pan;
    if (samplerui::freeKnob(a, cv, "pan", d, pd("Pan", "pan", -1, 1, 0), cxAt(3), ky, 26, "Pan", cell - 2, C.hot))
      z.pan = static_cast<float>(d), commitMap(a, t, m, "zone pan", mergeKey(t, 4));
    d = static_cast<double>(z.xfade) / rate * 1000.0;
    if (samplerui::freeKnob(a, cv, "xfade", d, pd("Loop crossfade", "ms", 0, 500, 0), cxAt(4), ky, 26, "X-fade", cell - 2, colLoop))
      z.xfade = static_cast<int64_t>(d / 1000.0 * rate), commitMap(a, t, m, "zone loop crossfade", mergeKey(t, 5));
    d = z.keyTrack;
    if (samplerui::freeKnob(a, cv, "kt", d, pd("Key tracking", "%", 0, 2, 1), cxAt(5), ky, 26, "Key track", cell - 2, C.hot))
      z.keyTrack = static_cast<float>(d), commitMap(a, t, m, "zone key tracking", mergeKey(t, 6));
    char info[64] = "";
    if (smp && n > 1) std::snprintf(info, sizeof info, "%.3f s, %.0f Hz", smp->seconds(), smp->sampleRate);
    const float iw = info[0] ? samplerui::textW(cv, info, 9.0f, true) + 12.0f : 0.0f;
    const std::string path = z.path.rfind("tone:", 0) == 0 ? std::string("built-in tone") : z.path;
    samplerui::line(cv, x + 10, y + 284, w - 20 - iw, path.c_str(), C.textDim, 9.0f, true);
    if (info[0]) duskx::tag(cv, x + w - 10, y + 284, info, C.textDim, true);
  } else if (v.tab == 1) {
    const float cell = 87.0f;
    auto cxAt = [&](int i) { return x + 10.0f + cell * (static_cast<float>(i) + 0.5f); };
    auto noteFmt = [](double q) { return noteName(static_cast<int>(std::lround(q))); };
    auto intFmt = [](double q) { return std::to_string(static_cast<int>(std::lround(q))); };
    struct F {
      const char* id;
      const char* label;
      int* field;
      int lo, hi, mk;
      bool note;
    } f[6] = {{"klo", "Lowest key", &z.lo, 0, 127, 10, true},   {"khi", "Highest key", &z.hi, 0, 127, 11, true},
              {"vlo", "Lowest vel", &z.vlo, 0, 127, 12, false}, {"vhi", "Highest vel", &z.vhi, 0, 127, 13, false},
              {"grp", "Group", &z.group, 0, kMaxGroups - 1, 14, false}, {"chk", "Choke", &z.choke, 0, 32, 15, false}};
    for (int i = 0; i < 6; ++i) {
      double d = *f[i].field;
      const float ky = y + (i < 4 ? 64.0f : 140.0f);
      const int col = i < 4 ? i : i - 4;
      if (samplerui::freeKnob(a, cv, f[i].id, d, pd(f[i].label, "", f[i].lo, f[i].hi, i == 1 || i == 3 ? f[i].hi : f[i].lo), cxAt(col), ky, 28, f[i].label,
                              cell - 4, C.hot, f[i].note ? std::function<std::string(double)>(noteFmt) : std::function<std::string(double)>(intFmt), 1.0)) {
        *f[i].field = static_cast<int>(std::lround(d));
        z.lo = std::min(z.lo, z.hi), z.vlo = std::min(z.vlo, z.vhi);
        commitMap(a, t, m, f[i].label, mergeKey(t, f[i].mk));
      }
    }
    double d = z.cutoff > 0 ? z.cutoff : 20000;
    const bool progFilter = static_cast<int>(val(st, MsFilterType) + 0.5f) != FiltOff;
    if (samplerui::freeKnob(a, cv, "zfc", d, pd("Zone low-pass", "Hz", 20, 20000, 20000, true), cxAt(2), y + 140, 28, "Low-pass", cell - 4,
                            theme::litRole(theme::role::kPaint), [](double q) { return q >= 19900 ? std::string("open") : fmtHz(q); }, 0.0, progFilter)) {
      z.cutoff = d >= 19900 ? 0.f : static_cast<float>(d);
      commitMap(a, t, m, "zone low-pass", mergeKey(t, 16));
    }
    samplerui::line(cv, x + 10, y + 212, w - 20, "Group: zones of one group take turns (round robin).", C.textDim, 9.5f);
    samplerui::line(cv, x + 10, y + 230, w - 20, "Choke: a zone cuts the zones of its choke group.", C.textDim, 9.5f);
    samplerui::line(cv, x + 10, y + 248, w - 20,
                    progFilter ? "Low-pass: used only while the program filter is off." : "Low-pass: this zone's own filter (the program filter is off).",
                    C.textDim, 9.5f);
  } else {
    if (samplerui::dataToggle(a, cv, "##ownenv", x + 10, y + 60, 160, 24, "Own envelope", z.ownEnv, colAmp,
                              "This zone's own amp envelope instead of the program's", true, 9.8f)) {
      z.ownEnv = !z.ownEnv;
      commitMap(a, t, m, "zone envelope");
    }
    samplerui::line(cv, x + 180, y + 64, w - 190, z.ownEnv ? "this zone's envelope" : "follows the program's envelope", C.textDim, 9.5f);
    {
      auto [e0, e1] = dusk::well(cv, x + 10, y + 92, w - 20, 92);
      if (z.ownEnv) envCurve(cv, e0, e1, z.attack, z.hold, z.decay, z.sustain, z.release, colAmp, true);
      else envCurve(cv, e0, e1, val(st, MsAttack, 0.002f), val(st, MsHold), val(st, MsDecay, 1), val(st, MsSustain, 1), val(st, MsRelease, 0.3f), colAmp, true);
    }
    double e[5] = {z.attack, z.hold, z.decay, z.sustain, z.release};
    const ParamDesc ds[5] = {pd("Zone attack", "s", 0.001, 10, 0.002, true), pd("Zone hold", "s", 0, 5, 0), pd("Zone decay", "s", 0.01, 20, 0.5, true),
                             pd("Zone sustain", "%", 0, 1, 1), pd("Zone release", "s", 0.005, 20, 0.3, true)};
    static const char* ids[5] = {"zea", "zeh", "zed", "zes", "zer"};
    static const char* caps[5] = {"Attack", "Hold", "Decay", "Sustain", "Release"};
    const float cell = 69.6f;
    for (int i = 0; i < 5; ++i) {
      if (samplerui::freeKnob(a, cv, ids[i], e[i], ds[i], x + 10.0f + cell * (static_cast<float>(i) + 0.5f), y + 196, 28, caps[i], cell - 4, colAmp,
                              i == 3 ? std::function<std::string(double)>(fmtPct) : std::function<std::string(double)>(fmtSec), 0.0, !z.ownEnv)) {
        z.attack = static_cast<float>(e[0]), z.hold = static_cast<float>(e[1]), z.decay = static_cast<float>(e[2]);
        z.sustain = static_cast<float>(e[3]), z.release = static_cast<float>(e[4]);
        commitMap(a, t, m, "zone envelope", mergeKey(t, 20 + i));
      }
    }
  }
}

// ---------------------------------------------------------------- program cards
// The engine's state-variable filter (dsp::Svf, a trapezoidal SVF: the analog prototype through the bilinear
// transform pre-warped at the cutoff) at `hz`, for the filter type (low, high, band, notch = low + high).
double svfMagDb(int type, double fc, double reso, double hz, double sr) {
  fc = gl::clampSafe(fc, 10.0, sr * 0.49);
  const double g = std::tan(3.14159265358979323846 * fc / sr), k = 2.0 - 1.98 * std::clamp(reso, 0.0, 1.0);
  const std::complex<double> z1 = std::polar(1.0, -2.0 * 3.14159265358979323846 * std::min(hz, sr * 0.49) / sr);
  const std::complex<double> s = (1.0 - z1) / (1.0 + z1) / g;
  const std::complex<double> den = s * s + k * s + 1.0;
  std::complex<double> h;
  switch (type) {
    case FiltHigh: h = s * s / den; break;
    case FiltBand: h = s / den; break;
    case FiltNotch: h = (s * s + 1.0) / den; break;
    default: h = 1.0 / den; break;
  }
  return 20.0 * std::log10(std::max(std::abs(h), 1e-6));
}

void programCards(App& a, const PluginTarget& t, const Canvas& cv, const PluginState& st) {
  const auto& C = cv.c;
  const ImU32 colVoice = C.hot, colFlt = theme::litRole(theme::role::kGraph), colLfo = theme::litRole(theme::role::kStamp), colAmp = C.led,
              colMod = theme::litRole(theme::role::kMute);
  const double sr = a.engine.sampleRate() > 0 ? a.engine.sampleRate() : 48000.0;
  // Voice (x 12..328, y 368..540).
  {
    const float x = 12, y = 368, w = 316;
    dusk::card(cv, x, y, w, 172);
    dusk::cardStripe(cv, x, y, w, colVoice);
    dusk::cardTitle(cv, x + 10, y + 12, "Voice", true, false);
    // Switches in the rows of the graphs beside it, knobs in the row of the filter's and the LFO's knobs.
    static const char* modes[3] = {"Poly", "Mono", "Legato"};
    duskx::segSwitchTone(a, t, cv, MsPlayMode, x + 10, y + 40, 144, 24, modes, 3, colVoice, 9.6f);
    duskx::valueBarCompact(a, t, cv, MsPolyphony, x + 162, y + 40, 144, 24, "Voices", colVoice, 9.6f,
                           [](double q) { return std::to_string(static_cast<int>(std::lround(q))); });
    // (the first three parts of this row stand under those of the row above)
    static const char* rr[4] = {"Layer", "Cycle", "Random", "No rep"};
    duskx::segSwitchTone(a, t, cv, MsRoundRobin, x + 10, y + 72, 192, 24, rr, 4, colVoice, 9.6f);
    static const char* ip[3] = {"Lin", "Cubic", "Sinc"};
    duskx::segSwitchTone(a, t, cv, MsInterp, x + 210, y + 72, 96, 24, ip, 3, colVoice, 9.6f);
    const float cell = 59.2f, ky = y + 104;
    auto cxAt = [&](int i) { return x + 10.0f + cell * (static_cast<float>(i) + 0.5f); };
    duskx::knobCompact(a, t, cv, MsVolume, cxAt(0), ky, 24, "Volume", cell - 2, colVoice, true, false, fmtPct);
    duskx::knobCompact(a, t, cv, MsVelAmp, cxAt(1), ky, 24, "Velocity", cell - 2, colVoice, false, false, fmtPct);
    duskx::knobCompact(a, t, cv, MsTranspose, cxAt(2), ky, 24, "Transpose", cell - 2, colVoice, false, false, [](double q) {
      char b[16];
      std::snprintf(b, sizeof b, "%+d st", static_cast<int>(std::lround(q)));
      return std::string(b);
    });
    duskx::knobCompact(a, t, cv, MsFine, cxAt(3), ky, 24, "Fine", cell - 2, colVoice, false, false, [](double q) {
      char b[16];
      std::snprintf(b, sizeof b, "%+d ct", static_cast<int>(std::lround(q)));
      return std::string(b);
    });
    duskx::knobCompact(a, t, cv, MsGlide, cxAt(4), ky, 24, "Glide", cell - 2, colVoice, false, false, [](double q) { return fmtSec(q); });
  }
  // Filter (x 336..660).
  {
    const float x = 336, y = 368, w = 324;
    const int type = std::clamp(static_cast<int>(val(st, MsFilterType) + 0.5f), 0, 4);
    const bool on = type != FiltOff;
    dusk::card(cv, x, y, w, 172);
    dusk::cardStripe(cv, x, y, w, colFlt);
    dusk::cardTitle(cv, x + 10, y + 12, "Filter", true, false);
    static const char* types[5] = {"Off", "Low", "High", "Band", "Notch"};
    duskx::segSwitchTone(a, t, cv, MsFilterType, x + 74, y + 9, w - 84, 24, types, 5, colFlt, 9.6f);
    auto [f0, f1] = dusk::well(cv, x + 10, y + 40, w - 20, 56);
    {
      const float px0 = f0.x + cv.d(5.0f), px1 = f1.x - cv.d(5.0f), top = f0.y + cv.d(5.0f), bot = f1.y - cv.d(5.0f);
      const float y0 = top + (bot - top) * 0.35f;
      dusk::dashedLine(cv.dl, ImVec2(px0, y0), ImVec2(px1, y0), C.gridLine, cv.d(2.0f), cv.d(3.0f));
      for (double hz : {100.0, 1000.0, 10000.0}) {
        const float gx = px0 + static_cast<float>(std::log(hz / 20.0) / std::log(1000.0)) * (px1 - px0);
        dusk::dashedLine(cv.dl, ImVec2(gx, top), ImVec2(gx, bot), C.gridSub, cv.d(2.0f), cv.d(3.5f));
      }
      if (!on) {
        duskx::tag(cv, x + w / 2 - 34, y + 62, "filter off", C.textDim);
      } else {
        const double fc = val(st, MsCutoff, 8000), reso = val(st, MsResonance, 0.1f), envAmt = val(st, MsEnvAmount);
        constexpr int N = 120;
        ImVec2 pts[N + 1];
        auto curve = [&](double cut) {
          for (int i = 0; i <= N; ++i) {
            const double u = static_cast<double>(i) / N, hz = 20.0 * std::pow(1000.0, u);
            const double db = svfMagDb(type, cut, reso, hz, sr);
            pts[i] = ImVec2(px0 + static_cast<float>(u) * (px1 - px0), gl::clampSafe(y0 - static_cast<float>(db) * (bot - y0) / 36.0f, top, bot));
          }
        };
        if (std::fabs(envAmt) > 0.01) {
          curve(fc * std::exp2(envAmt));
          for (int i = 0; i < N; i += 2) cv.dl->AddLine(pts[i], pts[i + 1], theme::withAlpha(colMod, 0.8f), cv.d(1.2f));
        }
        curve(fc);
        dusk::fillUnder(cv.dl, pts, N + 1, bot, colFlt, 0.20f, 0.0f, top);
        dusk::glowPoly(cv.dl, pts, N + 1, colFlt, cv.d(1.5f), C.dark);
      }
      dusk::graphDrag(a, t, "##fltgraph", f0, f1, MsCutoff, MsResonance, "Filter: drag sideways for cutoff, up or down for resonance");
    }
    const float cell = 60.8f, ky = y + 104;
    auto cxAt = [&](int i) { return x + 10.0f + cell * (static_cast<float>(i) + 0.5f); };
    duskx::knobCompact(a, t, cv, MsCutoff, cxAt(0), ky, 24, "Cutoff", cell - 2, colFlt, true, !on, [](double q) { return fmtHz(q); });
    duskx::knobCompact(a, t, cv, MsResonance, cxAt(1), ky, 24, "Reso", cell - 2, colFlt, false, !on, fmtPct);
    duskx::knobCompact(a, t, cv, MsKeyTrack, cxAt(2), ky, 24, "Key track", cell - 2, colFlt, false, !on, fmtPct);
    duskx::knobCompact(a, t, cv, MsVelCutoff, cxAt(3), ky, 24, "Velocity", cell - 2, colFlt, false, !on, fmtPct);
    duskx::knobCompact(a, t, cv, MsEnvAmount, cxAt(4), ky, 24, "Mod env", cell - 2, colMod, false, !on, [](double q) {
      char b[16];
      std::snprintf(b, sizeof b, "%+.1f oct", q);
      return std::string(b);
    });
  }
  // LFO (x 668..968).
  {
    const float x = 668, y = 368, w = 300;
    dusk::card(cv, x, y, w, 172);
    dusk::cardStripe(cv, x, y, w, colLfo);
    dusk::cardTitle(cv, x + 10, y + 12, "LFO", true, false);
    static const int glyphs[5] = {0, 1, 3, 2, 4};  // sine, triangle, square, saw, random
    duskx::glyphSwitch(a, t, cv, MsLfoShape, x + 60, y + 9, w - 70, 24, glyphs, 5, colLfo);
    auto [l0, l1] = dusk::well(cv, x + 10, y + 40, w - 20, 56);
    {
      const int shape = std::clamp(static_cast<int>(val(st, MsLfoShape) + 0.5f), 0, 4);
      const double delay = val(st, MsLfoDelay, 0.2f), rate = std::max(0.05, static_cast<double>(val(st, MsLfoRate, 5)));
      const double span = std::max(1.0, delay * 1.5 + 3.0 / rate);  // seconds shown: the fade in and three cycles
      const float px0 = l0.x + cv.d(5.0f), px1 = l1.x - cv.d(5.0f), cy = (l0.y + l1.y) * 0.5f + cv.d(4.0f), amp = (l1.y - l0.y) * 0.32f;
      dusk::dashedLine(cv.dl, ImVec2(px0, cy), ImVec2(px1, cy), C.gridLine, cv.d(2.0f), cv.d(3.0f));
      constexpr int N = 200;
      ImVec2 pts[N + 1];
      static const double ex[9] = {0.4, -0.7, 0.9, -0.2, 0.6, -0.9, 0.1, 0.8, -0.4};
      for (int i = 0; i <= N; ++i) {
        const double tt = span * i / N, ph = tt * rate - std::floor(tt * rate);
        double lv;
        switch (shape) {
          case LfoSine: lv = std::sin(2.0 * 3.14159265358979323846 * ph); break;
          case LfoTriangle: lv = 1.0 - 4.0 * std::fabs(ph - 0.5); break;
          case LfoSquare: lv = ph < 0.5 ? 1.0 : -1.0; break;
          case LfoSaw: lv = 2.0 * ph - 1.0; break;
          default: lv = ex[static_cast<int>(std::floor(tt * rate)) % 9]; break;
        }
        lv *= delay > 1e-3 ? std::min(1.0, tt / delay) : 1.0;  // the delay fades the depth in (samplers_rt.h)
        pts[i] = ImVec2(px0 + (px1 - px0) * static_cast<float>(i) / N, cy - static_cast<float>(lv) * amp);
      }
      dusk::glowPoly(cv.dl, pts, N + 1, colLfo, cv.d(1.4f), C.dark);
      char b[24];
      std::snprintf(b, sizeof b, "%.2g s shown", span);
      duskx::tag(cv, x + w - 16, y + 42, b, C.textDim, true);
    }
    const float cell = 46.67f, ky = y + 104;
    auto cxAt = [&](int i) { return x + 10.0f + cell * (static_cast<float>(i) + 0.5f); };
    duskx::knobCompact(a, t, cv, MsLfoRate, cxAt(0), ky, 24, "Rate", cell - 2, colLfo, true, false, [](double q) {
      char b[16];
      std::snprintf(b, sizeof b, "%.2g Hz", q);
      return std::string(b);
    });
    duskx::knobCompact(a, t, cv, MsLfoDelay, cxAt(1), ky, 24, "Fade in", cell - 2, colLfo, false, false, [](double q) { return fmtSec(q); });
    duskx::knobCompact(a, t, cv, MsLfoPitch, cxAt(2), ky, 24, "Pitch", cell - 2, colLfo, false, false, [](double q) {
      return std::to_string(static_cast<int>(std::lround(q))) + " ct";
    });
    duskx::knobCompact(a, t, cv, MsLfoCutoff, cxAt(3), ky, 24, "Cutoff", cell - 2, colLfo, false, false, [](double q) {
      char b[16];
      std::snprintf(b, sizeof b, "%.1f oct", q);
      return std::string(b);
    });
    duskx::knobCompact(a, t, cv, MsLfoAmp, cxAt(4), ky, 24, "Volume", cell - 2, colLfo, false, false, fmtPct);
    duskx::knobCompact(a, t, cv, MsLfoPan, cxAt(5), ky, 24, "Pan", cell - 2, colLfo, false, false, fmtPct);
  }
  // Amp envelope (x 12..486, y 548..678) and mod envelope (x 494..968).
  for (int e = 0; e < 2; ++e) {
    const float x = e == 0 ? 12.0f : 494.0f, y = 548, w = 474;
    const ImU32 col = e == 0 ? colAmp : colMod;
    ImGui::PushID(500 + e);
    dusk::card(cv, x, y, w, 130);
    dusk::cardStripe(cv, x, y, w, col);
    dusk::cardTitle(cv, x + 10, y + 12, e == 0 ? "Amp envelope" : "Mod envelope", true, false);
    if (e == 1) duskx::tag(cv, x + w - 10, y + 15, "to cutoff (Filter) and pitch", C.textDim, true);
    auto [g0, g1] = dusk::well(cv, x + 10, y + 36, 170, 84);
    if (e == 0) envCurve(cv, g0, g1, val(st, MsAttack, 0.002f), val(st, MsHold), val(st, MsDecay, 1), val(st, MsSustain, 1), val(st, MsRelease, 0.3f), col, true);
    else envCurve(cv, g0, g1, val(st, MsModAttack, 0.005f), 0, val(st, MsModDecay, 0.6f), val(st, MsModSustain), val(st, MsModRelease, 0.3f), col, true);
    const float cell = 56.8f, kx0 = x + 186, ky = y + 52;
    auto cxAt = [&](int i) { return kx0 + cell * (static_cast<float>(i) + 0.5f); };
    if (e == 0) {
      duskx::knobCompact(a, t, cv, MsAttack, cxAt(0), ky, 30, "Attack", cell - 2, col, false, false, [](double q) { return fmtSec(q); });
      duskx::knobCompact(a, t, cv, MsHold, cxAt(1), ky, 30, "Hold", cell - 2, col, false, false, [](double q) { return fmtSec(q); });
      duskx::knobCompact(a, t, cv, MsDecay, cxAt(2), ky, 30, "Decay", cell - 2, col, false, false, [](double q) { return fmtSec(q); });
      duskx::knobCompact(a, t, cv, MsSustain, cxAt(3), ky, 30, "Sustain", cell - 2, col, true, false, fmtPct);
      duskx::knobCompact(a, t, cv, MsRelease, cxAt(4), ky, 30, "Release", cell - 2, col, false, false, [](double q) { return fmtSec(q); });
    } else {
      duskx::knobCompact(a, t, cv, MsModAttack, cxAt(0), ky, 30, "Attack", cell - 2, col, false, false, [](double q) { return fmtSec(q); });
      duskx::knobCompact(a, t, cv, MsModDecay, cxAt(1), ky, 30, "Decay", cell - 2, col, false, false, [](double q) { return fmtSec(q); });
      duskx::knobCompact(a, t, cv, MsModSustain, cxAt(2), ky, 30, "Sustain", cell - 2, col, false, false, fmtPct);
      duskx::knobCompact(a, t, cv, MsModRelease, cxAt(3), ky, 30, "Release", cell - 2, col, false, false, [](double q) { return fmtSec(q); });
      duskx::knobCompact(a, t, cv, MsModPitch, cxAt(4), ky, 30, "Pitch", cell - 2, col, true, false, [](double q) {
        char b[16];
        std::snprintf(b, sizeof b, "%+.1f st", q);
        return std::string(b);
      });
    }
    ImGui::PopID();
  }
}

// The SFZ view's skin: the theme's roles (the view keeps its own layout, 740 x 627 design px).
iskin::Palette sfzPalette() {
  const auto& P = theme::pal();
  iskin::Palette p;
  p.bgTop = P.surface900, p.bgBottom = P.surface900;
  p.panel = P.well, p.panelLine = P.line, p.rail = P.field;
  p.fill = theme::lit(P.led), p.fill2 = P.hot, p.fill3 = theme::lit(P.danger);
  p.cap = P.dark ? P.surface600 : P.surface700, p.handle = P.surface700;
  p.label = P.textDim, p.text = P.text, p.textDim = P.textDim;
  p.lcdBg = P.field, p.lcdText = P.text, p.led = theme::lit(P.led), p.ledOff = P.surface700;
  return p;
}

}  // namespace msui

void editorMultisampler(App& a, const PluginTarget& t, float width) {
  using namespace msui;
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  MsEd& ed = gMs[t.key()];
  View& v = gView[t.key()];
  ZoneMap m = currentMap(st);
  if (ed.sel >= static_cast<int>(m.zones.size())) ed.sel = static_cast<int>(m.zones.size()) - 1;
  if (ed.sel < 0 && !m.zones.empty()) ed.sel = 0;
  ImGui::PushID("gl.multisampler");
  const bool sfz = !m.sfzPath.empty();
  const dusk::Canvas cv = b2ed::begin(t, width, kW, kH, 40);  // B2: under the plugin header the band is the header's
  const auto& C = cv.c;
  PluginTarget tt = t;

  // ---- title band: disk and mapping tools at its right (B2: on the plugin header row under the header, in the
  // b2ed strip pass; the band is left out)
  if (b2ed::items(t)) {
    const float bw[9] = {52, 84, 66, 50, 50, 78, 64, 56, 70};
    float total = 0;
    for (int i = 0; i < 9; ++i)
      total += bw[i] + (total > 0 ? 6.0f : 0.0f);
    if (b2ed::frame(t)) duskx::titleBand(a, cv, "gl.multisampler", 0, 0, kW, total);
    float bx = kW - 12 - total;
    auto next = [&](int i) {
      const float x0 = bx;
      bx += bw[i] + 6.0f;
      return x0;
    };
    const bool addHit = samplerui::actionButton(a, cv, "##add", next(0), 8, bw[0], 24, "Add", "Add a sample as a zone (drop files on the zone list or on a key too)"); gsf::live::item("addZone"); if (addHit) {
      const bool am = ed.autoMapOnAdd;
      openDialog(a, "Add sample", kAudioExts, [&a, tt, am](const std::string& p) { addFiles(a, tt, {p}, false, am); });
    }
    const bool urlHit = samplerui::actionButton(a, cv, "##url", next(1), 8, bw[1], 24, "From URL",  "Import from URL: a web link's audio added as a zone (each item of a playlist as its own zone)"); gsf::live::item("importUrl"); if (urlHit)
      urlimportui::openForPlugin(a, t, 0);  // File > Import from URL, loading straight into this plugin
    const bool folderHit = samplerui::actionButton(a, cv, "##folder", next(2), 8, bw[2], 24, "Folder", "Load a folder of samples (replaces the zones, mapped by their names)"); gsf::live::item("loadFolder"); if (folderHit) {
      openDialog(a, "Load folder of samples", {"/"}, [&a, tt](const std::string& dir) {
        std::vector<std::string> files;
        std::error_code ec;
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
          if (isAudioFile(it->path().string())) files.push_back(it->path().string());
        std::sort(files.begin(), files.end());
        if (files.empty()) a.notify("No audio files in " + dir, true);
        addFiles(a, tt, files, true, true);
      });
    }
    if (samplerui::actionButton(a, cv, "##sf2", next(3), 8, bw[3], 24, "SF2", "Load a SoundFont (its first patch; choose others from its list)", !m.sf2Path.empty())) {
      openDialog(a, "Load SoundFont", {".sf2"}, [&a, tt](const std::string& p) {
        std::string err;
        ZoneMap nm = sf2PresetMap(p, 0, &err);
        if (nm.sf2Path.empty()) {
          a.notify(err.empty() ? "Cannot read " + p : err, true);
          return;
        }
        gMs[tt.key()].sel = 0;
        commitMap(a, tt, nm, "load soundfont");
      });
    }
    if (samplerui::actionButton(a, cv, "##sfz", next(4), 8, bw[4], 24, "SFZ", "Load an SFZ instrument (it plays as it is)", sfz)) {
      openDialog(a, i18n::tr("Load SFZ instrument"), {".sfz"}, [&a, tt](const std::string& p) {
        const PluginState* cur = tt.state(a.doc.song());
        if (!cur) return;
        PluginState ns = *cur;
        ns.data = p;
        setPluginState(a, tt, ns, "load SFZ instrument");
      });
    }
    const bool autoHit = samplerui::actionButton(a, cv, "##auto", next(5), 8, bw[5], 24, "Auto-map", "Map the zones by the note names in their files (velocity layers for equal roots)"); gsf::live::item("autoMap"); if (autoHit && !sfz)
      autoMap(m.zones), commitMap(a, t, m, "auto-map zones");
    if (samplerui::actionButton(a, cv, "##drum", next(6), 8, bw[6], 24, "Drums", "Map the zones one key each from C2 (a drum kit)") && !sfz)
      mapAsDrumKit(m.zones, 36), commitMap(a, t, m, "map zones as drum kit");
    const bool clearHit = samplerui::actionButton(a, cv, "##clear", next(7), 8, bw[7], 24, "Clear", "Remove every zone"); gsf::live::item("clearZones"); if (clearHit) {
      ZoneMap e;
      commitMap(a, t, e, "clear zones");
    }
    if (samplerui::actionButton(a, cv, "##fact", next(8), 8, bw[8], 24, "Factory", "Back to the factory multisample (the Factory set chooses which)") &&
        !st.data.empty()) {
      PluginState ns = st;
      ns.data.clear();
      setPluginState(a, t, ns, "use factory multisample");
    }
  }
  if (b2ed::inStrip()) {
    ImGui::PopID();
    return;
  }

  if (sfz) {  // K-144: an SFZ instrument: its own view under the title band, at its own design size
    const float sx = 12, sw = 740.0f * (kH - 56.0f) / 627.0f;
    ImGui::SetCursorScreenPos(cv.p(sx, 48));
    iskin::Skin k = iskin::begin(cv.d(sw), 740, 627, sfzPalette());
    sfzPanels(a, t, k, m);
    // Output column: volume (the SFZ player's level) and velocity.
    iskin::bevel(k, 691, 396, 38, 225, theme::pal().surface800, k.c.panelLine, 2);
    iskin::text(k, 691, 398, 38, 12, "OUT", 9, k.c.label, 1, false, true);
    iskin::slider(a, t, k, MsVolume, 697, 412, 26, 150, k.c.fill, false);
    // K-535: an SFZ instrument sets its own velocity response (amp_veltrack), so this wheel, which acts on
    // mapped zones only, is shown greyed and does not take input here.
    ImGui::BeginDisabled();
    iskin::wheel(a, t, k, MsVelAmp, 697, 572, 26, k.c.textDim);
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      a.setHint("Velocity: set by the SFZ instrument itself; this wheel only shapes mapped zones");
    iskin::text(k, 691, 600, 38, 12, "VEL", 9, k.c.textDim, 1, false, true);
    (void)C;
  } else {
    zonesCard(a, t, cv, st, m, ed, v);
    zoneCard(a, t, cv, st, m, ed, v);
    programCards(a, t, cv, st);
  }
  dusk::end(cv);
  ImGui::PopID();
}
