#pragma once
// Gridline - the layout audit's still pictures (GSF G5 (b)): with --layout-audit or --light-audit and --fixed-dt, two
// runs draw every editor's first page the same, pixel for pixel. The audio engine keeps its own time, so an editor
// that shows what the engine is doing right now draws its settings instead while this is on (main sets it once).
namespace gl::audit {
inline bool stillPictures = false;
}
