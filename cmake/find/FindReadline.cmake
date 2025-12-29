# Find Readline library
find_path(READLINE_INCLUDE_DIR readline/readline.h)
find_library(READLINE_LIBRARY NAMES readline)

if (READLINE_INCLUDE_DIR AND READLINE_LIBRARY)
  set(READLINE_FOUND TRUE)
endif ()

if (READLINE_FOUND)
  if (NOT Readline_FIND_QUIETLY)
    message(STATUS "Found Readline: ${READLINE_LIBRARY}")
  endif ()
else ()
  if (Readline_FIND_REQUIRED)
    message(FATAL_ERROR "Could NOT find Readline")
  endif ()
endif ()

mark_as_advanced(READLINE_INCLUDE_DIR READLINE_LIBRARY)
