# The interface's catalogues the Windows executables build in: every
# lang/<code>.po without its entries flagged "#, linux-only" (strings used
# only by code the Windows build never compiles: tools/lang_sync flags them).
# The other builds embed the catalogues whole (cmake/embed_languages.cmake).
# Run by the build, after tools/lang_sync (cmake/languages.cmake):
#
#   cmake -DLANG_DIR=<repo>/lang -DOUT_DIR=<folder> -P cmake/windows_languages.cmake
#
# Each <code>.po is written to OUT_DIR only when its text changes (the
# resources that depend on it are not rebuilt for nothing).
if(NOT LANG_DIR OR NOT OUT_DIR)
    message(FATAL_ERROR "windows_languages.cmake: -DLANG_DIR=<lang folder> -DOUT_DIR=<folder> are needed")
endif()

file(MAKE_DIRECTORY ${OUT_DIR})
file(GLOB pos LIST_DIRECTORIES false ${LANG_DIR}/*.po)
foreach(po ${pos})
    get_filename_component(name ${po} NAME)
    file(READ ${po} text)
    string(REPLACE "\r\n" "\n" text "${text}")
    # an entry: the blank line before it and its lines (the last one's end
    # left for the next entry's blank line), dropped when one of its "#,"
    # lines has the flag
    string(REGEX REPLACE "\n\n([^\n]+\n)*#,[^\n]*linux-only[^\n]*(\n[^\n]+)*" "" text "${text}")
    file(WRITE ${OUT_DIR}/${name}.tmp "${text}")
    file(COPY_FILE ${OUT_DIR}/${name}.tmp ${OUT_DIR}/${name} ONLY_IF_DIFFERENT)
    file(REMOVE ${OUT_DIR}/${name}.tmp)
endforeach()
