// Gridline — K-484: which registry groups a link unit holds. A group is the code that makes some
// plugins: "builtin" (the instruments and effects of src/engine and their editors in src/app),
// "hosted" (third-party plugins) and one per pack (src/packs/<pack>). The programs hold every
// group. A single-plugin file is compiled with GRIDLINE_SINGLE_GROUPS and GL_GROUP_<name>=1 for
// the groups it needs (src/packs/singles.manifest, cmake/GridlineSingles.cmake), so the registry
// (Registry.cpp, RegistryUi.cpp) never reaches another plugin's code and the linker drops it.
// A new pack: one line in each list below.
#pragma once

#ifndef GRIDLINE_SINGLE_GROUPS
#define GL_GROUP_builtin 1
#define GL_GROUP_hosted 1
#define GL_GROUP_synths 1
#define GL_GROUP_samplers 1
#define GL_GROUP_spacefx 1
#define GL_GROUP_spectral 1
#define GL_GROUP_dynamics 1
#define GL_GROUP_modulation 1
#define GL_GROUP_models 1
#define GL_GROUP_utility 1
#define GL_GROUP_creative 1
#define GL_GROUP_edison 1
#define GL_GROUP_flexpack 1
#define GL_GROUP_tideline 1
#define GL_GROUP_seltmann 1
#define GL_GROUP_plasma 1
#define GL_GROUP_mini 1
#define GL_GROUP_platter 1
#define GL_GROUP_trackerpack 1
#define GL_GROUP_chater 1
#define GL_GROUP_terrace 1
#define GL_GROUP_autox 1
#define GL_GROUP_scribe 1
#define GL_GROUP_furrow 1
#define GL_GROUP_voice 1
#endif
#ifndef GL_GROUP_builtin
#define GL_GROUP_builtin 0
#endif
#ifndef GL_GROUP_hosted
#define GL_GROUP_hosted 0
#endif
#ifndef GL_GROUP_synths
#define GL_GROUP_synths 0
#endif
#ifndef GL_GROUP_samplers
#define GL_GROUP_samplers 0
#endif
#ifndef GL_GROUP_spacefx
#define GL_GROUP_spacefx 0
#endif
#ifndef GL_GROUP_spectral
#define GL_GROUP_spectral 0
#endif
#ifndef GL_GROUP_dynamics
#define GL_GROUP_dynamics 0
#endif
#ifndef GL_GROUP_modulation
#define GL_GROUP_modulation 0
#endif
#ifndef GL_GROUP_models
#define GL_GROUP_models 0
#endif
#ifndef GL_GROUP_utility
#define GL_GROUP_utility 0
#endif
#ifndef GL_GROUP_creative
#define GL_GROUP_creative 0
#endif
#ifndef GL_GROUP_edison
#define GL_GROUP_edison 0
#endif
#ifndef GL_GROUP_flexpack
#define GL_GROUP_flexpack 0
#endif
#ifndef GL_GROUP_tideline
#define GL_GROUP_tideline 0
#endif
#ifndef GL_GROUP_seltmann
#define GL_GROUP_seltmann 0
#endif
#ifndef GL_GROUP_plasma
#define GL_GROUP_plasma 0
#endif
#ifndef GL_GROUP_mini
#define GL_GROUP_mini 0
#endif
#ifndef GL_GROUP_platter
#define GL_GROUP_platter 0
#endif
#ifndef GL_GROUP_trackerpack
#define GL_GROUP_trackerpack 0
#endif
#ifndef GL_GROUP_chater
#define GL_GROUP_chater 0
#endif
#ifndef GL_GROUP_terrace
#define GL_GROUP_terrace 0
#endif
#ifndef GL_GROUP_autox
#define GL_GROUP_autox 0
#endif
#ifndef GL_GROUP_scribe
#define GL_GROUP_scribe 0
#endif
#ifndef GL_GROUP_furrow
#define GL_GROUP_furrow 0
#endif
#ifndef GL_GROUP_voice
#define GL_GROUP_voice 0
#endif

// The packs of this link unit, in registry order: X(<pack>) each.
#if GL_GROUP_synths
#define GL_PACK_synths X(synths)
#else
#define GL_PACK_synths
#endif
#if GL_GROUP_samplers
#define GL_PACK_samplers X(samplers)
#else
#define GL_PACK_samplers
#endif
#if GL_GROUP_spacefx
#define GL_PACK_spacefx X(spacefx)
#else
#define GL_PACK_spacefx
#endif
#if GL_GROUP_spectral
#define GL_PACK_spectral X(spectral)
#else
#define GL_PACK_spectral
#endif
#if GL_GROUP_dynamics
#define GL_PACK_dynamics X(dynamics)
#else
#define GL_PACK_dynamics
#endif
#if GL_GROUP_modulation
#define GL_PACK_modulation X(modulation)
#else
#define GL_PACK_modulation
#endif
#if GL_GROUP_models
#define GL_PACK_models X(models)
#else
#define GL_PACK_models
#endif
#if GL_GROUP_utility
#define GL_PACK_utility X(utility)
#else
#define GL_PACK_utility
#endif
#if GL_GROUP_creative
#define GL_PACK_creative X(creative)
#else
#define GL_PACK_creative
#endif
#if GL_GROUP_edison
#define GL_PACK_edison X(edison)
#else
#define GL_PACK_edison
#endif
#if GL_GROUP_flexpack
#define GL_PACK_flexpack X(flexpack)
#else
#define GL_PACK_flexpack
#endif
#if GL_GROUP_tideline
#define GL_PACK_tideline X(tideline)
#else
#define GL_PACK_tideline
#endif
#if GL_GROUP_seltmann
#define GL_PACK_seltmann X(seltmann)
#else
#define GL_PACK_seltmann
#endif
#if GL_GROUP_plasma
#define GL_PACK_plasma X(plasma)
#else
#define GL_PACK_plasma
#endif
#if GL_GROUP_mini
#define GL_PACK_mini X(mini)
#else
#define GL_PACK_mini
#endif
#if GL_GROUP_platter
#define GL_PACK_platter X(platter)
#else
#define GL_PACK_platter
#endif
#if GL_GROUP_trackerpack
#define GL_PACK_trackerpack X(trackerpack)
#else
#define GL_PACK_trackerpack
#endif
#if GL_GROUP_chater
#define GL_PACK_chater X(chater)
#else
#define GL_PACK_chater
#endif
#if GL_GROUP_terrace
#define GL_PACK_terrace X(terrace)
#else
#define GL_PACK_terrace
#endif
#if GL_GROUP_autox
#define GL_PACK_autox X(autox)
#else
#define GL_PACK_autox
#endif
#if GL_GROUP_scribe
#define GL_PACK_scribe X(scribe)
#else
#define GL_PACK_scribe
#endif
#if GL_GROUP_furrow
#define GL_PACK_furrow X(furrow)
#else
#define GL_PACK_furrow
#endif
#if GL_GROUP_voice
#define GL_PACK_voice X(voice)
#else
#define GL_PACK_voice
#endif
#define GL_PACK_LIST GL_PACK_synths GL_PACK_samplers GL_PACK_spacefx GL_PACK_spectral GL_PACK_dynamics GL_PACK_modulation GL_PACK_models GL_PACK_utility GL_PACK_creative GL_PACK_edison GL_PACK_flexpack GL_PACK_tideline GL_PACK_seltmann GL_PACK_plasma GL_PACK_mini GL_PACK_platter GL_PACK_trackerpack GL_PACK_chater GL_PACK_terrace GL_PACK_autox GL_PACK_scribe GL_PACK_furrow GL_PACK_voice

// Every group name, in registry order (also those this link unit leaves out).
#define GL_ALL_GROUP_NAMES "builtin", "hosted", "synths", "samplers", "spacefx", "spectral", "dynamics", "modulation", "models", "utility", "creative", "edison", "flexpack", "tideline", "seltmann", "plasma", "mini", "platter", "trackerpack", "chater", "terrace", "autox", "scribe", "furrow", "voice"
