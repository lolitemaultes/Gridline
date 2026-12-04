#pragma once
// A portable fingerprint of a render, for tests that guard "renders as before" with an exact hash.
//
// An exact hash of the samples holds on the machine and compiler that recorded it; another
// compiler or maths library (the CI machines: other Apple toolchains, GCC, MSVC) can differ in
// the last bits of a float, and the hash then says nothing. The print is the level of 16 equal
// stretches of each channel in dB, to 0.01 dB. Two renders whose prints agree within
// kPrintTolDb have the same sound; a changed filter, gain, envelope or timing moves it further.
// A test passes when the exact hash matches OR the print does, so the recording machine still
// checks bit for bit.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace gl::test {

constexpr int kPrintBlocks = 16;
constexpr double kPrintTolDb = 0.05;

inline void appendPrint(std::string& out, const std::vector<float>& x) {
  const size_t n = x.size();
  for (int b = 0; b < kPrintBlocks; ++b) {
    const size_t from = n * static_cast<size_t>(b) / kPrintBlocks, to = n * static_cast<size_t>(b + 1) / kPrintBlocks;
    double e = 0;
    for (size_t i = from; i < to; ++i) e += static_cast<double>(x[i]) * x[i];
    const double rms = to > from ? std::sqrt(e / static_cast<double>(to - from)) : 0.0;
    const double db = rms > 1e-10 ? 20.0 * std::log10(rms) : -200.0;
    char buf[16];
    std::snprintf(buf, sizeof buf, "%s%.2f", out.empty() ? "" : " ", db);
    out += buf;
  }
}

inline std::string renderPrint(const std::vector<float>& L, const std::vector<float>& R) {
  std::string s;
  appendPrint(s, L);
  appendPrint(s, R);
  return s;
}

// True when every stretch agrees within tol dB (stretches below -150 dB count as silence).
inline bool printsClose(const std::string& a, const std::string& b, double tol = kPrintTolDb) {
  auto parse = [](const std::string& s) {
    std::vector<double> v;
    const char* p = s.c_str();
    char* end = nullptr;
    for (double d = std::strtod(p, &end); end != p; d = std::strtod(p, &end)) {
      v.push_back(d);
      p = end;
    }
    return v;
  };
  const std::vector<double> va = parse(a), vb = parse(b);
  if (va.empty() || va.size() != vb.size()) return false;
  for (size_t i = 0; i < va.size(); ++i) {
    if (va[i] < -150 && vb[i] < -150) continue;
    if (std::fabs(va[i] - vb[i]) > tol) return false;
  }
  return true;
}

}  // namespace gl::test
