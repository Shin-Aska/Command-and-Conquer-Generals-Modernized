#	Copyright 2026 İlyas Akın
#	Additional terms under GNU GPL section 7 apply: see LICENSE.md.
#
#	This program is free software: you can redistribute it and/or modify
#	it under the terms of the GNU General Public License as published by
#	the Free Software Foundation, either version 3 of the License, or
#	(at your option) any later version.
#
#	This program is distributed in the hope that it will be useful,
#	but WITHOUT ANY WARRANTY; without even the implied warranty of
#	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
#	GNU General Public License for more details.
#
#	You should have received a copy of the GNU General Public License
#	along with this program.  If not, see <http://www.gnu.org/licenses/>.

cmake_minimum_required(VERSION 3.20)

# The multiplayer fingerprint covers the files under GeneralsMD/Code in byte
# order. Generate the list in the build tree so adding a source never requires
# a second, generated change to be committed.
function(zh_fingerprint_manifest root output)
  find_package(Git QUIET)
  if(Git_FOUND AND EXISTS "${root}/../../.git")
    # Track the worktree's own index, including linked worktrees. Staging a
    # new path must refresh the dependencies of an already configured build.
    execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse --git-path index
      WORKING_DIRECTORY "${root}" OUTPUT_VARIABLE index OUTPUT_STRIP_TRAILING_WHITESPACE
      COMMAND_ERROR_IS_FATAL ANY)
    get_filename_component(index "${index}" ABSOLUTE BASE_DIR "${root}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${index}")

    execute_process(COMMAND "${GIT_EXECUTABLE}" ls-files --unmerged -- .
      WORKING_DIRECTORY "${root}" OUTPUT_VARIABLE conflicts COMMAND_ERROR_IS_FATAL ANY)
    if(conflicts)
      message(FATAL_ERROR "Build fingerprint has unmerged paths:\n${conflicts}")
    endif()
    execute_process(COMMAND "${GIT_EXECUTABLE}" -c core.quotePath=false ls-files --cached -- .
      WORKING_DIRECTORY "${root}" OUTPUT_VARIABLE paths ENCODING UTF-8 COMMAND_ERROR_IS_FATAL ANY)
    if(paths MATCHES "(^|\n)\"" OR paths MATCHES ";")
      message(FATAL_ERROR "Build fingerprint paths must be representable as unquoted CMake list entries")
    endif()
    string(REPLACE "\n" ";" files "${paths}")
    list(REMOVE_ITEM files "")
  else()
    # Source archives lack the index. Start with the shipped tree, omitting
    # local build products and the dependency downloads that vendor scripts
    # unpack before CMake runs. The vendor roots have a '*' ignore rule and
    # explicitly name any shipped files (e.g. the Miles audio backends).
    if(NOT CMAKE_SCRIPT_MODE_FILE)
      set(watch CONFIGURE_DEPENDS)
    endif()
    file(GLOB_RECURSE files ${watch} LIST_DIRECTORIES false RELATIVE "${root}" "${root}/*")
    list(FILTER files EXCLUDE REGEX "(^|/)(__pycache__|build|build-linux|build-mac|build-perf|build-fx|build64|graphify-out)/|[.](pyc|log|wbank)$")
    list(FILTER files EXCLUDE REGEX "^(Libraries/Source/online/(vendor|vcpkg_installed)/|Tools/wnd/|Portraits/modernizedimageportraits[.]big$)")
    set(markers ${files})
    list(FILTER markers INCLUDE REGEX "/[.]gitignore$")
    foreach(marker IN LISTS markers)
      # Ignore markers inside an already excluded dependency.
      if(NOT marker IN_LIST files)
        continue()
      endif()
      file(STRINGS "${root}/${marker}" rules)
      if("*" IN_LIST rules)
        get_filename_component(dir "${marker}" DIRECTORY)
        list(FILTER files EXCLUDE REGEX "^${dir}/")
        foreach(rule IN LISTS rules)
          if(rule MATCHES "^!([^*]+[^*/])$")
            list(APPEND files "${dir}/${CMAKE_MATCH_1}")
          endif()
        endforeach()
      endif()
    endforeach()
  endif()

  # Windows rebuilds the FFmpeg distributions during vendoring.
  list(FILTER files EXCLUDE REGEX "^(Libraries/Source/FFmpeg/dist(-arm64)?/|BuildFingerprint[.]manifest$)")
  if(NOT files)
    message(FATAL_ERROR "Empty build fingerprint manifest for ${root}")
  endif()
  list(SORT files)
  list(JOIN files "\n" contents)
  file(CONFIGURE OUTPUT "${output}" CONTENT "@contents@\n" @ONLY NEWLINE_STYLE LF)
endfunction()

if(CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
  if(NOT DEFINED ROOT)
    get_filename_component(ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
  endif()
  zh_fingerprint_manifest("${ROOT}" "${OUTPUT}")
endif()
