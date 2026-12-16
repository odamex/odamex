include(OdamexTargetSettings)

# Use C++17 everywhere
set( CMAKE_CXX_STANDARD 17 )
set( CMAKE_CXX_STANDARD_REQUIRED ON )

# use unquoted #defines
if(COMMAND cmake_policy)
  cmake_policy(SET CMP0005 NEW)
endif(COMMAND cmake_policy)

# Shim flags. [AM] TODO: Test -O3 again sometime.
if(NOT MSVC)
  set(CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE} -O2")
endif()

# #define SHIM_APP for use in the source code
add_definitions(-DSHIM_APP)

# Create directory for Discord SDK
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/discord")

# Get Discord SDK Library
 file(DOWNLOAD
        "https://dl-game-sdk.discordapp.net/3.2.1/discord_game_sdk.zip"
        "${CMAKE_CURRENT_BINARY_DIR}/discord_game_sdk-3.2.1.zip"
        EXPECTED_HASH SHA256=6757bb4a1f5b42aa7b6707cbf2158420278760ac5d80d40ca708bb01d20ae6b4)
 execute_process(COMMAND "${CMAKE_COMMAND}" -E tar xf
        "${CMAKE_CURRENT_BINARY_DIR}/discord_game_sdk-3.2.1.zip"
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/discord")

# Add Discord SDK Library
add_library(dsdk_lib_import SHARED IMPORTED)

string(TOLOWER "${ODAMEX_TARGET_ARCH}" arch_lower) # Upper case in Windows but lowercase on Linux 

# Set library target version
if(arch_lower STREQUAL "i386" OR CMAKE_GENERATOR_PLATFORM STREQUAL "Win32")
set(DISCORD_ARCH "x86")
elseif(arch_lower STREQUAL "amd64")
set(DISCORD_ARCH "x86_64")
elseif(arch_lower STREQUAL "arm")
set(DISCORD_ARCH "aarch64")
else()
message(FATAL_ERROR "Cannot compile shim on this architecture.")
endif()

set(DISCORD_LIB_DIR ${CMAKE_CURRENT_BINARY_DIR}/discord/lib/${DISCORD_ARCH})

message(STATUS ${CMAKE_CURRENT_BINARY_DIR})

if(WIN32)
  configure_file(
    ${DISCORD_LIB_DIR}/discord_game_sdk.dll ${CMAKE_CURRENT_BINARY_DIR}/discord_game_sdk.dll COPYONLY )
  configure_file(
    ${DISCORD_LIB_DIR}/discord_game_sdk.dll.lib ${CMAKE_CURRENT_BINARY_DIR}/discord_game_sdk.dll.lib COPYONLY )
  set_target_properties( dsdk_lib_import PROPERTIES
    IMPORTED_LOCATION ${DISCORD_LIB_DIR}/discord_game_sdk.dll
    IMPORTED_IMPLIB ${DISCORD_LIB_DIR}/discord_game_sdk.dll.lib )
elseif(APPLE)
  configure_file(
    ${DISCORD_LIB_DIR}/discord_game_sdk.dylib ${CMAKE_CURRENT_BINARY_DIR}/discord_game_sdk.dylib COPYONLY )
  set_target_properties(
    dsdk_lib_import PROPERTIES IMPORTED_LOCATION ${CMAKE_CURRENT_BINARY_DIR}/discord_game_sdk.dylib )
else()
  # The SDK's .so has no SONAME, so give it one.
  set(DISCORD_SO_NAME "libdiscord_game_sdk.so")
  configure_file(
    ${DISCORD_LIB_DIR}/discord_game_sdk.so ${CMAKE_CURRENT_BINARY_DIR}/${DISCORD_SO_NAME} COPYONLY )
  set_target_properties(
    dsdk_lib_import PROPERTIES IMPORTED_LOCATION ${CMAKE_CURRENT_BINARY_DIR}/${DISCORD_SO_NAME}
                               IMPORTED_NO_SONAME TRUE )
endif()

set(DISCORD_SOURCE_DIR ${CMAKE_CURRENT_BINARY_DIR}/discord/cpp)

# Shim
file(GLOB SHIM_SOURCES src/*.cpp src/*.h)
file(GLOB SHIM_DISCORD_SOURCES ${CMAKE_CURRENT_BINARY_DIR}/discord/cpp/*.cpp ${CMAKE_CURRENT_BINARY_DIR}/discord/cpp/*.h)
if(WIN32)
  file(GLOB SHIM_WIN32_SOURCES win32/*.h)
  configure_file(win32/shim.rc.in "${CMAKE_CURRENT_BINARY_DIR}/shim.rc" @ONLY)
  list(APPEND SHIM_WIN32_SOURCES "${CMAKE_CURRENT_BINARY_DIR}/shim.rc")
endif()

# Tag source files with correct directories
source_group("Shim" FILES ${SHIM_SOURCES})
source_group("Win32" FILES ${SHIM_WIN32_SOURCES})
source_group("Discord" FILES ${SHIM_DISCORD_SOURCES})

# The Discord SDK's C++ wrapper uses std::int64_t and friends without
# including <cstdint>, which only happens to work with MSVC's headers.
if(NOT MSVC)
  set_source_files_properties(${SHIM_DISCORD_SOURCES} PROPERTIES
    COMPILE_OPTIONS "-include;cstdint")
endif()

if(WIN32 AND NOT MSVC)
  add_definitions(-DWINVER=0x0500)
endif()

add_executable(odashim
  ${SHIM_SOURCES} ${SHIM_WIN32_SOURCES} ${SHIM_DISCORD_SOURCES})
odamex_target_settings(TARGET odashim)

# Copy the Discord SDK runtime next to odashim in the artifact directory
if(WIN32)
  add_custom_command(TARGET odashim POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
    "${DISCORD_LIB_DIR}/discord_game_sdk.dll" $<TARGET_FILE_DIR:odashim> VERBATIM)
endif()

target_link_libraries(odashim dsdk_lib_import asio::asio)

# Odamex launches odashim from its own directory, so look for the Discord SDK
# next to the binary, or in the lib directory when installed.
if(UNIX AND NOT APPLE)
  set_target_properties(odashim PROPERTIES
    BUILD_RPATH "$ORIGIN"
    INSTALL_RPATH "$ORIGIN:$ORIGIN/../${CMAKE_INSTALL_LIBDIR}")
  add_custom_command(TARGET odashim POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
    "${CMAKE_CURRENT_BINARY_DIR}/${DISCORD_SO_NAME}" $<TARGET_FILE_DIR:odashim> VERBATIM)
endif()
if(WIN32)
  target_compile_definitions(odashim PRIVATE _WIN32_WINNT=0x0601)
endif()

target_include_directories(odashim PRIVATE src)
target_include_directories(odashim PUBLIC ${CMAKE_CURRENT_BINARY_DIR}/discord/cpp)
if(WIN32)
  target_include_directories(odashim PRIVATE win32)
endif()

if(WIN32)
  target_link_libraries(odashim winmm wsock32 shlwapi)
elseif(SOLARIS)
  target_link_libraries(odashim socket nsl)
elseif(UNIX)
  find_package(Threads REQUIRED)
  target_link_libraries(odashim pthread)
endif()

if(UNIX AND NOT APPLE)
  target_link_libraries(odashim rt)
endif()

if(APPLE)
elseif(WIN32)
  install(TARGETS odashim
    RUNTIME DESTINATION .
    COMPONENT shim)
else()
  install(TARGETS odashim
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    COMPONENT shim)
  install(FILES "${CMAKE_CURRENT_BINARY_DIR}/${DISCORD_SO_NAME}"
    DESTINATION ${CMAKE_INSTALL_LIBDIR}
    COMPONENT shim)
endif()

# [AM] Not needed right now, but could be in the future...
if(BUILD_OR_FAIL AND NOT TARGET odashim)
  message(FATAL_ERROR "Odashim target could not be generated")
endif()
