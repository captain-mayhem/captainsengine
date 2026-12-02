# Compiles Torchdelve's quests in a folder laid out as the installed game
# (TDClient, TDServer and TDEditor side by side), as install_pack.py does: for
# each level package TDClient/levels/<package>/levels.dat lists, TDEditor
# compiles TDEditor/<package>/<quest>.map, and the results go where the client
# (.tdm, .lua, and the level .json it draws) and the server (.tdm, .lua) load
# them.
#
# Usage: cmake -DRUN_DIR=<folder> -DEDITOR=<TDEditor executable> -P compile_quests.cmake

if (NOT RUN_DIR OR NOT EDITOR)
  message(FATAL_ERROR "usage: cmake -DRUN_DIR=<folder> -DEDITOR=<TDEditor executable> -P compile_quests.cmake")
endif()

set(editor_dir ${RUN_DIR}/TDEditor)
set(levels_root ${RUN_DIR}/TDClient/levels)
file(GLOB listings ${levels_root}/*/levels.dat)
set(failed)
foreach(listing ${listings})
  cmake_path(GET listing PARENT_PATH package_dir)
  cmake_path(GET package_dir FILENAME package)
  # the count, then the quests
  file(STRINGS ${listing} names REGEX "[^ \t\r\n]")
  list(POP_FRONT names)
  set(maps)
  set(quests)
  foreach(name ${names})
    string(STRIP "${name}" name)
    set(source ${editor_dir}/${package}/${name})
    if (NOT EXISTS ${source}.map)
      list(APPEND failed "${package}/${name}: no .map")
      continue()
    endif()
    # a .tdm left from before would hide a failed compile
    file(REMOVE ${source}.tdm)
    list(APPEND maps ${source}.map)
    list(APPEND quests ${name})
  endforeach()
  if (NOT maps)
    continue()
  endif()
  execute_process(COMMAND ${EDITOR} ${maps} WORKING_DIRECTORY ${editor_dir} OUTPUT_QUIET ERROR_QUIET)
  set(server_dir ${RUN_DIR}/TDServer/levels/${package})
  file(MAKE_DIRECTORY ${server_dir})
  foreach(name ${quests})
    set(source ${editor_dir}/${package}/${name})
    if (NOT EXISTS ${source}.tdm)
      list(APPEND failed "${package}/${name}: not compiled")
      continue()
    endif()
    file(COPY ${source}.tdm ${source}.lua ${source}.json DESTINATION ${package_dir})
    file(COPY ${source}.tdm ${source}.lua DESTINATION ${server_dir})
    message(STATUS "compiled ${package}/${name}")
  endforeach()
endforeach()

if (failed)
  list(JOIN failed "\n" failed)
  message(FATAL_ERROR "quests not compiled (TDEditor's engine.log in ${editor_dir} says why):\n${failed}")
endif()
