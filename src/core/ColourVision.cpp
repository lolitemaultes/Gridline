// Gridline - K-475 A2: colour-vision simulation (see ColourVision.h).
#include "ColourVision.h"
#include <algorithm>
#include <cmath>

namespace gl::cvd {

const char* kindName(Kind k) {
  switch (k) {
    case Kind::Protan: return "protan";
    case Kind::Deutan: return "deutan";
    case Kind::Tritan: return "tritan";
  }
  return "?";
}

Rgb fromU32(uint32_t abgr) {
  return Rgb{static_cast<float>(abgr & 0xFF) / 255.0f, static_cast<float>((abgr >> 8) & 0xFF) / 255.0f,
             static_cast<float>((abgr >> 16) & 0xFF) / 255.0f};
}

namespace {

double toLinear(double c) { return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4); }
double toSrgb(double c) {
  c = std::min(1.0, std::max(0.0, c));
  return c <= 0.0031308 ? 12.92 * c : 1.055 * std::pow(c, 1.0 / 2.4) - 0.055;
}

// Machado, Oliveira and Fernandes (2009), severity 1.0, on linear RGB (rows: R, G, B out). Each row sums to 1, so
// white and greys are kept.
const double kMachado[3][3][3] = {
    {{0.152286, 1.052583, -0.204868}, {0.114503, 0.786281, 0.099216}, {-0.003882, -0.048116, 1.051998}},  // protan
    {{0.367322, 0.860646, -0.227968}, {0.280085, 0.672501, 0.047413}, {-0.011820, 0.042940, 0.968881}},   // deutan
    {{1.255528, -0.076749, -0.178779}, {-0.078411, 0.930809, 0.147602}, {0.004733, 0.691367, 0.303900}},  // tritan
};

struct Lab {
  double l, a, b;
};
Lab toLab(Rgb c) {  // sRGB (D65) -> CIE XYZ -> CIELAB
  const double r = toLinear(c.r), g = toLinear(c.g), b = toLinear(c.b);
  const double x = 0.4124564 * r + 0.3575761 * g + 0.1804375 * b;
  const double y = 0.2126729 * r + 0.7151522 * g + 0.0721750 * b;
  const double z = 0.0193339 * r + 0.1191920 * g + 0.9503041 * b;
  auto f = [](double t) { return t > 216.0 / 24389.0 ? std::cbrt(t) : (24389.0 / 27.0 * t + 16.0) / 116.0; };
  const double fx = f(x / 0.95047), fy = f(y / 1.0), fz = f(z / 1.08883);
  return Lab{116.0 * fy - 16.0, 500.0 * (fx - fy), 200.0 * (fy - fz)};
}

}  // namespace

Rgb simulate(Rgb c, Kind k) {
  const double (&m)[3][3] = kMachado[static_cast<int>(k)];
  const double in[3] = {toLinear(c.r), toLinear(c.g), toLinear(c.b)};
  double out[3];
  for (int i = 0; i < 3; ++i) out[i] = toSrgb(m[i][0] * in[0] + m[i][1] * in[1] + m[i][2] * in[2]);
  return Rgb{static_cast<float>(out[0]), static_cast<float>(out[1]), static_cast<float>(out[2])};
}

float deltaE(Rgb a, Rgb b) {
  const Lab x = toLab(a), y = toLab(b);
  const double dl = x.l - y.l, da = x.a - y.a, db = x.b - y.b;
  return static_cast<float>(std::sqrt(dl * dl + da * da + db * db));
}

float deltaEFor(Rgb a, Rgb b, Kind k) { return deltaE(simulate(a, k), simulate(b, k)); }

}  // namespace gl::cvd
