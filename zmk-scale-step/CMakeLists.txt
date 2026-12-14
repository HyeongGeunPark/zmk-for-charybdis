# Copyright (c) 2026 HyeongGeun Park
# SPDX-License-Identifier: MIT

# No library at all on the halves: an empty one draws a CMake warning.
if(CONFIG_ZMK_INPUT_PROCESSOR_SCALE_STEP)
  zephyr_library()
  zephyr_library_include_directories(${APPLICATION_SOURCE_DIR}/include)
  zephyr_library_sources(src/input_processor_scale_step.c)
  zephyr_library_sources_ifdef(CONFIG_ZMK_BEHAVIOR_SCALE_STEP src/behavior_scale_step.c)
endif()
