### libcurl ###

# The client needs libcurl for WAD downloads whether or not the updater is
# built, the server and launcher only need it for the updater.
if(BUILD_CLIENT OR BUILD_TESTS OR (ENABLE_UPDATER AND (BUILD_SERVER OR BUILD_LAUNCHER)))
  if(USE_INTERNAL_CURL)
    # [AM] Don't put an early return in this block, otherwise you run the risk
    #      of changes in the build cache not percolating down to the library.

    message(STATUS "Compiling internal CURL...")

    # Set vars so the finder can find them.
    set(CURL_INCLUDE_DIR
      "${CMAKE_CURRENT_BINARY_DIR}/local/include")
    set(CURL_LIBRARY
      "${CMAKE_CURRENT_BINARY_DIR}/local/lib/libcurl${libsuffix}")

    # Every URL the updater touches is HTTPS, so the internal build has to
    # carry a TLS backend.
    # Schannel ships with Windows, everywhere else asks for OpenSSL,
    # and curl's own generate step fails loudly if it is
    # missing rather than quietly producing an HTTP-only library.
    if(WIN32)
      set(_COMPILE_CURL_WINSSL ON)
      set(_COMPILE_CURL_OPENSSL OFF)
    else()
      set(_COMPILE_CURL_WINSSL OFF)
      set(_COMPILE_CURL_OPENSSL ON)
    endif()

    # Generate the build.
    execute_process(COMMAND "${CMAKE_COMMAND}"
      -S "${CMAKE_CURRENT_SOURCE_DIR}/curl"
      -B "${CMAKE_CURRENT_BINARY_DIR}/curl-build"
      -G "${CMAKE_GENERATOR}"
      -A "${CMAKE_GENERATOR_PLATFORM}"
      -T "${CMAKE_GENERATOR_TOOLSET}"
      "-DCMAKE_C_COMPILER=${CMAKE_C_COMPILER}"
      "-DCMAKE_LINKER=${CMAKE_LINKER}"
      "-DCMAKE_RC_COMPILER=${CMAKE_RC_COMPILER}"
      "-DCMAKE_BUILD_TYPE=RelWithDebInfo"
      "-DCMAKE_INSTALL_PREFIX=${CMAKE_CURRENT_BINARY_DIR}/local"
      "-DBUILD_CURL_EXE=OFF"
      "-DBUILD_EXAMPLES=OFF"
      "-DBUILD_LIBCURL_DOCS=OFF"
      "-DBUILD_MISC_DOCS=OFF"
      "-DBUILD_SHARED_LIBS=OFF"
      "-DBUILD_TESTING=OFF"
      "-DCURL_USE_LIBSSH2=OFF"
      "-DCURL_USE_SCHANNEL=${_COMPILE_CURL_WINSSL}"
      "-DCURL_USE_OPENSSL=${_COMPILE_CURL_OPENSSL}"
      "-DCURL_USE_LIBPSL=OFF"
      "-DCURL_ZLIB=OFF"
      "-DHTTP_ONLY=ON")
    unset(_COMPILE_CURL_WINSSL)
    unset(_COMPILE_CURL_OPENSSL)

    # Compile the library.
    execute_process(COMMAND "${CMAKE_COMMAND}"
      --build "${CMAKE_CURRENT_BINARY_DIR}/curl-build"
      --config RelWithDebInfo --target install)
  endif()

  find_package(CURL)
  if(TARGET CURL::libcurl)
    add_library(curl_interface INTERFACE)
    target_link_libraries(curl_interface INTERFACE CURL::libcurl)
    set_target_properties(curl_interface PROPERTIES GLOBAL True)
    if(WIN32)
      target_link_libraries(curl_interface INTERFACE ws2_32 crypt32)
    endif()
  endif()
endif()
