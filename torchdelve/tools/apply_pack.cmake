# Lays a content pack over Torchdelve's run folder (TDClient, TDServer and
# TDEditor side by side), as install_pack.py --pack does over an install
# folder: the pack's TDClient/, TDServer/ and TDEditor/ replace the files of
# the same path, and its pack.ini's appName becomes TDClient/engine.ini's
# appName (the folder of the heroes' saves). The quests are compiled after it.
#
# Usage: cmake -DRUN_DIR=<folder> -DPACK=<pack folder> -P apply_pack.cmake

if (NOT RUN_DIR OR NOT PACK)
  message(FATAL_ERROR "usage: cmake -DRUN_DIR=<folder> -DPACK=<pack folder> -P apply_pack.cmake")
endif()

foreach(part TDClient TDServer TDEditor)
  if (IS_DIRECTORY ${PACK}/${part})
    file(COPY ${PACK}/${part}/ DESTINATION ${RUN_DIR}/${part})
  endif()
endforeach()

if (EXISTS ${PACK}/pack.ini)
  file(STRINGS ${PACK}/pack.ini lines REGEX "^[ \t]*appName[ \t]*=")
  if (lines)
    list(GET lines 0 line)
    string(REGEX REPLACE "#.*" "" line "${line}")
    string(REGEX REPLACE "^[ \t]*appName[ \t]*=[ \t]*" "" name "${line}")
    string(STRIP "${name}" name)
    string(REGEX REPLACE "^\"(.*)\"$" "\\1" name "${name}")
    set(ini ${RUN_DIR}/TDClient/engine.ini)
    file(READ ${ini} text)
    if (text MATCHES "(^|\n)appName[ \t]*=[^\r\n]*")
      string(REGEX REPLACE "(^|\n)appName[ \t]*=[^\r\n]*" "\\1appName = \"${name}\"" text "${text}")
    else()
      set(text "appName = \"${name}\"\r\n${text}")
    endif()
    file(WRITE ${ini} "${text}")
    message(STATUS "the heroes' saves go into the folder ${name}")
  endif()
endif()
