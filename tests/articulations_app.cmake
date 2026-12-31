# Gridline - articulation maps in the app: the rows in the piano roll and the map editor.
#   A. dragging along a row sets the notes under the pointer, one undo step;
#   B. a click on a row's name sets the selected notes;
#   C. a drawn note gets the articulation chosen last;
#   D. Learn takes the switch from the MIDI keyboard; removing an entry gives its notes the first one;
#   E. an SFZ instrument with keyswitches fills the map of its new channel;
#   F. notes pasted into other channels go by the articulation's name, whatever was pasted into before.
#   cmake -DAPP=<gridline-app> -DOUT=<dir> -P articulations_app.cmake
cmake_minimum_required(VERSION 3.16)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/cfg")
file(WRITE "${OUT}/song.gridline.json" [=[{"format":"gridline-project","version":8,"ppq":96,"tempo":120,"nextId":40,
"channels":[{"id":20,"name":"Strings","color":5935064,"plugin":{"type":"gl.synth","params":[]},
"articulations":[{"id":1,"name":"Long","color":7317724,"kind":0,"number":24},{"id":2,"name":"Short","color":14722136,"kind":0,"number":25},{"id":3,"name":"Pizz","color":9224810,"kind":1,"number":32,"value":56}]},
{"id":22,"name":"Piano","color":5935064,"plugin":{"type":"gl.synth","params":[]}},
{"id":23,"name":"Violas","color":5935064,"plugin":{"type":"gl.synth","params":[]},"articulations":[{"id":1,"name":"Pizz","color":7317724,"kind":0,"number":30},{"id":5,"name":"Short","color":14722136,"kind":0,"number":31}]}],
"patterns":[{"id":21,"name":"P","bars":2,"notes":{"20":[{"start":0,"length":90,"pitch":67,"velocity":100},{"start":96,"length":90,"pitch":69,"velocity":100},{"start":192,"length":90,"pitch":71,"velocity":100}]}}]}]=])
set(ENV{GRIDLINE_CONFIG_HOME} "${OUT}/cfg")
set(ENV{HOME} "${OUT}/cfg")
set(ENV{GRIDLINE_NO_PLUGIN_SCAN} "1")
set(ENV{GRIDLINE_HIDE_PLUGINS} "all")

function(run tag script)
  file(WRITE "${OUT}/${tag}.txt" "${script}")
  execute_process(COMMAND "${APP}" "${OUT}/song.gridline.json" --hidden --no-ui-sounds --fixed-dt 16 --size 1440x900 --frames 120
                          --show piano --dev-input "${OUT}/${tag}.txt" --screenshot "${OUT}/${tag}.ppm"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  file(WRITE "${OUT}/${tag}.log" "${out}\n${err}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${tag}: gridline-app failed (${rc}): ${err}")
  endif()
  set(out "${out}" PARENT_SCOPE)
endfunction()
function(expect what text)
  string(FIND "${out}" "${text}" at)
  if(at EQUAL -1)
    message(FATAL_ERROR "FAIL: ${what}: no \"${text}\" in:\n${out}")
  endif()
  message(STATUS "ok: ${what}")
endfunction()

run(where "10 artic dump\n")
string(REGEX MATCH "artic rows ([0-9.]+) ([0-9.]+) ([0-9.]+) names ([0-9.]+) notes ([0-9.]+) ([0-9.]+) ([0-9.]+)" _ "${out}")
if(NOT CMAKE_MATCH_7)
  message(FATAL_ERROR "FAIL: the rows are not drawn:\n${out}")
endif()
set(y1 ${CMAKE_MATCH_1})
set(y2 ${CMAKE_MATCH_2})
set(y3 ${CMAKE_MATCH_3})
set(nx ${CMAKE_MATCH_4})
set(n1 ${CMAKE_MATCH_5})
set(n2 ${CMAKE_MATCH_6})
set(n3 ${CMAKE_MATCH_7})

run(drag "10 move ${n1} ${y2}\n14 down 0\n18 move ${n2} ${y2}\n22 up 0\n26 artic dump\n30 undo\n34 artic dump\n")
expect("a drag along a row sets the notes it passes" "artic notes 2 2 0")
expect("one undo step takes the whole drag back" "artic notes 0 0 0")

run(name "10 selnotes 0,1,2\n14 move ${nx} ${y3}\n18 down 0\n20 up 0\n24 artic dump\n")
expect("a click on a name sets the selected notes" "artic notes 3 3 3")

run(learn "10 artic open 1\n14 artic learn 2\n18 artic midi 90 30 100\n22 artic dump\n26 artic remove 2\n30 artic dump\n")
expect("Learn takes a key" "artic Strings: 2 Short Key F#1 (30)")
string(REGEX MATCHALL "artic Strings: 2 " kept "${out}")
list(LENGTH kept n)
if(NOT n EQUAL 1)
  message(FATAL_ERROR "FAIL: the entry is still there after Remove:\n${out}")
endif()

run(draw "10 move ${nx} ${y2}\n14 down 0\n16 up 0\n22 move ${n3} 640\n26 down 0\n28 up 0\n34 artic dump\n")
expect("a drawn note gets the articulation chosen last" "artic notes 0 0 0 2")
run(paste "8 selnotes 0,1,2
10 artic dump
12 move ${nx} ${y2}
14 down 0
16 up 0
20 move ${n1} 300
22 mod ctrl 1
23 key c
24 mod ctrl 0
26 artic channel 2
30 mod ctrl 1
31 key v
32 mod ctrl 0
34 artic dump
38 artic channel 3
42 mod ctrl 1
43 key v
44 mod ctrl 0
46 artic dump
")
expect("pasted into a channel without a map" "artic notes 0 0 0")
expect("then into one with its own ids: by the name" "artic notes 5 5 5")
file(WRITE "${OUT}/Strings.sfz" "<global> sw_lokey=24 sw_hikey=25 sw_default=24
<region> sw_last=24 sw_label=Sustain sample=*sine key=60
<region> sw_last=25 sw_label=Staccato sample=*saw key=60
")
run(sfz "10 artic add ${OUT}/Strings.sfz\n20 artic dump\n")
expect("an SFZ instrument brings its keyswitches" "artic Strings: 2 Staccato Key C#1 (25)")
message(STATUS "all passed")
