// Gridline — K-482 H7: the control types help knows. See GsfTypes.h.
#include "core/GsfTypes.h"

#include <cstring>

namespace gl::gsf::types {

const char* find(const char* id) {
  if (!id) return nullptr;
  for (const char* t : kTypes)
    if (std::strcmp(t, id) == 0) return t;
  return nullptr;
}

}  // namespace gl::gsf::types
