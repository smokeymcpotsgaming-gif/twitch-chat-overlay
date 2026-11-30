cmake_minimum_required(VERSION 3.22)
project(twitch-chat-overlay VERSION 1.0.3 LANGUAGES C)

# ---------------------------------------------------------------------------
# Locate libobs.
# Preferred: configure with -DCMAKE_PREFIX_PATH=<obs-studio build or install dir>
# so find_package discovers the exported libobs config (OBS 28+).
# In-tree:   add_subdirectory() from an obs-studio checkout also works, because
#            the "libobs" target then exists directly.
# ---------------------------------------------------------------------------
find_package(libobs CONFIG QUIET)

if(TARGET OBS::libobs)
  set(LIBOBS_TARGET OBS::libobs)
elseif(TARGET libobs)
  set(LIBOBS_TARGET libobs)
else()
  message(FATAL_ERROR
    "libobs not found. Configure with "
    "-DCMAKE_PREFIX_PATH=<obs-studio build dir> (see README.md).")
endif()

add_library(twitch-chat-overlay MODULE src/plugin-main.c)
target_link_libraries(twitch-chat-overlay PRIVATE ${LIBOBS_TARGET})
# ShellExecuteW for the "open a chat window" button
if(WIN32)
  target_link_libraries(twitch-chat-overlay PRIVATE shell32 shlwapi)
endif()
set_target_properties(twitch-chat-overlay PROPERTIES
  PREFIX ""
  OUTPUT_NAME "twitch-chat-overlay")

# ---------------------------------------------------------------------------
# Install layout (matches OBS's plugin folders)
#   <obs>/obs-plugins/64bit/twitch-chat-overlay.dll
#   <obs>/data/obs-plugins/twitch-chat-overlay/...
# ---------------------------------------------------------------------------
set(OBS_PLUGIN_DESTINATION "obs-plugins/64bit" CACHE STRING "Plugin install path")
set(OBS_DATA_DESTINATION "data/obs-plugins/twitch-chat-overlay" CACHE STRING "Data install path")

install(TARGETS twitch-chat-overlay
  LIBRARY DESTINATION "${OBS_PLUGIN_DESTINATION}"
  RUNTIME DESTINATION "${OBS_PLUGIN_DESTINATION}")
install(DIRECTORY data/ DESTINATION "${OBS_DATA_DESTINATION}")
