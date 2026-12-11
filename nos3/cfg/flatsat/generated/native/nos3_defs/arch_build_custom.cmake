add_compile_options(-std=c99 -Wall -Wno-address-of-packed-member -D_DEFAULT_SOURCE -D_POSIX_C_SOURCE=200809L)
if(CFE_SYSTEM_PSPNAME STREQUAL "nos-linux")
  include("${CMAKE_CURRENT_LIST_DIR}/arch_nos3_dependencies.cmake")
endif()
