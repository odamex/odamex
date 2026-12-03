include(CheckCXXCompilerFlag)

function(checked_add_compile_flag _LIST _FLAG _VAR)
  check_cxx_compiler_flag(${_FLAG} ${_VAR})
  if(${_VAR})
    set(NEW_LIST ${${_LIST}})
    list(APPEND NEW_LIST ${_FLAG})
    set(${_LIST} ${NEW_LIST} PARENT_SCOPE)
  endif()
endfunction()

function(odamex_target_settings)
  set(options NO_DEPLOYMENT_ARTIFACT)
  set(oneValueArgs TARGET)
  set(multiValueArgs )

  cmake_parse_arguments(PARSE_ARGV 0 arg "${options}" "${oneValueArgs}" "${multiValueArgs}")

  set(ODAMEX_DLLS "")

  set_target_properties("${arg_TARGET}" PROPERTIES CXX_STANDARD 20)

  if (NOT arg_NO_DEPLOYMENT_ARTIFACT)
    set_target_properties("${arg_TARGET}" PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${ODAMEX_ARTIFACT_DIR}")
  endif()

  if(HAS_LTO)
    set_property(TARGET "${arg_TARGET}"
      PROPERTY INTERPROCEDURAL_OPTIMIZATION TRUE)
  endif()

  if(APPLE)
    target_compile_definitions("${arg_TARGET}" PRIVATE OSX UNIX)
    set_target_properties("${arg_TARGET}" PROPERTIES
      XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY "")
  elseif(SOLARIS)
    target_compile_definitions("${arg_TARGET}" PRIVATE SOLARIS UNIX BSD_COMP)
    target_compile_options("${arg_TARGET}" PRIVATE -gstabs+)
  elseif(UNIX)
    target_compile_definitions("${arg_TARGET}" PRIVATE UNIX)
  endif()

  target_compile_definitions("${arg_TARGET}" PRIVATE $<$<CONFIG:Debug>:ODAMEX_DEBUG>)

  if (WIN32)
      target_compile_definitions("${arg_TARGET}"
          PRIVATE
            _CRT_SECURE_NO_WARNINGS
            WIN32_LEAN_AND_MEAN
            NOMINMAX
            NODRAWTEXT
            )
  endif()

  if(MSVC)
    target_compile_options("${arg_TARGET}" PRIVATE /MP)
    if(USE_SANITIZE_ADDRESS)
      target_compile_options("${arg_TARGET}" PRIVATE /fsanitize=address)
    endif()
  else()
    target_compile_options("${arg_TARGET}" PRIVATE -Wall -Wextra)

    if(USE_GPROF)
      target_compile_options("${arg_TARGET}" PRIVATE -p)
    endif()

    if(USE_COLOR_DIAGNOSTICS)
      if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options("${arg_TARGET}" PRIVATE -fcolor-diagnostics)
      else()
        target_compile_options("${arg_TARGET}" PRIVATE -fdiagnostics-color=always)
      endif()
    endif()

    if(USE_STATIC_STDLIB)
      target_link_options("${arg_TARGET}" PRIVATE -static-libgcc -static-libstdc++)
    endif()

    if(USE_SANITIZE_ADDRESS)
      target_compile_options("${arg_TARGET}" PRIVATE
        -fsanitize=address -O1 -fno-omit-frame-pointer -fno-optimize-sibling-calls)
      target_link_options("${arg_TARGET}" PRIVATE -fsanitize=address)
    endif()

    if(USE_SANITIZE_THREAD)
      target_compile_options("${arg_TARGET}" PRIVATE
        -fsanitize=thread -O1 -fno-omit-frame-pointer -fno-optimize-sibling-calls)
      target_link_options("${arg_TARGET}" PRIVATE -fsanitize=thread)
    endif()

    if(USE_SANITIZE_UNDEFINED)
      # doom is full of left shifts of negative values, which is UB
      # but since there's so many, it drowns out the rest of the UB warnings
      target_compile_options("${arg_TARGET}" PRIVATE
        -fsanitize=undefined -fno-sanitize=shift -O1)
      target_link_options("${arg_TARGET}" PRIVATE -fsanitize=undefined -fno-sanitize=shift)
    endif()

    # not using cmake_path append or normalize because macro-prefix-map
    # relies on string matching, so we don't want to modify anything else
    # except for making sure we have a trailing slash
    set(SOURCE_ROOT "${CMAKE_SOURCE_DIR}")
    set(BUILD_ROOT "${CMAKE_BINARY_DIR}")

    if (NOT SOURCE_ROOT MATCHES "/$")
      set(SOURCE_ROOT "${SOURCE_ROOT}/")
    endif()

    if (NOT BUILD_ROOT MATCHES "/$")
      set (BUILD_ROOT "${BUILD_ROOT}/")
    endif()

    target_compile_options("${arg_TARGET}" PRIVATE -fmacro-prefix-map="${SOURCE_ROOT}"= -fmacro-prefix-map="${BUILD_ROOT}"=)
  endif()

  # Add checked compile options - mostly taken from:
  # https://kristerw.blogspot.com/2017/09/useful-gcc-warning-options-not-enabled.html
  if(MSVC)
    checked_add_compile_flag(CHECKED_OPTIONS /wd26812 WD_26812)
    checked_add_compile_flag(CHECKED_OPTIONS /permissive- PERMISSIVE_DISABLED)
    checked_add_compile_flag(CHECKED_OPTIONS /Zc:__cplusplus CORRECT_CPLUSPLUS)
    checked_add_compile_flag(CHECKED_OPTIONS /utf-8 UTF8_SOURCE)
    checked_add_compile_flag(CHECKED_RELEASE_OPTIONS /GL MSVC_GL)
  else()
    checked_add_compile_flag(CHECKED_OPTIONS -Werror=format-security W_FORMAT_SECURITY)
    checked_add_compile_flag(CHECKED_OPTIONS -Wduplicated-cond W_DUPLICATED_COND)
    checked_add_compile_flag(CHECKED_OPTIONS -Wduplicated-branches W_DUPLICATED_BRANCHES)
    checked_add_compile_flag(CHECKED_OPTIONS -Wrestrict W_RESTRICT)
    checked_add_compile_flag(CHECKED_OPTIONS -Wnull-dereference W_NULL_DEREFERENCE)
    checked_add_compile_flag(CHECKED_OPTIONS -Wuseless-cast W_USELESS_CAST)
    checked_add_compile_flag(CHECKED_OPTIONS -Wformat=2 W_FORMAT_2)
    checked_add_compile_flag(CHECKED_OPTIONS -Wno-unused-parameter W_NO_UNUSED_PARAMETER)
    checked_add_compile_flag(CHECKED_OPTIONS -Wstrict-aliasing W_STRICT_ALIASING)
  endif()
  target_compile_options("${arg_TARGET}" PRIVATE ${CHECKED_OPTIONS})
  target_compile_options("${arg_TARGET}" PRIVATE $<$<NOT:$<CONFIG:Debug>>:${CHECKED_RELEASE_OPTIONS}>)

  # Add link options - checked link options need at least 3.18.
  if(MSVC)
    if(USE_SANITIZE_ADDRESS)
      target_link_options("${arg_TARGET}" PRIVATE /INCREMENTAL:NO)
    else()
      target_link_options("${arg_TARGET}" PRIVATE $<$<NOT:$<CONFIG:Debug>>:/INCREMENTAL:NO>)
    endif()
    target_link_options("${arg_TARGET}" PRIVATE $<$<NOT:$<CONFIG:Debug>>:/LTCG>)
  endif()

  # Ensure we get a useful stack trace on Linux.
  if(UNIX AND NOT APPLE)
    target_link_options("${arg_TARGET}" PRIVATE -rdynamic)
  endif()

  if(MINGW)
    # MinGW builds require a bunch of extra libraries.
    get_filename_component(MINGW_DLL_DIR "${CMAKE_CXX_COMPILER}" DIRECTORY)

    # Chocolatey tries to be cute and wraps all the binaries so they don't need
    # their DLL files, so we special-case that here.
    if(NOT EXISTS "${MINGW_DLL_DIR}/libgcc_s_seh-1.dll")
      get_filename_component(MINGW_DLL_DIR
        "${MINGW_DLL_DIR}/../lib/mingw/tools/install/mingw64/bin"
        REALPATH BASE_DIR "${CMAKE_BINARY_DIR}"
      )
    endif()

    list(APPEND ODAMEX_DLLS
      "${MINGW_DLL_DIR}/libgcc_s_seh-1.dll"
      "${MINGW_DLL_DIR}/libstdc++-6.dll"
      "${MINGW_DLL_DIR}/libwinpthread-1.dll"
    )
  endif()

  # Copy library files to target directory.
  foreach(ODAMEX_DLL ${ODAMEX_DLLS})
    add_custom_command(TARGET "${arg_TARGET}" POST_BUILD
      COMMAND "${CMAKE_COMMAND}" -E copy_if_different
      "${ODAMEX_DLL}" $<TARGET_FILE_DIR:${arg_TARGET}> VERBATIM)
  endforeach()
endfunction()

# Enable some extra compilation errors that we probably only want to apply to the more well-maintained targets
function(odamex_target_errors _TARGET)
  if(MSVC)
    # ideally, enable C26475 and C26493, but I can't figure it out
  else()
    checked_add_compile_flag(CHECKED_OPTIONS -Werror=old-style-cast W_ERR_OLD_STYLE_CAST)
    checked_add_compile_flag(CHECKED_OPTIONS -Werror=class-memaccess W_ERR_CLASS_MEMACCESS)
    checked_add_compile_flag(CHECKED_OPTIONS -Werror=cast-function-type W_ERR_CAST_FUNCTION_TYPE)
    checked_add_compile_flag(CHECKED_OPTIONS -Werror=reorder W_ERR_REORDER)
    checked_add_compile_flag(CHECKED_OPTIONS -Werror=init-self W_ERR_INIT_SELF)
    if (NOT APPLE)
      # on macOS this gives errors for NULL too, and we have too many of those for now
      checked_add_compile_flag(CHECKED_OPTIONS -Werror=zero-as-null-pointer-constant W_ERR_ZERO_AS_NULL)
    endif()
    checked_add_compile_flag(CHECKED_OPTIONS -Werror=non-virtual-dtor W_ERR_NON_VIRTUAL_DTOR)
  endif()
  target_compile_options("${_TARGET}" PRIVATE ${CHECKED_OPTIONS})
  target_compile_options("${_TARGET}" PRIVATE $<$<NOT:$<CONFIG:Debug>>:${CHECKED_RELEASE_OPTIONS}>)
endfunction()
