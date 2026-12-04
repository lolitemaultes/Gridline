// Gridline — K-91: the process-wide external clip provider (see ExternalClips.h).
#include "ExternalClips.h"
#include <atomic>

namespace gl {

namespace {
std::atomic<ExternalClipProvider*> gProvider{nullptr};
}

void setExternalClipProvider(ExternalClipProvider* p) { gProvider.store(p); }
ExternalClipProvider* externalClipProvider() { return gProvider.load(); }

}  // namespace gl
