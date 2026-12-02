ADD_SUBDIRECTORY(TDEditor)
ADD_SUBDIRECTORY(TDServer)
ADD_SUBDIRECTORY(TDClient)

# the programs are built into a folder laid out as the installed game, run/
# (run/<config>/ with a multi-config generator such as Visual Studio): TDClient,
# TDServer and TDEditor side by side, each with its data, and the quests
# compiled by TDEditor. So they start from the build folder, and from Visual
# Studio, without installing; the client's "Play local" finds the server there.
if (NOT CMAKE_CROSSCOMPILING)
  get_property(multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
  if (multi_config)
    set(run_dir ${CMAKE_CURRENT_BINARY_DIR}/run/$<CONFIG>)
  else()
    set(run_dir ${CMAKE_CURRENT_BINARY_DIR}/run)
  endif()
  set(stamp_dir ${CMAKE_CURRENT_BINARY_DIR}/run_stamps/$<CONFIG>)

  foreach(part TDClient TDServer TDEditor)
    set_target_properties(${part} PROPERTIES
      RUNTIME_OUTPUT_DIRECTORY ${run_dir}/${part}
      VS_DEBUGGER_WORKING_DIRECTORY ${run_dir}/${part}
    )
  endforeach()
  # as start.bat starts it
  set_target_properties(TDServer PROPERTIES VS_DEBUGGER_COMMAND_ARGUMENTS 28405)

  set(run_files)
  # copies <source> (a file or a folder) to <destination> in the run folder
  # whenever it changed
  function(td_run_copy source destination)
    cmake_path(ABSOLUTE_PATH source)
    if (IS_DIRECTORY ${source})
      file(GLOB_RECURSE files CONFIGURE_DEPENDS ${source}/*)
      string(MAKE_C_IDENTIFIER ${destination} name)
      set(output ${stamp_dir}/${name}.stamp)
      add_custom_command(OUTPUT ${output}
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${source} ${run_dir}/${destination}
        COMMAND ${CMAKE_COMMAND} -E touch ${output}
        DEPENDS ${files}
        COMMENT "Copying ${destination} into the run folder"
      )
    else()
      set(output ${run_dir}/${destination})
      add_custom_command(OUTPUT ${output}
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${source} ${output}
        DEPENDS ${source}
        COMMENT "Copying ${destination} into the run folder"
      )
    endif()
    set(run_files ${run_files} ${output} PARENT_SCOPE)
  endfunction()

  # what the INSTALL rules of the parts put there
  td_run_copy(TDClient/engine.ini TDClient/engine.ini)
  foreach(folder data levels models scripts textures)
    td_run_copy(TDClient/${folder} TDClient/${folder})
  endforeach()
  td_run_copy(${CGE_FONTS_DIR} TDClient/fonts)
  td_run_copy(TDServer/engine.ini TDServer/engine.ini)
  td_run_copy(TDServer/players.dat TDServer/players.dat)
  td_run_copy(TDClient/scripts TDServer/scripts)
  td_run_copy(TDEditor/engine.ini TDEditor/engine.ini)
  td_run_copy(TDEditor/basic TDEditor/basic)

  # a content pack over the game's files, as install_pack.py --pack lays it
  # over an install; again whenever the pack or the files under it change
  set(TORCHDELVE_CONTENT_PACK "" CACHE PATH "a content pack (see tools/install_pack.py) laid over the run folder's files")
  if (TORCHDELVE_CONTENT_PACK)
    cmake_path(ABSOLUTE_PATH TORCHDELVE_CONTENT_PACK OUTPUT_VARIABLE pack)
    if (NOT IS_DIRECTORY ${pack})
      message(FATAL_ERROR "TORCHDELVE_CONTENT_PACK: ${pack} is no folder")
    endif()
    file(GLOB_RECURSE pack_files CONFIGURE_DEPENDS ${pack}/*)
    set(pack_stamp ${stamp_dir}/pack.stamp)
    add_custom_command(OUTPUT ${pack_stamp}
      COMMAND ${CMAKE_COMMAND} -DRUN_DIR=${run_dir} -DPACK=${pack} -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/apply_pack.cmake
      COMMAND ${CMAKE_COMMAND} -E touch ${pack_stamp}
      DEPENDS ${run_files} ${pack_files} ${CMAKE_CURRENT_SOURCE_DIR}/tools/apply_pack.cmake
      COMMENT "Laying the content pack over the run folder"
    )
    list(APPEND run_files ${pack_stamp})
  endif()

  # the quests, as tools/install_pack.py compiles them after installing
  set(quests ${stamp_dir}/quests.stamp)
  add_custom_command(OUTPUT ${quests}
    COMMAND ${CMAKE_COMMAND} -DRUN_DIR=${run_dir} -DEDITOR=$<TARGET_FILE:TDEditor> -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/compile_quests.cmake
    COMMAND ${CMAKE_COMMAND} -E touch ${quests}
    DEPENDS TDEditor ${run_files} ${CMAKE_CURRENT_SOURCE_DIR}/tools/compile_quests.cmake
    COMMENT "Compiling the quests in the run folder"
  )

  add_custom_target(TDRunFiles ALL DEPENDS ${run_files} ${quests})
  add_dependencies(TDServer TDRunFiles)
  # "Play local" starts the server
  add_dependencies(TDClient TDRunFiles TDServer)
endif()
