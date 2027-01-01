# SPDX-License-Identifier: GPL-3.0-or-later
# Use the same static readers and compression methods on every platform.
# Keep upstream options local so they cannot change the rest of the build.
function(zh_archive_readers)
  set(root "${LIBSRC}/Archive")
  set(BUILD_SHARED_LIBS OFF)
  set(BUILD_TESTING OFF)
  set(XZ_THREADS no CACHE STRING "liblzma threading")
  set(XZ_ENCODERS "" CACHE STRING "Only build liblzma decoders")
  foreach(option NLS DOC TOOL_XZ TOOL_XZDEC TOOL_LZMADEC TOOL_LZMAINFO MICROLZMA_ENCODER)
    set(XZ_${option} OFF)
  endforeach()
  add_subdirectory("${root}/xz" "${CMAKE_CURRENT_BINARY_DIR}/xz" EXCLUDE_FROM_ALL)

  add_library(zhbz2 STATIC
    ${root}/bzip2/bzlib.c ${root}/bzip2/blocksort.c ${root}/bzip2/compress.c
    ${root}/bzip2/crctable.c ${root}/bzip2/decompress.c ${root}/bzip2/huffman.c
    ${root}/bzip2/randtable.c)
  target_include_directories(zhbz2 PUBLIC "${root}/bzip2")

  # libarchive normally discovers system codecs, crypto libraries and tools.
  # Enable only in-process decoding. No command-line extractors are built.
  foreach(option WERROR MBEDTLS NETTLE OPENSSL MD LIBB2 LZ4 LZO LZMA ZSTD ZLIB BZip2
          LIBXML2 BSDXML EXPAT WIN32_XMLLITE PCREPOSIX PCRE2POSIX CNG TAR CPIO
          CAT UNZIP XATTR ACL TEST COVERAGE INSTALL CLANG_TIDY)
    set(ENABLE_${option} OFF)
  endforeach()
  if(WIN32)
    # Use libarchive's native Windows Unicode conversions even on hosts
    # where an optional, dynamically linked iconv happens to be installed.
    set(ENABLE_ICONV OFF)
  endif()
  set(DONT_FAIL_ON_CRC_ERROR OFF)
  add_subdirectory("${root}/libarchive" "${CMAKE_CURRENT_BINARY_DIR}/libarchive" EXCLUDE_FROM_ALL)
  # The 7z reader uses the in-tree targets directly. The game's zlib has
  # prefixed symbols, so keep its headers and defines local to that reader.
  set_source_files_properties("${root}/libarchive/libarchive/archive_read_support_format_7zip.c"
    TARGET_DIRECTORY archive_static PROPERTIES
    COMPILE_DEFINITIONS "HAVE_LZMA_H=1;HAVE_BZLIB_H=1;HAVE_ZLIB_H=1;Z_PREFIX"
    INCLUDE_DIRECTORIES "${COMP}/ZLib;${root}/xz/src/liblzma/api")
  target_compile_definitions(archive_static INTERFACE LIBARCHIVE_STATIC)
  target_link_libraries(archive_static liblzma zhbz2 compression)
endfunction()
zh_archive_readers()
