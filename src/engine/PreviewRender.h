// Gridline - K-612: a sound as the song plays it, for the preview ("In the song"): a clip with its cut, pitch, stretch, fades and
// gain, or a channel's sound with the channel's settings; without mixer effects and automation. Rendered in memory by the song's own
// renderer, so it is what the song plays.
#pragma once
#include <atomic>
#include "../core/Song.h"
#include "Sample.h"

namespace gl {

// A song of nothing but that clip (kNoId: a clip of the whole sound) of an audio channel, from 0, at the song's tempo there. False
// when there is no such sound. Quick: made on the UI thread, rendered on another.
bool previewSong(const Song& song, ObjectId channel, ObjectId clip, Song& out);
// The sound of one made by previewSong; null when it is silent throughout, its file cannot be read or `cancel` was set.
SamplePtr renderPreview(const Song& one, int sampleRate, const std::atomic<bool>* cancel = nullptr);

}  // namespace gl
