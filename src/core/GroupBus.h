// Gridline — routing a channel rack group through its own mixer bus.
// A group bus is a regular mixer insert named by ChannelGroup::mixerBus. The
// channels keep their own mixer tracks and effects; those tracks send into the
// bus instead of straight to master, so the bus can carry group effects and a
// group fader. The mixer bus itself sends to master.
#pragma once
#include "Types.h"
#include "Song.h"
#include <vector>

namespace gl {

class Document;
struct Song;

namespace groupBus {

// The mixer bus assigned to channel rack group `g`, or kNoId when unrouted.
ObjectId bus(const Song& s, int g);
// The rack group whose bus is `track`, or -1.
int groupForBus(const Song& s, ObjectId track);
// Deduped mixer tracks used by the channels of group `g`, in mixer order.
std::vector<ObjectId> memberTracks(const Song& s, int g);
// True when `track` is a group bus.
bool isBus(const Song& s, ObjectId track);

// Creates a new mixer bus for group `g`, named after it and coloured with it,
// and routes its member mixer tracks through it. One undo step. Returns the bus
// id (kNoId when it could not be created).
ObjectId createBus(Document& d, int g);
// Assigns group `g`'s bus (kNoId or master clears the bus) and re-routes its
// member mixer tracks accordingly, preserving their other sends. One undo step.
bool setBus(Document& d, int g, ObjectId bus);
// Sets the group's routing mode (Bus=submix through bus, Send=layered send to bus)
// and re-routes if it already has a bus. One undo step.
bool setMode(Document& d, int g, GroupRouteMode mode);
// Ctrl+L on a group: create a bus if it has none, else re-route into its bus.
ObjectId autoRoute(Document& d, int g);

}  // namespace groupBus
}  // namespace gl
