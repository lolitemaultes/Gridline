// K-480 S0 (tests only): a parametric spherical head, for measuring spatial renders without any
// measured data. Implemented from the published model of C. P. Brown and R. O. Duda, "A structural
// model for binaural sound synthesis", IEEE Trans. Speech and Audio Processing 6(5):476-488, 1998:
// a rigid sphere of radius a with the ears on its sides; per ear a delay (Woodworth's path round the
// sphere) and a one-pole / one-zero head-shadow filter whose zero moves with the angle of incidence.
// Horizontal plane only (no pinna or torso terms: front and back are alike, the model's known limit).
// The engine's own spatial code is S2/S3 work (engine/Spatial.h, ownership open: plan Q1).
#pragma once
#include <cmath>
#include <vector>

namespace gl::k480test {

struct HeadModel {
  double radius = 0.0875;   // m (a)
  double speed = 343.0;     // m/s (c)
  double earDeg = 90.0;     // ears at +-earDeg (0 front, + right)
  double alphaMin = 0.1;    // shadow at the far side: the filter's high-frequency gain there
  double thetaMinDeg = 150.0;  // angle of incidence of the deepest shadow
  double sampleRate = 48000.0;

  static double wrap(double deg) {
    double r = std::fmod(deg + 180.0, 360.0);
    if (r < 0) r += 360.0;
    return r - 180.0;
  }
  // Angle between the source and an ear's axis, 0..180 degrees.
  double incidence(double azDeg, bool right) const { return std::fabs(wrap(azDeg - (right ? earDeg : -earDeg))); }
  // Path delay to an ear in seconds, relative to the centre of the head (negative: before it).
  double delay(double azDeg, bool right) const {
    const double th = incidence(azDeg, right) * M_PI / 180.0, ac = radius / speed;
    return th < M_PI / 2 ? -ac * std::cos(th) : ac * (th - M_PI / 2);
  }
  // The model's interaural time difference (s): left delay minus right delay (> 0: the right ear first).
  double itd(double azDeg) const { return delay(azDeg, false) - delay(azDeg, true); }
  // Shadow filter zero factor alpha(theta): 1 + alphaMin/2 .. alphaMin.
  double alpha(double thetaDeg) const {
    return (1.0 + alphaMin / 2) + (1.0 - alphaMin / 2) * std::cos(thetaDeg / thetaMinDeg * M_PI);
  }
  // H(s) = (2 w0 + alpha s) / (2 w0 + s), w0 = c / a, through the bilinear transform: b0, b1, a1.
  void shadow(double thetaDeg, double& b0, double& b1, double& a1) const {
    const double w2 = 2.0 * speed / radius, k = 2.0 * sampleRate, al = alpha(thetaDeg);
    b0 = (w2 + al * k) / (w2 + k);
    b1 = (w2 - al * k) / (w2 + k);
    a1 = (w2 - k) / (w2 + k);
  }
  // The impulse response of one ear for a source at `azDeg`: a band-limited (windowed sinc) impulse at
  // `lead` samples plus the ear's delay, through the shadow filter.
  std::vector<double> impulse(double azDeg, bool right, int length = 256, double lead = 48.0) const {
    std::vector<double> x(static_cast<size_t>(length), 0.0), y(x.size(), 0.0);
    const double at = lead + delay(azDeg, right) * sampleRate;
    const int half = 32;
    for (int n = 0; n < length; ++n) {
      const double t = n - at;
      if (std::fabs(t) > half) continue;
      const double sinc = std::fabs(t) < 1e-12 ? 1.0 : std::sin(M_PI * t) / (M_PI * t);
      const double w = 0.5 + 0.5 * std::cos(M_PI * t / half);  // Hann
      x[static_cast<size_t>(n)] = sinc * w;
    }
    double b0 = 1, b1 = 0, a1 = 0;
    shadow(incidence(azDeg, right), b0, b1, a1);
    double x1 = 0, y1 = 0;
    for (size_t n = 0; n < x.size(); ++n) {
      y[n] = b0 * x[n] + b1 * x1 - a1 * y1;
      x1 = x[n];
      y1 = y[n];
    }
    return y;
  }
};

}  // namespace gl::k480test
