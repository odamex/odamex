### asio (standalone, header-only) ###

message(STATUS "Configuring standalone asio...")

add_library(asio INTERFACE)
add_library(asio::asio ALIAS asio)

target_include_directories(asio SYSTEM INTERFACE
  "${CMAKE_CURRENT_SOURCE_DIR}/asio/include")
target_compile_definitions(asio INTERFACE ASIO_STANDALONE ASIO_NO_DEPRECATED)

if(WIN32)
  target_link_libraries(asio INTERFACE ws2_32 mswsock)
else()
  find_package(Threads REQUIRED)
  target_link_libraries(asio INTERFACE Threads::Threads)
endif()
