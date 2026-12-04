// Gridline — "models" pack: the membrane drum model's controls (38 parameters, drums.h MdParam), shared by the
// Membrane Pad and Membrane Kit editors: Mallet, Membrane (with the low cut), Sine, Middle (with its repeat switch), High,
// Output and Velocity cards on one fourteen-column grid, three knob rows (four velocity rows) per card.
// Read-outs follow the engine's own laws (drums_voice.h, drums_ref.h); `ref` selects the reference engine's
// meaning where the two engines differ (Membrane Pad only; the kit plays the modal engine).
#pragma once
#include "b21_ui.h"

namespace gl::packs::models::b21 {

inline constexpr float kModelH = 268.0f;  // height of the model's card row

// Draws the model whose first parameter is `base` in [x, x + w] from y (kModelH tall).
void drawMembraneModel(App& a, const PluginTarget& t, const Canvas& cv, const PluginState& st, int base, float x, float y, float w, bool ref);

// The title read-out of a model state: modal fundamental and ring time, or the reference's lowest line and its ring.
std::string membraneReadout(const PluginState& st, int base, bool ref);

}  // namespace gl::packs::models::b21
