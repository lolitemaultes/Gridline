// Gridline — Drum Rack (gl.drumrack) editor (clean-room).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "../core/I18n.h"
#include "../core/PluginInfo.h"
#include "../core/PluginParams.h"
#include "../core/Platform.h"
#include "PluginEditorsCommon.h"
#include "PluginUI.h"
#include "../packs/modulation/modulation_ui.h"

namespace gl {
bool drawInstrumentEditorJ2(App& a, const PluginTarget& t, float width);
namespace {
using namespace pp;

struct FxSlotCfg { std::string type; PluginState state; };
struct PadCfg {
  std::string type = "gl.sampler";
  PluginState state = defaultPluginState("gl.sampler");
  std::vector<FxSlotCfg> fx;
};
struct MacroMap { int macro=0,pad=0,field=0; float min=0,max=1; };
struct RackExtra {
  float macros[8] = {0,0,0,0,0,0,0,0};
  std::string macroNames[8] = {"Macro 1","Macro 2","Macro 3","Macro 4","Macro 5","Macro 6","Macro 7","Macro 8"};
  std::vector<MacroMap> maps;
};

static std::string drEsc(const std::string& in) {
  std::string out; out.reserve(in.size());
  for (char c : in) {
    if (c == '%') out += "%25";
    else if (c == '\n') out += "%0A";
    else if (c == '\r') out += "%0D";
    else if (c == '\t') out += "%09";
    else out += c;
  }
  return out;
}
static std::string drUnesc(const std::string& in) {
  std::string out; out.reserve(in.size());
  for (size_t i = 0; i < in.size(); ++i) {
    if (in[i] == '%' && i + 2 < in.size()) {
      auto hex = [&](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return 10 + c - 'a';
        if (c >= 'A' && c <= 'F') return 10 + c - 'A';
        return -1;
      };
      int h1 = hex(in[i + 1]), h2 = hex(in[i + 2]);
      if (h1 >= 0 && h2 >= 0) { out += static_cast<char>((h1 << 4) | h2); i += 2; continue; }
    }
    out += in[i];
  }
  return out;
}

static std::string noteNameLocal(int n) {
  return ed::noteName(std::clamp(n, 0, 127));
}

static std::vector<PadCfg> parse(const std::string& data, RackExtra* extra = nullptr) {
  std::vector<PadCfg> pads(static_cast<size_t>(kDrumRackPads));
  for (auto& p : pads) { p.type = "gl.sampler"; p.state = defaultPluginState("gl.sampler"); }
  if (extra) *extra = RackExtra{};
  if (data.rfind("DR1", 0) != 0) return pads;
  size_t pos = 0;
  while (pos < data.size()) {
    size_t eol = data.find('\n', pos);
    if (eol == std::string::npos) eol = data.size();
    std::string line = data.substr(pos, eol - pos);
    pos = eol + 1;
    if (extra && line.rfind("M\t", 0) == 0) {
      std::string pstr = line.substr(2); size_t p2=0; int mi=0;
      while(p2<pstr.size() && mi<8){ while(p2<pstr.size()&&pstr[p2]==' ')++p2; if(p2>=pstr.size())break; size_t q=p2; while(q<pstr.size()&&pstr[q]!=' ')++q; extra->macros[mi++]=std::strtof(pstr.substr(p2,q-p2).c_str(),nullptr); p2=q; }
      continue;
    }
    if (extra && line.rfind("MAP\t", 0) == 0) {
      std::vector<std::string> parts; size_t start=0; while(start<=line.size()){ size_t tab=line.find('\t',start); if(tab==std::string::npos){ parts.push_back(line.substr(start)); break;} parts.push_back(line.substr(start,tab-start)); start=tab+1; }
      if (parts.size()>=6) { MacroMap mm; mm.macro=std::atoi(parts[1].c_str()); mm.pad=std::atoi(parts[2].c_str()); mm.field=std::atoi(parts[3].c_str()); mm.min=std::strtof(parts[4].c_str(),nullptr); mm.max=std::strtof(parts[5].c_str(),nullptr); extra->maps.push_back(mm); }
      continue;
    }
    if (line.rfind("FX\t", 0) == 0) {
      std::vector<std::string> parts; size_t start=0; while(start<=line.size()){ size_t tab=line.find('\t',start); if(tab==std::string::npos){ parts.push_back(line.substr(start)); break;} parts.push_back(line.substr(start,tab-start)); start=tab+1; }
      if (parts.size()>=7) {
        int pidx=std::atoi(parts[1].c_str()); int slot=std::atoi(parts[2].c_str());
        if (pidx>=0 && pidx<kDrumRackPads && slot>=0 && slot<16) {
          FxSlotCfg fx; fx.type=drUnesc(parts[3]); fx.state.type=fx.type; fx.state.data=drUnesc(parts[4]); fx.state.ins=drUnesc(parts[5]);
          std::vector<float> fxp; const std::string& fxpstr=parts[6]; size_t p2=0; while(p2<fxpstr.size()){ while(p2<fxpstr.size()&&fxpstr[p2]==' ')++p2; if(p2>=fxpstr.size())break; size_t q=p2; while(q<fxpstr.size()&&fxpstr[q]!=' ')++q; fxp.push_back(std::strtof(fxpstr.substr(p2,q-p2).c_str(),nullptr)); p2=q; }
          fx.state.params=std::move(fxp); if(!fx.type.empty()) normalizePluginState(fx.state);
          auto &ppp=pads[(size_t)pidx]; if ((size_t)slot >= ppp.fx.size()) ppp.fx.resize((size_t)slot+1); ppp.fx[(size_t)slot]=std::move(fx);
        }
      }
      continue;
    }
    if (line.rfind("P\t", 0) != 0) continue;
    std::vector<std::string> parts; size_t start = 0;
    while (start <= line.size()) { size_t tab=line.find('\t',start); if(tab==std::string::npos){ parts.push_back(line.substr(start)); break;} parts.push_back(line.substr(start,tab-start)); start=tab+1; }
    if (parts.size() < 6) continue;
    int idx = std::atoi(parts[1].c_str());
    if (idx < 0 || idx >= kDrumRackPads) continue;
    PadCfg ps;
    ps.type = parts[2].empty() ? "gl.sampler" : parts[2];
    ps.state.type = ps.type;
    ps.state.data = drUnesc(parts[3]);
    ps.state.ins = drUnesc(parts[4]);
    std::vector<float> params; const std::string& pstr = parts[5];
    size_t p2 = 0;
    while (p2 < pstr.size()) { while (p2 < pstr.size() && pstr[p2] == ' ') ++p2; if (p2>=pstr.size()) break; size_t q=p2; while(q<pstr.size() && pstr[q]!=' ') ++q; params.push_back(std::strtof(pstr.substr(p2,q-p2).c_str(), nullptr)); p2=q; }
    ps.state.params = std::move(params);
    normalizePluginState(ps.state);
    if (parts.size() >= 10) {
      FxSlotCfg fx;
      fx.type = drUnesc(parts[6]);
      fx.state.type = fx.type;
      fx.state.data = drUnesc(parts[7]);
      fx.state.ins = drUnesc(parts[8]);
      std::vector<float> fxp; const std::string& fxpstr = parts[9];
      size_t f2=0; while(f2<fxpstr.size()){ while(f2<fxpstr.size()&&fxpstr[f2]==' ')++f2; if(f2>=fxpstr.size())break; size_t q=f2; while(q<fxpstr.size()&&fxpstr[q]!=' ')++q; fxp.push_back(std::strtof(fxpstr.substr(f2,q-f2).c_str(),nullptr)); f2=q; }
      fx.state.params = std::move(fxp);
      if (!fx.type.empty()) { normalizePluginState(fx.state); ps.fx.push_back(std::move(fx)); }
    }
    pads[static_cast<size_t>(idx)] = std::move(ps);
  }
  return pads;
}

static std::string serialize(const std::vector<PadCfg>& pads, const RackExtra* extra = nullptr) {
  std::string out = "DR1\n";
  if (extra) {
    out += "M\t";
    for (int i=0;i<8;++i){ if(i) out+=' '; out += std::to_string(extra->macros[i]); }
    out += "\n";
    for (const auto& mm : extra->maps) {
      out += "MAP\t" + std::to_string(mm.macro) + "\t" + std::to_string(mm.pad) + "\t" + std::to_string(mm.field) + "\t" + std::to_string(mm.min) + "\t" + std::to_string(mm.max) + "\n";
    }
  }
  for (int i = 0; i < static_cast<int>(pads.size()) && i < kDrumRackPads; ++i) {
    const auto& ps = pads[static_cast<size_t>(i)];
    out += "P\t"; out += std::to_string(i); out += '\t';
    out += ps.state.type.empty() ? ps.type : ps.state.type; out += '\t';
    out += drEsc(ps.state.data); out += '\t';
    out += drEsc(ps.state.ins); out += '\t';
    for (size_t k = 0; k < ps.state.params.size(); ++k) { if (k) out += ' '; out += std::to_string(ps.state.params[k]); }
    const FxSlotCfg emptyFx;
    const auto& fx0 = ps.fx.empty() ? emptyFx : ps.fx[0];
    out += '\t'; out += drEsc(fx0.type);
    out += '\t'; out += drEsc(fx0.state.data);
    out += '\t'; out += drEsc(fx0.state.ins);
    out += '\t';
    for (size_t k = 0; k < fx0.state.params.size(); ++k) { if (k) out += ' '; out += std::to_string(fx0.state.params[k]); }
    out += '\n';
    for (size_t si=1; si<ps.fx.size(); ++si) {
      const auto& fx = ps.fx[si]; if (fx.type.empty()) continue;
      out += "FX\t" + std::to_string(i) + "\t" + std::to_string(si) + "\t" + drEsc(fx.type) + "\t" + drEsc(fx.state.data) + "\t" + drEsc(fx.state.ins) + "\t";
      for (size_t k=0;k<fx.state.params.size();++k){ if(k) out+=' '; out+=std::to_string(fx.state.params[k]); }
      out += '\n';
    }
  }
  return out;
}

static const char* childTypeLabel(const std::string& type) {
  const PluginInfo* info = findPlugin(type);
  if (info) return info->name.c_str();
  return type.empty() ? "(none)" : type.c_str();
}

static bool isEmptyPad(const PadCfg& pc) {
  return pc.type == "gl.sampler" && pc.state.data.empty() && pc.fx.empty();
}

static std::vector<const PluginInfo*> generatorChoices() {
  std::vector<const PluginInfo*> out;
  auto groups = catalogGroups(PluginKind::Generator);
  for (const auto& g : groups) for (auto* p : g.items) if (p) out.push_back(p);
  return out;
}

static int padNoteFor(int pad, const PluginState& rack) {
  int idx = drPad(pad, DRNote);
  int n = (idx >= 0 && (size_t)idx < rack.params.size()) ? (int)std::lround(rack.params[(size_t)idx]) : -1;
  if (n >= 0) return std::clamp(n, 0, 127);
  return std::clamp(48 + pad, 0, 127);
}

static void chooseSample(App& a, const std::string& current, std::function<void(const std::string&)> ok) {
  a.fileDialog = {};
  a.fileDialog.open = true;
  a.fileDialog.title = "Choose sample";
  const char* home = gl::platform::homeEnv();
  a.fileDialog.dir = current.empty() || current.rfind("builtin:", 0) == 0 ? (home ? home : ".") : std::filesystem::path(current).parent_path().string();
  a.fileDialog.exts = audioFileExtensions();
  a.fileDialog.onOk = std::move(ok);
}

} // namespace

bool drawDrumRackEditorJ2(App& a, const PluginTarget& t, float /*width*/) {
  const PluginState* st = t.state(a.doc.song());
  if (!st || st->type != "gl.drumrack") return false;
  PluginState rack = *st;
  static int selectedPad = 0;
  static int view = 0; // 0 Pads,1 Mixer,2 Chain,3 Macro
  static bool fold = false;
  static int bank = 0; // 0..3 => 16 pads each
  selectedPad = std::clamp(selectedPad, 0, kDrumRackPads - 1);
  bank = std::clamp(bank, 0, 3);
  RackExtra extra; auto pads = parse(rack.data, &extra);

  auto setP = [&](int pad, int field, float v) {
    PluginState ns = rack; int idx = drPad(pad, field); if (idx < 0) return;
    if ((size_t)idx >= ns.params.size()) ns.params.resize((size_t)idx + 1, 0.0f);
    ns.params[(size_t)idx] = v; setPluginState(a, t, ns, "drum rack pad");
  };
  auto pget = [&](int pad, int field, float def=0.0f) -> float {
    int idx = drPad(pad, field); return (idx >= 0 && (size_t)idx < rack.params.size()) ? rack.params[(size_t)idx] : def;
  };
  auto commitPads = [&](const std::vector<PadCfg>& ps, const char* label) {
    PluginState ns = rack; ns.data = serialize(ps, &extra); setPluginState(a, t, ns, label);
  };

  ImGui::PushID("drumrack");
  const float bodyH = 360.0f;
  const float leftW = 420.0f;

  // Workspace 1 (left, main)
  ImGui::BeginChild("dr_ws1", ImVec2(leftW, bodyH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

  const char* tabs[] = {"Pads","Mixer","Chain","Macro"};
  for (int i=0;i<4;++i) { if (i) ImGui::SameLine(); bool on=(view==i); if(on) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive)); if(ImGui::SmallButton(tabs[i])) view=i; if(on) ImGui::PopStyleColor(); }

  // banks + swing + humanize + fold
  {
    ImGui::TextDisabled("BANK"); ImGui::SameLine();
    const char* banks[] = {"C3","C4","C5","C6"};
    for (int b=0;b<4;++b) { if(b) ImGui::SameLine(); bool on=(bank==b); if(on) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive)); if(ImGui::SmallButton(banks[b])) { bank=b; } if(on) ImGui::PopStyleColor(); }
    ImGui::SameLine(0,16);
    float swing = ((size_t)DRSwing < rack.params.size()) ? rack.params[DRSwing] : 0.0f;
    float hum = ((size_t)DRHumanize < rack.params.size()) ? rack.params[DRHumanize] : 0.0f;
    ImGui::SetNextItemWidth(70); if (ImGui::SliderFloat("SWING##drs", &swing, 0.0f, 1.0f, "%.0f%%")) { PluginState ns=rack; if(ns.params.size()>(size_t)DRSwing) ns.params[DRSwing]=swing; setPluginState(a,t,ns,"drum rack swing"); }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(80); if (ImGui::SliderFloat("HUMANIZE##drh", &hum, 0.0f, 1.0f, "%.0f%%")) { PluginState ns=rack; if(ns.params.size()>(size_t)DRHumanize) ns.params[DRHumanize]=hum; setPluginState(a,t,ns,"drum rack humanize"); }
    ImGui::SameLine(0,10);
    if (ImGui::SmallButton(fold?"Unfold":"Fold")) fold=!fold;
  }

  ImGui::Spacing();

  if (view == 0) {
    const float padW = 96.0f, padH = 64.0f;
    const int bankOffset = bank * 16;
    for (int row = 0; row < 4; ++row) {
      for (int col = 0; col < 4; ++col) {
        int local = (3 - row) * 4 + col; // bottom-left = 1 within bank
        int pad = bankOffset + local;
        if (pad < 0 || pad >= kDrumRackPads) { ImGui::Dummy(ImVec2(padW,padH)); if(col<3) ImGui::SameLine(); continue; }
        if (fold && isEmptyPad(pads[(size_t)pad])) { ImGui::Dummy(ImVec2(padW,padH)); if(col<3) ImGui::SameLine(); continue; }
        ImGui::PushID(pad);
        bool sel = (selectedPad == pad);
        const auto& pc = pads[(size_t)pad];
        std::string name = pc.type;
        if (name.rfind("gl.",0)==0) name = name.substr(3);
        if (pc.type == "gl.sampler" && !pc.state.data.empty()) name = std::filesystem::path(pc.state.data).stem().string();
        if (name.size() > 10) name = name.substr(0,10);
        std::string note = noteNameLocal(padNoteFor(pad, rack));
        std::string label = note + "\n" + name;
        if (sel) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
        ImGui::Button(label.c_str(), ImVec2(padW, padH));
        if (ImGui::IsItemClicked()) selectedPad = pad;
        {
          int midi = padNoteFor(pad, rack);
          if (ImGui::IsItemActivated() && t.isChannel()) {
            const Channel* self = a.doc.song().channel(t.owner);
            ObjectId target = t.owner; int outNote = midi;
            if (self && self->group >= 0) {
              std::vector<ObjectId> members;
              for (const auto& mc : a.doc.song().channels) if (mc.group == self->group && mc.id != t.owner && !mc.rackHidden) members.push_back(mc.id);
              if (pad >= 0 && pad < (int)members.size()) target = members[(size_t)pad];
            }
            a.engine.noteOn(target, outNote, 0.9f);
          }
          if (ImGui::IsItemDeactivated() && t.isChannel()) {
            const Channel* self = a.doc.song().channel(t.owner);
            ObjectId target = t.owner; int outNote = midi;
            if (self && self->group >= 0) {
              std::vector<ObjectId> members;
              for (const auto& mc : a.doc.song().channels) if (mc.group == self->group && mc.id != t.owner && !mc.rackHidden) members.push_back(mc.id);
              if (pad >= 0 && pad < (int)members.size()) target = members[(size_t)pad];
            }
            a.engine.noteOff(target, outNote);
          }
        }
        if (ImGui::BeginDragDropTarget()) {
          selectedPad = pad;
          if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("GL_FILE")) {
            std::string path(static_cast<const char*>(pl->Data), (size_t)pl->DataSize);
            while(!path.empty() && path.back()=='\0') path.pop_back();
            if(!path.empty()) { PluginState ns=rack; RackExtra ex2; auto ps=parse(ns.data,&ex2); ps[(size_t)pad].type="gl.sampler"; ps[(size_t)pad].state=defaultPluginState("gl.sampler"); ps[(size_t)pad].state.data=path; ns.data=serialize(ps,&ex2); setPluginState(a,t,ns,"drum rack drop sample"); selectedPad=pad; }
          }
          ImGui::EndDragDropTarget();
        }
        if (ImGui::BeginPopupContextItem()) {
          selectedPad = pad;
          if (ImGui::MenuItem("Load sample...")) { chooseSample(a, pc.state.data, [&, psel = pad](const std::string& p) { PluginState ns=*t.state(a.doc.song()); RackExtra ex2; auto ps=parse(ns.data,&ex2); ps[(size_t)psel].type="gl.sampler"; ps[(size_t)psel].state=defaultPluginState("gl.sampler"); ps[(size_t)psel].state.data=p; ns.data=serialize(ps,&ex2); setPluginState(a,t,ns,"drum rack sample"); }); }
          if (ImGui::BeginMenu("Set instrument")) {
            for (const auto& group : catalogGroups(PluginKind::Generator)) {
              if (ImGui::BeginMenu(group.category.c_str())) {
                for (const PluginInfo* pi : group.items) { if(!pi) continue; if(ImGui::MenuItem(pi->name.c_str())) { PluginState ns=*t.state(a.doc.song()); RackExtra ex2; auto ps=parse(ns.data,&ex2); ps[(size_t)pad].type=pi->type; ps[(size_t)pad].state=defaultPluginState(pi->type); ns.data=serialize(ps,&ex2); setPluginState(a,t,ns,"drum rack child type"); } }
                ImGui::EndMenu();
              }
            }
            auto dyn = dynamicPlugins();
            if (!dyn.empty() && ImGui::BeginMenu("Plugins (3rd party)")) {
              for (const PluginInfo* pi : dyn) { if(!pi || pi->kind!=PluginKind::Generator) continue; if(ImGui::MenuItem(pi->name.c_str())) { PluginState ns=*t.state(a.doc.song()); RackExtra ex2; auto ps=parse(ns.data,&ex2); ps[(size_t)pad].type=pi->type; ps[(size_t)pad].state=defaultPluginState(pi->type); ns.data=serialize(ps,&ex2); setPluginState(a,t,ns,"drum rack child type"); } }
              ImGui::EndMenu();
            }
            ImGui::EndMenu();
          }
          if (ImGui::MenuItem("Clear pad")) { PluginState ns=*t.state(a.doc.song()); RackExtra ex2; auto ps=parse(ns.data,&ex2); ps[(size_t)pad]=PadCfg{}; ns.data=serialize(ps,&ex2); setPluginState(a,t,ns,"drum rack clear pad"); }
          ImGui::EndPopup();
        }
        if (sel) ImGui::PopStyleColor();
        if (col < 3) ImGui::SameLine();
        ImGui::PopID();
      }
    }
  } else if (view == 1) {
    // Mixer: only pads with an instrument on them
    bool any = false;
    for (int pad=0; pad<kDrumRackPads; ++pad) {
      if (isEmptyPad(pads[(size_t)pad])) continue;
      any = true;
      ImGui::PushID(pad);
      bool sel = (selectedPad == pad);
      std::string lbl = noteNameLocal(padNoteFor(pad, rack));
      if (ImGui::Selectable(lbl.c_str(), sel, 0, ImVec2(34,0))) selectedPad = pad;
      ImGui::SameLine(); ImGui::Text("%-9s", childTypeLabel(pads[(size_t)pad].type));
      ImGui::SameLine(140); float gain=pget(pad,DRGain,0.8f); ImGui::SetNextItemWidth(90); if (ImGui::SliderFloat("##g",&gain,0,2,"Vol %.2f")) setP(pad,DRGain,gain);
      ImGui::SameLine(); float pan=pget(pad,DRPan,0.0f); ImGui::SetNextItemWidth(80); if (ImGui::SliderFloat("##p",&pan,-1,1,"Pan %.2f")) setP(pad,DRPan,pan);
      ImGui::SameLine(); bool mute=pget(pad,DRMute,0)>=0.5f; if (ImGui::Checkbox("M##m",&mute)) setP(pad,DRMute,mute?1.f:0.f);
      ImGui::SameLine(); bool solo=pget(pad,DRSolo,0)>=0.5f; if (ImGui::Checkbox("S##s",&solo)) setP(pad,DRSolo,solo?1.f:0.f);
      ImGui::PopID();
    }
    if (!any) ImGui::TextDisabled("No instruments loaded.");
  } else if (view == 2) {
    const auto& pc = pads[(size_t)selectedPad];
    ImGui::Text("Pad %s chain", noteNameLocal(padNoteFor(selectedPad, rack)).c_str());
    ImGui::Separator();
    ImGui::BulletText("Instrument: %s", childTypeLabel(pc.type));
    ImGui::SameLine();
    if (ImGui::SmallButton("+ FX")) {
      PluginState ns=rack; RackExtra ex2; auto ps=parse(ns.data,&ex2);
      ps[(size_t)selectedPad].fx.push_back(FxSlotCfg{});
      ns.data=serialize(ps,&ex2); setPluginState(a,t,ns,"drum rack add fx");
    }
    // FX slots
    for (size_t si=0; si<pc.fx.size(); ++si) {
      ImGui::PushID((int)si);
      const auto& fx = pc.fx[si];
      const char* fxName = fx.type.empty() ? "(empty slot)" : childTypeLabel(fx.type);
      ImGui::SetNextItemWidth(220);
      std::string comboId = std::string("##drfx") + std::to_string(si);
      if (ImGui::BeginCombo(comboId.c_str(), fxName)) {
        if (ImGui::Selectable("(none)", fx.type.empty())) { PluginState ns=rack; RackExtra ex2; auto ps=parse(ns.data,&ex2); if (si<ps[(size_t)selectedPad].fx.size()) ps[(size_t)selectedPad].fx.erase(ps[(size_t)selectedPad].fx.begin()+si); ns.data=serialize(ps,&ex2); setPluginState(a,t,ns,"drum rack remove fx"); ImGui::EndCombo(); ImGui::PopID(); break; }
        for (const auto& group : catalogGroups(PluginKind::Effect)) {
          ImGui::Selectable((std::string("-- ") + group.category + " --").c_str(), false, ImGuiSelectableFlags_Disabled);
          for (const PluginInfo* pi : group.items) { if(!pi) continue; bool sel=(fx.type==pi->type); if(ImGui::Selectable(pi->name.c_str(), sel)) { PluginState ns=rack; RackExtra ex2; auto ps=parse(ns.data,&ex2); if(si>=ps[(size_t)selectedPad].fx.size()) ps[(size_t)selectedPad].fx.resize(si+1); ps[(size_t)selectedPad].fx[si].type=pi->type; ps[(size_t)selectedPad].fx[si].state=defaultPluginState(pi->type); ns.data=serialize(ps,&ex2); setPluginState(a,t,ns,"drum rack pad fx"); } }
        }
        ImGui::EndCombo();
      }
      ImGui::SameLine();
      if (ImGui::SmallButton("X")) { PluginState ns=rack; RackExtra ex2; auto ps=parse(ns.data,&ex2); if (si<ps[(size_t)selectedPad].fx.size()) ps[(size_t)selectedPad].fx.erase(ps[(size_t)selectedPad].fx.begin()+si); ns.data=serialize(ps,&ex2); setPluginState(a,t,ns,"drum rack remove fx"); ImGui::PopID(); break; }
      // params for selected fx slot (compact)
      if (!fx.type.empty()) {
        const PluginInfo* fpi = findPlugin(fx.type);
        if (fpi && !fpi->params.empty()) {
          ImGui::Indent();
          int show = std::min<int>((int)fpi->params.size(), 6);
          for (int i=0;i<show;++i) { const auto& pd=fpi->params[(size_t)i]; float v=(i<(int)fx.state.params.size())?fx.state.params[(size_t)i]:(float)pd.def; std::string pid = std::string("##fxp")+std::to_string((int)si)+"_"+std::to_string(i); ImGui::SetNextItemWidth(180); if (ImGui::SliderFloat((pd.name+pid).c_str(), &v, (float)pd.min, (float)pd.max)) { PluginState ns=rack; RackExtra ex2; auto ps=parse(ns.data,&ex2); if(si>=ps[(size_t)selectedPad].fx.size()) ps[(size_t)selectedPad].fx.resize(si+1); if((size_t)i>=ps[(size_t)selectedPad].fx[si].state.params.size()) ps[(size_t)selectedPad].fx[si].state.params.resize((size_t)i+1); ps[(size_t)selectedPad].fx[si].state.params[(size_t)i]=v; ps[(size_t)selectedPad].fx[si].state.type=ps[(size_t)selectedPad].fx[si].type; normalizePluginState(ps[(size_t)selectedPad].fx[si].state); ns.data=serialize(ps,&ex2); setPluginState(a,t,ns,"drum rack pad fx param"); } }
          ImGui::Unindent();
        }
      }
      ImGui::PopID();
    }
  } else {
    // Macro: 8 knobs
    ImGui::TextDisabled("MACROS");
    for (int row=0; row<2; ++row) {
      for (int col=0; col<4; ++col) {
        int m = row*4+col;
        ImGui::PushID(m);
        float v = extra.macros[m];
        ImGui::BeginGroup();
        if (ImGui::VSliderFloat("##knob", ImVec2(44, 72), &v, 0.0f, 1.0f, "%.2f")) {
          RackExtra exKeep=extra; exKeep.macros[m]=v; PluginState ns=rack; ns.data=serialize(pads,&exKeep); extra=exKeep; setPluginState(a,t,ns,"drum rack macro");
        }
        ImGui::TextDisabled("%s", extra.macroNames[m].c_str());
        ImGui::EndGroup();
        if (col<3) ImGui::SameLine(0,18);
        ImGui::PopID();
      }
    }
    ImGui::Separator();
    ImGui::TextDisabled("Mappings (macro -> pad/param)");
    if (ImGui::SmallButton("+ Map")) { extra.maps.push_back({0, selectedPad, 0, 0.0f, 2.0f}); PluginState ns=rack; ns.data=serialize(pads,&extra); setPluginState(a,t,ns,"drum rack macro map"); }
    ImGui::SameLine();
    if (ImGui::SmallButton("Save maps")) { PluginState ns=rack; ns.data=serialize(pads,&extra); setPluginState(a,t,ns,"drum rack macro map"); }
    for (size_t i=0;i<extra.maps.size();++i) {
      auto& mm=extra.maps[i]; ImGui::PushID((int)i);
      ImGui::SetNextItemWidth(45); ImGui::InputInt("M##m",&mm.macro); mm.macro=std::clamp(mm.macro,0,7);
      ImGui::SameLine(); ImGui::SetNextItemWidth(55); ImGui::InputInt("Pad##p",&mm.pad); mm.pad=std::clamp(mm.pad,0,kDrumRackPads-1);
      ImGui::SameLine(); ImGui::SetNextItemWidth(110); const char* fields[]={"Gain","Pan","Tune","Decay","Child param","FX1 param","FX slot param"}; int fsel=(mm.field>=300?6:(mm.field>=200?5:(mm.field>=100?4:mm.field))); if(ImGui::Combo("##f",&fsel,fields,7)){ if(fsel<4) mm.field=fsel; else if(fsel==4) mm.field=100; else if(fsel==5) mm.field=200; else mm.field=300; }
      ImGui::SameLine(); ImGui::SetNextItemWidth(55); ImGui::InputInt("Idx##i",&mm.field);
      ImGui::SameLine(); ImGui::SetNextItemWidth(55); ImGui::InputFloat("Min##mn",&mm.min);
      ImGui::SameLine(); ImGui::SetNextItemWidth(55); ImGui::InputFloat("Max##mx",&mm.max);
      ImGui::SameLine(); if (ImGui::SmallButton("X")) { extra.maps.erase(extra.maps.begin()+i); PluginState ns=rack; ns.data=serialize(pads,&extra); setPluginState(a,t,ns,"drum rack macro map"); ImGui::PopID(); break; }
      ImGui::PopID();
    }
    ImGui::TextDisabled("Tip: Idx 100+N = child param N, 200+N = FX1 param N, 300+slot*100+N = FX slot param.");
  }
  ImGui::EndChild();

  ImGui::SameLine();

  // Workspace 2 (right, pad properties)
  ImGui::BeginChild("dr_ws2", ImVec2(210.0f, bodyH), true);
  const auto& cfg = pads[(size_t)selectedPad];
  ImGui::TextUnformatted(childTypeLabel(cfg.type)); // plugin name at top
  ImGui::TextDisabled("Pad %s", noteNameLocal(padNoteFor(selectedPad, rack)).c_str());
  ImGui::Separator();

  float gain = pget(selectedPad, DRGain, 0.8f);
  ImGui::TextDisabled("Volume"); ImGui::SetNextItemWidth(-1);
  if (ImGui::SliderFloat("##vol", &gain, 0.0f, 2.0f, "%.2f")) setP(selectedPad, DRGain, gain);

  float pan  = pget(selectedPad, DRPan, 0.0f);
  ImGui::TextDisabled("Pan"); ImGui::SetNextItemWidth(-1);
  if (ImGui::SliderFloat("##pan", &pan, -1.0f, 1.0f, "%.2f")) setP(selectedPad, DRPan, pan);

  float tune = pget(selectedPad, DRTune, 0.0f);
  ImGui::TextDisabled("Tune"); ImGui::SetNextItemWidth(-1);
  if (ImGui::SliderFloat("##tune", &tune, -48.0f, 48.0f, "%.1f st")) setP(selectedPad, DRTune, tune);

  float dec  = pget(selectedPad, DRDecay, 10.0f);
  ImGui::TextDisabled("Decay"); ImGui::SetNextItemWidth(-1);
  if (ImGui::SliderFloat("##decay", &dec, 0.01f, 30.0f, "%.2f s")) setP(selectedPad, DRDecay, dec);

  ImGui::TextDisabled("Choke");
  int choke = (int)std::lround(pget(selectedPad, DRChoke, 0.0f));
  const char* chokeNames[] = {"Off","1","2","3","4"};
  for (int c=0;c<5;++c) { if(c) ImGui::SameLine(); bool on=(choke==c); if(on) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive)); if(ImGui::SmallButton(chokeNames[c])) setP(selectedPad, DRChoke, (float)c); if(on) ImGui::PopStyleColor(); }

  ImGui::Spacing();
  if (ImGui::Button("Open plugin", ImVec2(-1, 0))) { ImGui::OpenPopup("Pad instrument"); }
  if (ImGui::BeginPopup("Pad instrument")) {
    PluginState rackNow = *t.state(a.doc.song());
    RackExtra ex2; auto ps = parse(rackNow.data, &ex2);
    auto& pc2 = ps[(size_t)selectedPad];
    ImGui::Text("Pad %s - %s", noteNameLocal(padNoteFor(selectedPad, rackNow)).c_str(), childTypeLabel(pc2.type));
    ImGui::Separator();
    if (pc2.type == "gl.sampler" || pc2.type == "gl.synth") {
      std::string samplePath = pc2.state.data;
      ImGui::TextWrapped("%s", samplePath.empty() ? "(no sample)" : std::filesystem::path(samplePath).filename().string().c_str());
      if (ImGui::Button("Load sample##child")) { chooseSample(a, samplePath, [&, pad = selectedPad](const std::string& p) { PluginState ns=*t.state(a.doc.song()); RackExtra ex3; auto pss=parse(ns.data,&ex3); pss[(size_t)pad].state.data=p; pss[(size_t)pad].state.type=pss[(size_t)pad].type; ns.data=serialize(pss,&ex3); setPluginState(a,t,ns,"drum rack sample"); }); }
      ImGui::SameLine();
      if (ImGui::Button("Clear sample##child")) { PluginState ns=*t.state(a.doc.song()); RackExtra ex3; auto pss=parse(ns.data,&ex3); pss[(size_t)selectedPad].state.data.clear(); ns.data=serialize(pss,&ex3); setPluginState(a,t,ns,"drum rack clear sample"); }
    }
    const PluginInfo* cpi = findPlugin(pc2.type);
    if (cpi && !cpi->params.empty()) {
      ImGui::BeginChild("dr_child_popup", ImVec2(480, 340), true);
      for (int i=0;i<(int)cpi->params.size();++i) {
        const auto& pd=cpi->params[(size_t)i]; float v=(i<(int)pc2.state.params.size())?pc2.state.params[(size_t)i]:(float)pd.def;
        if (ImGui::SliderFloat(pd.name.c_str(), &v, (float)pd.min, (float)pd.max)) {
          PluginState ns=*t.state(a.doc.song()); RackExtra ex3; auto pss=parse(ns.data,&ex3);
          if ((size_t)i >= pss[(size_t)selectedPad].state.params.size()) pss[(size_t)selectedPad].state.params.resize((size_t)i+1);
          pss[(size_t)selectedPad].state.params[(size_t)i]=v; normalizePluginState(pss[(size_t)selectedPad].state);
          ns.data=serialize(pss,&ex3); setPluginState(a,t,ns,"drum rack child param");
        }
      }
      ImGui::EndChild();
    } else {
      ImGui::TextDisabled("No editable parameters exposed.");
    }
    ImGui::EndPopup();
  }
  ImGui::EndChild();

  ImGui::PopID();
  return true;
}

} // namespace gl
