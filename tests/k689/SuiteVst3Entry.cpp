// Gridline test — the Gridline Suite's VST3 entry built into the test itself, under a name of its own (test_k689_closed_window.cpp).
#define GRIDLINE_SUITE "gridline"
#define GetPluginFactory GetSuitePluginFactory
#define ModuleEntry SuiteModuleEntry
#define ModuleExit SuiteModuleExit
#include "../../src/plugin/Vst3Entry.cpp"
