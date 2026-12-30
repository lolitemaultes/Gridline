-- name: AI session section
-- category: Patterns
-- description: Builds an 8 bar drum + bass section as one pattern, places it at the end of the playlist on a free track, and marks it. One undo step when run through the MCP run_script tool.

local P = project
local BARS = 8
local STEPS_PER_BAR = 16
local beat = P.song.beat()

-- Find a rack channel by (part of) its name.
local function channel(words)
  for i = 1, P.channels.count() do
    local n = P.channels.name(i):lower()
    for _, w in ipairs(words) do
      if n:find(w, 1, true) then return i end
    end
  end
end

local kick  = channel({ "kick" })
local snare = channel({ "snare", "clap" })
local hat   = channel({ "hat" })
local bass  = channel({ "sub", "bass" })

local pat = P.patterns.add("AI Session", BARS, STEPS_PER_BAR)

-- Rows: x = hit, o = soft hit.
local function row(bar_pattern)
  local out = {}
  for b = 0, BARS - 1 do
    local s = bar_pattern[(b % #bar_pattern) + 1]
    for i = 1, STEPS_PER_BAR do
      local c = s:sub(i, i)
      out[b * STEPS_PER_BAR + i] = c == "x" and 100 or (c == "o" and 60 or 0)
    end
  end
  return out
end

if kick then P.patterns.setSteps(pat, kick, row({ "x...x...x...x..." })) end
if snare then P.patterns.setSteps(pat, snare, row({ "....x.......x..." })) end
if hat then P.patterns.setSteps(pat, hat, row({ "..x...x...x...x.", "..x...x.o.x...x." })) end

if bass then
  -- A minor walk: A1 C2 E2 G1, one note per bar, an octave jump on the last two bars.
  local roots = { 33, 36, 40, 31, 33, 36, 43, 31 }
  local notes = {}
  for b = 0, BARS - 1 do
    local t = b * 4 * beat
    notes[#notes + 1] = { time = t, length = beat * 1.5, pitch = roots[b + 1], velocity = 105 }
    notes[#notes + 1] = { time = t + beat * 2, length = beat * 0.9, pitch = roots[b + 1] + 12, velocity = 80 }
  end
  P.patterns.setNotes(pat, bass, notes)
end

-- Place it after the song on a track nothing uses.
local used = {}
for _, c in ipairs(P.playlist.clips()) do used[c.track] = true end
local track = 1
while used[track] do track = track + 1 end
if track > P.playlist.trackCount() then P.playlist.setTrackCount(track) end
local at = P.song.length()
local clip = P.playlist.addPatternClip(pat, track, at, BARS * 4 * beat)
P.playlist.setTrackName(track, "AI Session")
P.markers.add({ time = at, name = "AI Section" })
P.selection.setPattern(pat)

print(string.format("pattern %d at bar %d on track %d (clip %d): kick %s, snare %s, hat %s, bass %s",
  pat, P.song.tickToBar(at), track, clip,
  tostring(kick or "-"), tostring(snare or "-"), tostring(hat or "-"), tostring(bass or "-")))
