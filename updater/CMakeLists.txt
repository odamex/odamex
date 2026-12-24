include(OdamexTargetSettings)

# Shared update core.
#
# Linked by the client, the server and the launcher.
#
# odalaunch cannot see odacommon, so this target must
# depend on nothing but libcurl and the standard
# library - no odacommon, no odaproto, no wxWidgets.

file(GLOB UPDATER_SOURCES CONFIGURE_DEPENDS *.cpp *.h)

add_library(odaupdate STATIC ${UPDATER_SOURCES})
odamex_target_settings(TARGET odaupdate NO_DEPLOYMENT_ARTIFACT)
odamex_target_errors(odaupdate)

target_include_directories(odaupdate PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(odaupdate PUBLIC curl_interface)

source_group("Updater" FILES ${UPDATER_SOURCES})

if(BUILD_OR_FAIL AND NOT TARGET odaupdate)
  message(FATAL_ERROR "Odaupdate target could not be generated")
endif()
