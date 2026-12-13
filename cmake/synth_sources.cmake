# synth_sources.cmake — the sources of the DSP engine and the MIDI parser, relative to the repository root.
# Shared by the host build (CMakeLists.txt) and the board projects (target/*/app), so every build compiles
# the same files.
set(SYNTH_DSP_SOURCES
  dsp/core/sin_table.c
  dsp/core/kit.c
  dsp/osc/polyblep.c
  dsp/osc/tines_measured.c
  dsp/osc/tines_data.c
  dsp/osc/unison.c
  dsp/filter/svf_tpt.c
  dsp/filter/ladder.c
  dsp/filter/comb.c
  dsp/filter/formant.c
  dsp/filter/scream.c
  dsp/filter/vfilter.c
  dsp/filter/morph.c
  dsp/filter/dcblock.c
  dsp/env/adsr.c
  dsp/env/env_rl.c
  dsp/mod/lfo.c
  dsp/mod/tempo.c
  dsp/mod/notefx.c
  dsp/mod/partmod.c
  dsp/env/mseg.c
  dsp/voice/voicemod.c
  dsp/mod/params.c
  dsp/global_params.c
  dsp/voice/voice_alloc.c
  dsp/voice/vpoly.c
  dsp/voice/perc.c
  dsp/engines/va.c
  dsp/engines/modal.c
  dsp/engines/drums.c
  dsp/engines/mono.c
  dsp/engines/fm6.c
  dsp/engines/wt.c
  dsp/engines/drone.c
  dsp/engines/micro.c
  dsp/engines/piano.c
  dsp/engines/kick.c
  dsp/engines/grain.c
  dsp/engines/hat.c
  dsp/engines/snare.c
  dsp/engines/sampler.c
  dsp/osc/splay.c
  dsp/osc/splay_table.c
  dsp/osc/wavetable.c
  dsp/osc/wt_factory.c
  dsp/core/fft.c
  dsp/engines/registry.c
  dsp/fx/reverb.c
  dsp/fx/concert.c
  dsp/fx/delay.c
  dsp/fx/chorus.c
  dsp/fx/dist.c
  dsp/fx/eq.c
  dsp/fx/spatial.c
  dsp/fx/rotary.c
  dsp/fx/comp.c
  dsp/fx/duck.c
  dsp/fx/limiter.c
  dsp/fx/phaser.c
  dsp/fx/tape.c
  dsp/fx/flanger.c
  dsp/fx/busfx.c
  dsp/fx/rack.c
  dsp/mix/mixer.c
  dsp/synth.c
)
set(SYNTH_MIDI_SOURCES
  midi/midi.c
  midi/link.c
  midi/udpip.c
  midi/usbdesc.c
)
# strict flags of dsp/ and midi/ (CLAUDE.md: float only, no fused multiply-add for bit-exact results)
set(SYNTH_DSP_FLAGS -Wdouble-promotion -Wpedantic -Wshadow -ffp-contract=off)

# ---- which engines a build has ----
# Every build has them all unless it asks for some: synth_engine_defines(<out> piano mono) gives the definitions
# (SYNTH_NO_VA, SYNTH_NO_WT...) that leave every other engine out of the registry (dsp/engines/registry.h), so
# their code and tables are not linked and the state is as large as the largest engine kept. "all" or no name:
# no definition.
set(SYNTH_ALL_ENGINES va modal drums mono fm6 wt sampler drone micro piano kick grain hat snare)
function(synth_engine_defines out)
  set(defs)
  if(ARGN AND NOT "${ARGN}" STREQUAL "all")
    foreach(e ${ARGN})
      if(NOT e IN_LIST SYNTH_ALL_ENGINES)
        message(FATAL_ERROR "unknown engine '${e}' (engines: ${SYNTH_ALL_ENGINES})")
      endif()
    endforeach()
    foreach(e ${SYNTH_ALL_ENGINES})
      if(NOT e IN_LIST ARGN)
        string(TOUPPER ${e} upper)
        list(APPEND defs SYNTH_NO_${upper})
      endif()
    endforeach()
  endif()
  set(${out} ${defs} PARENT_SCOPE)
endfunction()
