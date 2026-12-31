// Gridline - Pedal Rack (gl.amprack) pedal board: the reserved slots. The board stores the reference's 50
// values; three of them (12, 38, 44) are padding between its sections and each box's fifth knob (17, 22, 27,
// 32, 37) belongs to no pedal: the reference engine reads none of them (behaviour study J-35), so Gridline
// keeps them only for the FL round trip and the editor hides them. This checks that they really are unread:
// with every pedal type in the boxes, any values in those slots, set before the start or changed while
// audio runs, give bit-identical output; and that the parameter audit documents each one as reserved.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "../../src/core/PluginInfo.h"
#include "../../src/engine/Effects.h"
#include "../../src/engine/ParamAudit.h"
#include "../../src/packs/Packs.h"
#include "../../src/packs/dynamics/dynamics.h"
#include "../../src/packs/dynamics/pedal_ref.h"
#include "../Check.h"

using namespace gl;
using namespace gl::packs::dynamics;

namespace {

constexpr double kSr = 48000.0;
const int kReserved[8] = {12, 17, 22, 27, 32, 37, 38, 44};

void signal(std::vector<float>& L, std::vector<float>& R) {
  uint32_t s = 12345;
  for (size_t i = 0; i < L.size(); ++i) {
    s ^= s << 13, s ^= s >> 17, s ^= s << 5;
    const double t = static_cast<double>(i) / kSr, env = std::exp(-std::fmod(t, 0.25) * 14.0);
    const double n = static_cast<double>(static_cast<int32_t>(s)) / 2147483648.0;
    const double c = 0.3 * std::sin(2 * M_PI * 110 * t) + 0.2 * std::sin(2 * M_PI * 440 * t);
    L[i] = static_cast<float>(0.9 * env * (c + 0.4 * n));
    R[i] = static_cast<float>(0.9 * env * (c * 0.8 - 0.3 * n));
  }
}

// Renders `st`; from frame `switchAt` on the state `later` is processed instead (a live change).
std::vector<float> render(const PluginState& st, const PluginState& later, int switchAt, int total, int block) {
  std::vector<float> L(static_cast<size_t>(total)), R(static_cast<size_t>(total));
  signal(L, R);
  auto fx = packs::createEffect(st.type);
  if (!fx) return {};
  ChannelAux aux;
  packs::prepareAux(st, aux);
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  ctx.tempo = 120.0;
  for (int pos = 0; pos < total; pos += block) {
    const int n = std::min(block, total - pos);
    fx->processAux(pos >= switchAt ? later : st, aux, ctx, L.data() + pos, R.data() + pos, n);
  }
  for (const float v : R) L.push_back(v);  // (GCC 11.4 takes the insert of a whole range here for an overflow)
  return L;
}

}  // namespace

int main() {
  const PluginInfo* info = findPlugin("gl.amprack");
  expect(info != nullptr, "Pedal Rack is registered");
  if (!info) return finish();

  // Three boards that together hold every pedal type (1..11), all boxes on, knobs away from the middle.
  const int boards[3][5] = {{1, 2, 3, 4, 5}, {6, 7, 8, 9, 10}, {11, 1, 6, 4, 2}};
  int allSame = 0, cases = 0;
  bool audible = true;
  for (const auto& types : boards) {
    PluginState base = defaultPluginState("gl.amprack");
    base.params[RkModel] = 2;
    for (int b = 0; b < pedal::kBoxes; ++b) {
      base.params[static_cast<size_t>(PbValue0 + 45 + b)] = static_cast<float>(types[b]);
      base.params[static_cast<size_t>(PbValue0 + 39 + b)] = 1;
      for (int k = 0; k < 4; ++k) base.params[static_cast<size_t>(PbValue0 + 13 + 5 * b + k)] = 0.2f + 0.15f * static_cast<float>((b + k) % 5);
    }
    PluginState odd = base;
    for (int r = 0; r < 8; ++r) odd.params[static_cast<size_t>(PbValue0 + kReserved[r])] = 0.05f + 0.12f * static_cast<float>(r);
    const int total = 48000;
    const std::vector<float> ref = render(base, base, total, total, 256);
    float pk = 0;
    for (float v : ref) pk = std::max(pk, std::fabs(v));
    audible = audible && pk > 1e-3f && std::isfinite(pk);
    for (const auto& [a, b, at] : {std::make_tuple(&odd, &odd, total), std::make_tuple(&base, &odd, 12000), std::make_tuple(&odd, &base, 20000)}) {
      ++cases;
      const std::vector<float> o = render(*a, *b, at, total, 256);
      allSame += o.size() == ref.size() && std::memcmp(o.data(), ref.data(), ref.size() * sizeof(float)) == 0;
    }
  }
  expect(audible, "the three test boards (every pedal type) play audible, finite audio");
  expect(allSame == cases, "values 12, 38, 44 and every box's fifth knob change nothing, set before or while audio runs (bit-identical)");

  // The parameter audit documents each reserved slot as reserved / never read.
  bool documented = true;
  for (int r : kReserved) {
    const char* why = paramaudit::inertReason("gl.amprack", info->params[static_cast<size_t>(PbValue0 + r)].name);
    documented = documented && why && std::strstr(why, "never read");
  }
  expect(documented, "the parameter audit lists every reserved board slot as never read");
  // The slots that are read keep a reason that does not call them unread.
  bool honest = true;
  for (int k = 0; k < 50; ++k) {
    if (std::find(std::begin(kReserved), std::end(kReserved), k) != std::end(kReserved)) continue;
    const char* why = paramaudit::inertReason("gl.amprack", info->params[static_cast<size_t>(PbValue0 + k)].name);
    honest = honest && (!why || !std::strstr(why, "never read"));
  }
  expect(honest, "no slot the engine reads is documented as never read");
  return finish();
}
