# ReforgedFoliage.tga is the project's own generated, bottom-up BGRA atlas.
# Keep the original 256 x 256 cells. Convert to the native RGBA.
file(READ "${ATLAS}" header LIMIT 18 HEX)
if(NOT header STREQUAL "000002000000000000000000000400082008")
    message(FATAL_ERROR "Expected a bottom-up, uncompressed 1024 x 2048 BGRA foliage atlas")
endif()
file(WRITE "${OUT}" "// Generated from ReforgedFoliage.tga, cells 8, 9 and 10.\n")
foreach(row RANGE 0 255)
    math(EXPR offset "18 + (2047 - 512 - ${row}) * 4096")
    file(READ "${ATLAS}" bgra OFFSET ${offset} LIMIT 3072 HEX)
    string(REGEX REPLACE "(..)(..)(..)(..)" "0x\\4\\1\\2\\3u," rgba "${bgra}")
    file(APPEND "${OUT}" "${rgba}\n")
endforeach()
