// Gridline - K-321d: Loupe keeps the Track Receipt's trail through its edits. A Content's trail
// (Content::prov) says, second for second, which seconds of which files its audio plays; every edit
// maps it through the edit (EditMap), so a saved, exported or dragged-out version names exactly the
// parts of the originals it holds.
#include <algorithm>
#include <cmath>
#include <filesystem>
#include "../../core/ClampSafe.h"
#include "../../core/ReceiptHashes.h"
#include "../../core/ReceiptOrigin.h"
#include "../../core/SampleWarp.h"
#include "../../engine/ProvenanceRender.h"
#include "edison.h"

namespace gl::packs::edison {

using receipt::OriginV2;
using receipt::Seg;
using receipt::SourceMap;

namespace {

using Prov = std::shared_ptr<const OriginV2>;

double secs(const Content& c, int64_t frames) { return c.rate() > 0 ? static_cast<double>(frames) / c.rate() : 0.0; }

// The maps with their loops written out (only segments from here on).
OriginV2 flat(const OriginV2& o) {
  OriginV2 r = o;
  for (SourceMap& m : r.maps)
    if (!m.rep.empty()) m.segs = receipt::expand(m), m.rep.clear();
  return r;
}

// The part of segment `g` inside output [a, b) (linear inside it).
bool cut(const Seg& g, double a, double b, Seg& out) {
  const double oA = std::max(g[0], a), oB = std::min(g[1], b), d = g[1] - g[0];
  if (!(oB > oA) || !(d > 0)) return false;
  const double k = (g[3] - g[2]) / d;
  out = {oA, oB, g[2] + k * (oA - g[0]), g[2] + k * (oB - g[0])};
  return true;
}

SourceMap& mapIn(OriginV2& dst, const SourceMap& like) {
  for (SourceMap& m : dst.maps)
    if (m.source == like.source && m.sourceHash == like.sourceHash) return m;
  SourceMap m;
  m.source = like.source, m.sourceHash = like.sourceHash, m.sourceName = like.sourceName, m.sourceLength = like.sourceLength;
  m.pitch = like.pitch, m.speed = like.speed, m.chops = like.chops;
  dst.maps.push_back(std::move(m));
  return dst.maps.back();
}

// Output [a, b) of `o`, placed at `to` and stretched by `scale` (played backwards when `reverse`).
void place(const OriginV2& o, double a, double b, double to, double scale, OriginV2& dst, bool reverse = false) {
  if (!(b > a)) return;
  for (const SourceMap& m : o.maps) {
    if (m.segs.empty()) {  // an incomplete map: which parts, not where
      if (m.ranges.empty()) continue;
      SourceMap& d = mapIn(dst, m);
      d.ranges = receipt::unite([&] {
        receipt::Ranges r = d.ranges;
        r.insert(r.end(), m.ranges.begin(), m.ranges.end());
        return r;
      }());
      dst.complete = false;
      continue;
    }
    for (const Seg& g : m.segs) {
      Seg c;
      if (!cut(g, a, b, c)) continue;
      Seg out = reverse ? Seg{to + (b - c[1]) * scale, to + (b - c[0]) * scale, c[3], c[2]} : Seg{to + (c[0] - a) * scale, to + (c[1] - a) * scale, c[2], c[3]};
      mapIn(dst, m).segs.push_back(out);
    }
  }
}

Prov finish(OriginV2 o, double length) {
  o.version = 2;
  o.length = length;
  o.hash.clear();
  o.v1 = receipt::Origin{};
  o.v1.kind = "edit";
  std::vector<SourceMap> kept;
  for (SourceMap& m : o.maps) {
    std::sort(m.segs.begin(), m.segs.end(), [](const Seg& x, const Seg& y) { return x[0] < y[0]; });
    m.segs = prov::simplify(m.segs);
    if (!m.segs.empty() || !m.ranges.empty()) kept.push_back(std::move(m));
  }
  o.maps = std::move(kept);
  o.complete = true;
  for (const SourceMap& m : o.maps) o.complete = o.complete && m.ranges.empty();
  if (o.maps.empty()) return nullptr;
  return std::make_shared<const OriginV2>(std::move(o));
}

// The trail's sources only (which parts), for an edit that moved the audio in a way not known.
OriginV2 rangesOnly(const OriginV2& o) {
  OriginV2 r = o;
  for (SourceMap& m : r.maps) {
    receipt::Ranges rs = m.ranges;
    for (const Seg& g : m.segs) rs.push_back({std::min(g[2], g[3]), std::max(g[2], g[3])});
    m.ranges = receipt::unite(rs);
    m.segs.clear(), m.rep.clear();
  }
  r.complete = false;
  return r;
}

}  // namespace

void setProv(Content& c, std::shared_ptr<const OriginV2> p) {
  c.prov = std::move(p);
  c.provFor = c.audio;
}

std::shared_ptr<const OriginV2> trailOf(const Content& c) {
  if (!c.prov || !c.audio) return nullptr;
  const bool same = !c.provFor.owner_before(c.audio) && !c.audio.owner_before(c.provFor);
  return same && !c.provFor.expired() ? c.prov : nullptr;
}

std::shared_ptr<const OriginV2> provOfFile(const std::string& path, double seconds) {
  if (path.empty() || !(seconds > 0)) return nullptr;
  // A file with an exact trail of its own (an earlier version saved by Loupe, a render): start from
  // that trail, so a file opened again does not add a step (the receipt follows 8 at most).
  OriginV2 own;
  if (receipt::readOriginV2(path, own) && own.version >= 2 && own.complete && !own.maps.empty() && std::fabs(own.length - seconds) <= 0.002) {
    bool exact = true;
    for (const SourceMap& m : own.maps) exact = exact && !m.segs.empty() && m.ranges.empty();
    if (exact) return finish(flat(own), seconds);
  }
  OriginV2 o;
  SourceMap m;
  m.source = path;
  m.sourceName = std::filesystem::u8path(path).filename().u8string();
  m.sourceLength = seconds;
  m.segs.push_back({0.0, seconds, 0.0, seconds});
  o.maps.push_back(std::move(m));
  return finish(std::move(o), seconds);
}

std::shared_ptr<const OriginV2> mapTrail(const std::shared_ptr<const OriginV2>& before, double l0, double l1, const TrailEdit& e, const std::string& op) {
  if (!before) return nullptr;
  const OriginV2 p = flat(*before);
  const bool sameLength = std::fabs(l0 - l1) <= 1e-6;
  OriginV2 o;
  o.ops = p.ops;
  const auto note = [&](OriginV2& x) {
    if (!op.empty() && (x.ops.empty() || x.ops.back() != op)) x.ops.push_back(op);
  };
  const double a = clampSafe(std::min(e.a, e.b), 0.0, l0), b = clampSafe(std::max(e.a, e.b), 0.0, l0);
  switch (e.kind) {
    case EditMap::Crop:
    case EditMap::TrimSilence:
      place(p, a, b, 0.0, 1.0, o);
      break;
    case EditMap::Scale:
      place(p, 0.0, l0, 0.0, l0 > 0 ? l1 / l0 : 1.0, o);
      note(o);
      break;
    case EditMap::Reverse:
      if (!sameLength) return finish(rangesOnly(p), l1);
      place(p, 0.0, a, 0.0, 1.0, o);
      place(p, a, b, a, 1.0, o, true);
      place(p, b, l0, b, 1.0, o);
      note(o);
      break;
    case EditMap::Replace: {
      const double mid = std::max(0.0, (b - a) + (l1 - l0));
      place(p, 0.0, a, 0.0, 1.0, o);
      if (e.fill == EditMap::Scaled && b > a && mid > 0) {
        place(p, a, b, a, mid / (b - a), o);
        note(o);
      } else if (e.fill == EditMap::Pasted && mid > 0) {
        if (!e.pasted) return finish(rangesOnly(p), l1);  // pasted audio of no known trail
        const OriginV2 q = flat(*e.pasted);
        const double ql = q.length > 0 ? q.length : mid;
        place(q, 0.0, ql, a, ql > 0 ? mid / ql : 1.0, o);
        for (const std::string& x : q.ops)
          if (std::find(o.ops.begin(), o.ops.end(), x) == o.ops.end()) o.ops.push_back(x);
      }
      place(p, b, l0, a + mid, 1.0, o);
      break;
    }
    case EditMap::Unknown:
      return finish(rangesOnly(p), l1);
    case EditMap::None:
    default: {
      if (!sameLength) return finish(rangesOnly(p), l1);  // moved, not known how
      OriginV2 same = p;
      note(same);
      return finish(std::move(same), l1);
    }
  }
  return finish(std::move(o), l1);
}

std::shared_ptr<const OriginV2> sliceTrail(const std::shared_ptr<const OriginV2>& p, double length, double a, double b) {
  if (!p) return nullptr;
  a = clampSafe(a, 0.0, length), b = clampSafe(b, 0.0, length);
  if (!(b > a)) return nullptr;
  if (a <= 0 && b >= length) return p;
  OriginV2 o;
  o.ops = p->ops;
  place(flat(*p), a, b, 0.0, 1.0, o);
  return finish(std::move(o), b - a);
}

std::shared_ptr<const OriginV2> layerTrails(const std::vector<TrailLayer>& layers, double out, const std::string& op) {
  if (layers.empty()) return nullptr;
  OriginV2 o;
  for (const TrailLayer& l : layers) {
    if (!l.prov) return nullptr;
    const OriginV2 p = flat(*l.prov);
    place(p, 0.0, std::min(l.length, out - l.at), l.at, 1.0, o);
    o.complete = o.complete && p.complete;
    for (const std::string& x : p.ops)
      if (std::find(o.ops.begin(), o.ops.end(), x) == o.ops.end()) o.ops.push_back(x);
  }
  if (!op.empty() && (o.ops.empty() || o.ops.back() != op)) o.ops.push_back(op);
  return finish(std::move(o), out);
}

std::shared_ptr<const OriginV2> pieceTrail(const std::shared_ptr<const OriginV2>& before, const std::vector<TrailPiece>& pieces, double out, const std::string& op) {
  if (!before) return nullptr;
  const OriginV2 p = flat(*before);
  OriginV2 o;
  o.ops = p.ops;
  for (const TrailPiece& x : pieces) {
    const double oB = std::min(x.outB, out);
    if (!(x.inB > x.inA) || !(oB > x.outA)) continue;
    const double k = (x.outB - x.outA) / (x.inB - x.inA);
    place(p, x.inA, x.inA + (oB - x.outA) / k, x.outA, k, o);
  }
  if (!op.empty() && (o.ops.empty() || o.ops.back() != op)) o.ops.push_back(op);
  return finish(std::move(o), out);
}

std::vector<TrailPiece> warpPieces(const std::vector<WarpMarker>& markers, double fileSec) {
  std::vector<WarpMarker> m = markers;
  normalizeWarp(m, fileSec);
  std::vector<std::pair<double, double>> pts{{0.0, sampleWarpTimeOf(m, 0.0)}};
  for (const WarpMarker& w : m)
    if (w.at > pts.back().first && w.at < fileSec) pts.push_back({w.at, sampleWarpTimeOf(m, w.at)});
  pts.push_back({fileSec, sampleWarpTimeOf(m, fileSec)});
  std::vector<TrailPiece> out;
  const double shift = pts.front().second;
  for (size_t i = 1; i < pts.size(); ++i) out.push_back({pts[i - 1].first, pts[i].first, pts[i - 1].second - shift, pts[i].second - shift});
  return out;
}

std::shared_ptr<const OriginV2> mapProv(const Content& before, const Content& after, const EditMap& m, const std::string& op) {
  const Prov bp = trailOf(before);
  if (!bp) return nullptr;
  const int64_t n0 = before.frames(), n1 = after.frames();
  const double l0 = secs(before, n0), l1 = n0 == n1 && before.rate() == after.rate() ? l0 : secs(after, n1);
  TrailEdit e;
  e.kind = m.kind, e.fill = m.fill, e.pasted = m.pasted;
  if (m.kind == EditMap::TrimSilence) {
    const Range r = loudRange(before.a(), m.thresholdDb);
    if (r.a == 0 && r.b == n0) e.kind = EditMap::None;
    e.a = secs(before, r.a), e.b = secs(before, r.b);
  } else if (m.kind == EditMap::Reverse && n0 != n1) {
    e.kind = EditMap::None;  // not the same length, so not a reverse: which parts only
  } else {
    const Range r = clampRange(before, m.r);
    e.a = secs(before, r.a), e.b = secs(before, r.b);
  }
  return mapTrail(bp, l0, l1, e, op);
}

std::shared_ptr<const OriginV2> sliceProv(const Content& c, Range r) {
  const Prov cp = trailOf(c);
  r = clampRange(c, r);
  if (!cp || r.empty()) return cp;
  return sliceTrail(cp, secs(c, c.frames()), secs(c, r.a), secs(c, r.b));
}

bool writeTrail(const std::string& path, std::shared_ptr<const OriginV2> p) {
  if (!p) {  // no trail known: a sidecar left by an earlier file of this name would name wrong sources
    prov::write(path, OriginV2{});
    return false;
  }
  OriginV2 o = *p;
  receipt::HashCache& hc = receipt::HashCache::shared();
  for (SourceMap& m : o.maps) {
    std::error_code ec;
    if (m.sourceHash.empty() && std::filesystem::is_regular_file(std::filesystem::u8path(m.source), ec)) m.sourceHash = hc.get(m.source);
    receipt::compactLoops(m);
  }
  return prov::write(path, o);
}

bool writeProv(const std::string& path, const Content& c, Range r) { return writeTrail(path, sliceProv(c, r)); }

}  // namespace gl::packs::edison
