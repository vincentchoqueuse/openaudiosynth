# engines.cmake — the instruments this firmware is built with (read by both cores' projects).
# "all", or some of: va modal drums mono fm6 wt sampler drone micro piano kick grain hat snare. Engines left out take no flash (code,
# tables, presets) and the state of the synth is as large as the largest engine kept; the selector on the screen
# shows the presets of the engines kept. Their identifiers stay: a preset sent over the network for an engine
# the board does not have is ignored.
#   set(SYNTH_ENGINES piano)            # a piano board
#   set(SYNTH_ENGINES va mono fm6)      # a synth board
set(SYNTH_ENGINES all)

include(${CMAKE_CURRENT_LIST_DIR}/../../../cmake/synth_sources.cmake)
synth_engine_defines(SYNTH_ENGINE_DEFINES ${SYNTH_ENGINES})
