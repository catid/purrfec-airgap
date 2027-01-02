cmake_minimum_required(VERSION 3.22)
project(purrfec_airgap VERSION 1.1.0 LANGUAGES C CXX)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
  set(_airgap_top_level ON)
else()
  set(_airgap_top_level OFF)
endif()

if(_airgap_top_level AND NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(BUILD_SHARED_LIBS "Build libairgap as a shared library (AIRGAP_1.0)" ON)
option(AIRGAP_BUILD_TESTS "Build purrfec-airgap unit and optical channel torture tests" ${_airgap_top_level})
option(AIRGAP_BUILD_TOOLS "Build airgap_cli tool" ${_airgap_top_level})
option(AIRGAP_WERROR "Treat compiler warnings as errors" ${_airgap_top_level})
option(AIRGAP_ENABLE_WASM_SIMD128 "Enable WebAssembly SIMD128 kernel TU on wasm32" ON)
option(AIRGAP_ANDROID_16K_PAGES "Align ELF PT_LOAD segments to >= 16 KiB (64 KiB on Linux AArch64)" ON)
option(AIRGAP_ENABLE_ZERO_ALLOC_WRAP "Enable Linux --wrap=malloc zero-allocation enforcement in airgap_tests" ON)

set(AIRGAP_WIREHAIR_DIR "" CACHE PATH "Optional local source path to catid/wirehair")
set(AIRGAP_WIREHAIR_TAG "4d0fdcdfd2974c676aa8d959fb4ee4ee9bd0cebe" CACHE STRING "Git revision for the bundled Wirehair dependency")
set(AIRGAP_BOBCAT_DIR "" CACHE PATH "Optional local source path to catid/bobcat")
set(AIRGAP_BOBCAT_TAG "132a4b22c91a2c2d90fede35518027e8209239e8" CACHE STRING "Git revision for the bundled Bobcat dependency")

if(_airgap_top_level AND AIRGAP_BUILD_TESTS)
  include(CTest)
  enable_testing()
endif()

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include(CheckCXXSourceCompiles)

# Probe actual target architecture from the compiler (cross-compile safe)
set(_airgap_saved_try "${CMAKE_TRY_COMPILE_TARGET_TYPE}")
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
check_cxx_source_compiles("#if !defined(__wasm__)\n#error no\n#endif\nint p;\n" _airgap_is_wasm)
check_cxx_source_compiles("#if (!defined(__x86_64__) && !defined(_M_X64)) || defined(__arm64ec__)\n#error no\n#endif\nint p;\n" _airgap_is_x86_64)
check_cxx_source_compiles("#if !defined(__aarch64__) && !defined(_M_ARM64)\n#error no\n#endif\nint p;\n" _airgap_is_aarch64)
check_cxx_source_compiles("#if defined(__aarch64__) || !defined(__ARM_NEON)\n#error no\n#endif\nint p;\n" _airgap_is_arm_neon)
set(CMAKE_TRY_COMPILE_TARGET_TYPE "${_airgap_saved_try}")

if(NOT _airgap_is_wasm)
  set(CMAKE_POSITION_INDEPENDENT_CODE ON)
endif()

# Resolve embedded PIC static dependencies: Wirehair V3 (outer rateless fountain) & Bobcat 2.0.0 (inner soft FEC)
set(_airgap_saved_shared "${BUILD_SHARED_LIBS}")
set(BUILD_SHARED_LIBS OFF)

include(FetchContent)

if(NOT TARGET wirehair::wirehair)
  set(BUILD_TESTS OFF)
  set(WIREHAIR_BUILD_BOTH OFF)
  set(WIREHAIR_STATIC_PIC ON)
  set(WIREHAIR_BUILD_BENCHMARKS OFF)

  if(AIRGAP_WIREHAIR_DIR)
    if(NOT EXISTS "${AIRGAP_WIREHAIR_DIR}/CMakeLists.txt")
      message(FATAL_ERROR "AIRGAP_WIREHAIR_DIR='${AIRGAP_WIREHAIR_DIR}' does not contain CMakeLists.txt")
    endif()
    add_subdirectory("${AIRGAP_WIREHAIR_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/_deps/wirehair-build" EXCLUDE_FROM_ALL)
  else()
    FetchContent_Declare(
      wirehair
      GIT_REPOSITORY https://github.com/catid/wirehair.git
      GIT_TAG        "${AIRGAP_WIREHAIR_TAG}"
    )
    FetchContent_MakeAvailable(wirehair)
  endif()
endif()

if(NOT TARGET bobcat::bobcat)
  # A shared Bobcat target or installed archive must also serve Caracal
  # DATA tags regardless of subdirectory or static link order.
  if(_airgap_top_level AND (_airgap_saved_shared OR _airgap_is_wasm))
    set(BOBCAT_MAX_BLOCK 256)
  else()
    set(BOBCAT_MAX_BLOCK 2048)
  endif()
  set(BOBCAT_BUILD_SHARED OFF)
  set(BOBCAT_BUILD_SOFT_DECISION OFF)
  set(BOBCAT_BUILD_TESTS OFF)
  set(BOBCAT_BUILD_BENCH OFF)
  set(BOBCAT_WARNINGS_AS_ERRORS OFF)

  if(AIRGAP_BOBCAT_DIR)
    if(NOT EXISTS "${AIRGAP_BOBCAT_DIR}/CMakeLists.txt")
      message(FATAL_ERROR "AIRGAP_BOBCAT_DIR='${AIRGAP_BOBCAT_DIR}' does not contain CMakeLists.txt")
    endif()
    add_subdirectory("${AIRGAP_BOBCAT_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/_deps/bobcat-build" EXCLUDE_FROM_ALL)
  else()
    if(CMAKE_VERSION VERSION_GREATER_EQUAL "3.28")
      FetchContent_Declare(
        bobcat
        GIT_REPOSITORY https://github.com/catid/bobcat.git
        GIT_TAG        "${AIRGAP_BOBCAT_TAG}"
        EXCLUDE_FROM_ALL
      )
    else()
      FetchContent_Declare(
        bobcat
        GIT_REPOSITORY https://github.com/catid/bobcat.git
        GIT_TAG        "${AIRGAP_BOBCAT_TAG}"
      )
    endif()
    FetchContent_MakeAvailable(bobcat)
  endif()
endif()

set(BUILD_SHARED_LIBS "${_airgap_saved_shared}")

# Strict C99/C++20 flags (-fno-exceptions -fno-rtti -fno-lto -fstack-usage)
set(AIRGAP_WARN_FLAGS -Wall -Wextra -Wpedantic $<$<BOOL:${AIRGAP_WERROR}>:-Werror>)
set(AIRGAP_BASE_CXX_FLAGS
    ${AIRGAP_WARN_FLAGS}
    -fno-exceptions -fno-rtti -fno-lto -fno-math-errno -ffp-contract=off -fstack-usage)

set(AIRGAP_BASELINE_ISA_FLAGS "")
if(_airgap_is_x86_64)
  set(AIRGAP_BASELINE_ISA_FLAGS -mno-avx -mno-avx2 -mno-avx512f -mno-gfni)
elseif(_airgap_is_aarch64)
  set(AIRGAP_BASELINE_ISA_FLAGS -march=armv8-a)
elseif(_airgap_is_wasm)
  set(AIRGAP_BASELINE_ISA_FLAGS -mno-simd128 -mno-relaxed-simd)
endif()

set(AIRGAP_CORE_SRCS
    abi/layout.c
    src/airgap_common.cpp
    src/airgap_sender.cpp
    src/airgap_receiver.cpp
    src/airgap_continuous.cpp
    src/kernels/airgap_kernels_scalar.cpp
)

add_library(airgap_core_obj OBJECT ${AIRGAP_CORE_SRCS})
set_target_properties(airgap_core_obj PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    C_VISIBILITY_PRESET hidden
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    INTERPROCEDURAL_OPTIMIZATION OFF
)
target_include_directories(airgap_core_obj
    PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_link_libraries(airgap_core_obj PRIVATE wirehair::wirehair bobcat::bobcat)
target_compile_options(airgap_core_obj PRIVATE
    $<$<COMPILE_LANGUAGE:C>:${AIRGAP_WARN_FLAGS} -Wpadded -fno-lto -fstack-usage ${AIRGAP_BASELINE_ISA_FLAGS}>
    $<$<COMPILE_LANGUAGE:CXX>:${AIRGAP_BASE_CXX_FLAGS} -Wunused-function -Wunused-const-variable ${AIRGAP_BASELINE_ISA_FLAGS}>
)

set(AIRGAP_OBJ_LIST $<TARGET_OBJECTS:airgap_core_obj>)

if(_airgap_is_x86_64)
  add_library(airgap_k_avx2 OBJECT src/kernels/airgap_kernels_avx2.cpp)
  set_target_properties(airgap_k_avx2 PROPERTIES
      POSITION_INDEPENDENT_CODE ON CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON INTERPROCEDURAL_OPTIMIZATION OFF)
  target_include_directories(airgap_k_avx2 PRIVATE include src)
  target_compile_definitions(airgap_k_avx2 PRIVATE AIRGAP_HAS_AVX2=1)
  target_compile_definitions(airgap_core_obj PRIVATE AIRGAP_HAS_AVX2=1)
  target_compile_options(airgap_k_avx2 PRIVATE ${AIRGAP_BASE_CXX_FLAGS} -mavx2 -mno-avx512f -mno-gfni
      $<$<CXX_COMPILER_ID:GNU>:-fno-tree-slp-vectorize>)
  list(APPEND AIRGAP_OBJ_LIST $<TARGET_OBJECTS:airgap_k_avx2>)

  add_library(airgap_k_avx512 OBJECT src/kernels/airgap_kernels_avx512.cpp)
  set_target_properties(airgap_k_avx512 PROPERTIES
      POSITION_INDEPENDENT_CODE ON CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON INTERPROCEDURAL_OPTIMIZATION OFF)
  target_include_directories(airgap_k_avx512 PRIVATE include src)
  target_compile_definitions(airgap_k_avx512 PRIVATE AIRGAP_HAS_AVX512BW=1)
  target_compile_definitions(airgap_core_obj PRIVATE AIRGAP_HAS_AVX512BW=1)
  target_compile_options(airgap_k_avx512 PRIVATE ${AIRGAP_BASE_CXX_FLAGS} -mavx512f -mavx512bw -mavx512vl -mno-gfni
      $<$<CXX_COMPILER_ID:GNU>:-fno-tree-slp-vectorize>)
  list(APPEND AIRGAP_OBJ_LIST $<TARGET_OBJECTS:airgap_k_avx512>)
elseif(_airgap_is_aarch64 OR _airgap_is_arm_neon)
  add_library(airgap_k_neon OBJECT src/kernels/airgap_kernels_neon.cpp)
  set_target_properties(airgap_k_neon PROPERTIES
      POSITION_INDEPENDENT_CODE ON CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON INTERPROCEDURAL_OPTIMIZATION OFF)
  target_include_directories(airgap_k_neon PRIVATE include src)
  target_compile_definitions(airgap_k_neon PRIVATE AIRGAP_HAS_NEON=1)
  target_compile_definitions(airgap_core_obj PRIVATE AIRGAP_HAS_NEON=1)
  target_compile_options(airgap_k_neon PRIVATE ${AIRGAP_BASE_CXX_FLAGS}
      $<$<BOOL:${_airgap_is_aarch64}>:-march=armv8-a>)
  list(APPEND AIRGAP_OBJ_LIST $<TARGET_OBJECTS:airgap_k_neon>)
elseif(_airgap_is_wasm AND AIRGAP_ENABLE_WASM_SIMD128)
  add_library(airgap_k_wasm OBJECT src/kernels/airgap_kernels_wasm_simd128.cpp)
  set_target_properties(airgap_k_wasm PROPERTIES
      CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON INTERPROCEDURAL_OPTIMIZATION OFF)
  target_include_directories(airgap_k_wasm PRIVATE include src)
  target_compile_definitions(airgap_k_wasm PRIVATE AIRGAP_HAS_WASM_SIMD128=1)
  target_compile_definitions(airgap_core_obj PRIVATE AIRGAP_HAS_WASM_SIMD128=1)
  target_compile_options(airgap_k_wasm PRIVATE ${AIRGAP_BASE_CXX_FLAGS} -msimd128 -mno-relaxed-simd)
  list(APPEND AIRGAP_OBJ_LIST $<TARGET_OBJECTS:airgap_k_wasm>)
endif()

add_library(airgap ${AIRGAP_OBJ_LIST})
add_library(airgap::airgap ALIAS airgap)
set_target_properties(airgap PROPERTIES
    VERSION ${PROJECT_VERSION}
    SOVERSION 1
    C_VISIBILITY_PRESET hidden
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    INTERPROCEDURAL_OPTIMIZATION OFF
)
target_include_directories(airgap PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
if(NOT BUILD_SHARED_LIBS AND _airgap_top_level AND NOT _airgap_is_wasm)
  # Both pinned static targets consist of TARGET_OBJECTS expressions.
  # Include their objects in the installed archive, keeping the versions paired.
  foreach(dep IN ITEMS wirehair bobcat)
    get_target_property(objects ${dep}::${dep} SOURCES)
    target_sources(airgap PRIVATE ${objects})
  endforeach()
  find_package(Threads REQUIRED)
  target_link_libraries(airgap PRIVATE Threads::Threads)
  if(CMAKE_THREAD_LIBS_INIT)
    set(AIRGAP_PC_RUNTIME " ${CMAKE_THREAD_LIBS_INIT}")
  endif()
  foreach(lib IN LISTS CMAKE_CXX_IMPLICIT_LINK_LIBRARIES)
    if(lib MATCHES "^(stdc\\+\\+|c\\+\\+|m|atomic)$")
      target_link_libraries(airgap INTERFACE "$<$<LINK_LANGUAGE:C>:${lib}>")
      string(APPEND AIRGAP_PC_RUNTIME " -l${lib}")
    endif()
  endforeach()
else()
  target_link_libraries(airgap PRIVATE $<BUILD_INTERFACE:wirehair::wirehair> $<BUILD_INTERFACE:bobcat::bobcat>)
endif()
if(UNIX AND NOT APPLE AND NOT _airgap_is_wasm)
  target_link_libraries(airgap PRIVATE m)
endif()

set(AIRGAP_PAGE_LINK_OPTS "")
if(AIRGAP_ANDROID_16K_PAGES AND (ANDROID OR CMAKE_SYSTEM_NAME STREQUAL "Linux"))
  if(_airgap_is_aarch64 AND NOT ANDROID)
    set(AIRGAP_PAGE_LINK_OPTS "LINKER:-z,max-page-size=65536")
  else()
    set(AIRGAP_PAGE_LINK_OPTS "LINKER:-z,max-page-size=16384")
  endif()
endif()

if(BUILD_SHARED_LIBS)
  target_compile_definitions(airgap_core_obj PRIVATE AIRGAP_SHARED AIRGAP_BUILD)
  target_compile_definitions(airgap INTERFACE AIRGAP_SHARED)
  target_link_options(airgap PRIVATE -fno-lto)
  if(AIRGAP_PAGE_LINK_OPTS)
    target_link_options(airgap PRIVATE ${AIRGAP_PAGE_LINK_OPTS})
  endif()
  if(ANDROID OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_options(airgap PRIVATE "LINKER:--version-script,${CMAKE_CURRENT_SOURCE_DIR}/src/airgap.map")
    set_property(TARGET airgap APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/airgap.map")
  elseif(APPLE)
    target_link_options(airgap PRIVATE "LINKER:-exported_symbols_list,${CMAKE_CURRENT_SOURCE_DIR}/src/airgap.exports")
    set_property(TARGET airgap APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/airgap.exports")
  endif()
  set(AIRGAP_PC_CFLAGS "")
else()
  target_compile_definitions(airgap_core_obj PRIVATE AIRGAP_STATIC)
  target_compile_definitions(airgap PUBLIC AIRGAP_STATIC)
  set(AIRGAP_PC_CFLAGS "-DAIRGAP_STATIC")
endif()

if(AIRGAP_BUILD_TOOLS AND NOT _airgap_is_wasm)
  add_executable(airgap_cli tools/airgap_cli.cpp)
  target_link_libraries(airgap_cli PRIVATE airgap)
  if(_airgap_top_level AND CMAKE_SYSTEM_NAME STREQUAL "Linux"
      AND NOT IS_ABSOLUTE "${CMAKE_INSTALL_BINDIR}"
      AND NOT IS_ABSOLUTE "${CMAKE_INSTALL_LIBDIR}"
      AND NOT DEFINED CMAKE_INSTALL_RPATH
      AND NOT CMAKE_SKIP_RPATH AND NOT CMAKE_SKIP_INSTALL_RPATH)
    if(BUILD_SHARED_LIBS)
      file(RELATIVE_PATH _airgap_lib_from_bin "/${CMAKE_INSTALL_BINDIR}" "/${CMAKE_INSTALL_LIBDIR}")
      set_property(TARGET airgap_cli PROPERTY INSTALL_RPATH "$ORIGIN/${_airgap_lib_from_bin}")
    endif()
    if(AIRGAP_BUILD_TESTS AND NOT CMAKE_CROSSCOMPILING)
      add_test(NAME airgap_installed_cli COMMAND "${CMAKE_COMMAND}"
          "-Dbindir=${CMAKE_INSTALL_BINDIR}" "-Dlibdir=${CMAKE_INSTALL_LIBDIR}"
          "-Dconfig=$<CONFIG>" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/installed_cli.cmake")
    endif()
  endif()
  target_compile_options(airgap_cli PRIVATE ${AIRGAP_WARN_FLAGS} -fno-lto)
  if(AIRGAP_PAGE_LINK_OPTS)
    target_link_options(airgap_cli PRIVATE ${AIRGAP_PAGE_LINK_OPTS})
  endif()
endif()

if(AIRGAP_BUILD_TESTS AND NOT _airgap_is_wasm)
  string(TOLOWER "${CMAKE_CXX_FLAGS} ${CMAKE_EXE_LINKER_FLAGS}" _airgap_flags_lc)
  set(_airgap_has_asan OFF)
  if(_airgap_flags_lc MATCHES "fsanitize=.*address")
    set(_airgap_has_asan ON)
  endif()

  set(video_test_sources ${AIRGAP_CORE_SRCS})
  list(REMOVE_ITEM video_test_sources src/airgap_continuous.cpp)
  add_executable(airgap_video_tests tests/video.cpp ${video_test_sources})
  target_include_directories(airgap_video_tests PRIVATE include src)
  target_compile_options(airgap_video_tests PRIVATE -ffp-contract=off)
  target_link_libraries(airgap_video_tests PRIVATE wirehair::wirehair bobcat::bobcat)
  add_test(NAME airgap_video_tests COMMAND airgap_video_tests)

  add_executable(airgap_tests tests/airgap_tests.cpp)
  target_link_libraries(airgap_tests PRIVATE airgap $<BUILD_INTERFACE:bobcat::bobcat>)
  target_compile_options(airgap_tests PRIVATE ${AIRGAP_WARN_FLAGS} -fno-lto)
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND AIRGAP_ENABLE_ZERO_ALLOC_WRAP AND NOT _airgap_has_asan)
    target_compile_definitions(airgap_tests PRIVATE AIRGAP_ENABLE_MALLOC_WRAP=1)
    if(CMAKE_SIZEOF_VOID_P EQUAL 8)
      set(_airgap_new_wraps -Wl,--wrap=_Znwm -Wl,--wrap=_Znam)
    else()
      set(_airgap_new_wraps -Wl,--wrap=_Znwj -Wl,--wrap=_Znaj)
    endif()
    target_link_options(airgap_tests PRIVATE
        -Wl,--wrap=malloc
        -Wl,--wrap=calloc
        -Wl,--wrap=realloc
        -Wl,--wrap=aligned_alloc
        -Wl,--wrap=posix_memalign
        ${_airgap_new_wraps})
  endif()
  if(AIRGAP_PAGE_LINK_OPTS)
    target_link_options(airgap_tests PRIVATE ${AIRGAP_PAGE_LINK_OPTS})
  endif()
  add_test(NAME airgap_tests COMMAND airgap_tests)

  add_executable(airgap_resample tests/resample.cpp ${AIRGAP_OBJ_LIST})
  target_include_directories(airgap_resample PRIVATE include src)
  target_link_libraries(airgap_resample PRIVATE wirehair::wirehair bobcat::bobcat)
  add_test(NAME airgap_resample COMMAND airgap_resample)

  add_executable(airgap_inner tests/airgap_inner.cpp)
  target_link_libraries(airgap_inner PRIVATE bobcat::bobcat)
  target_compile_options(airgap_inner PRIVATE ${AIRGAP_WARN_FLAGS} -fno-lto)
  add_test(NAME airgap_inner COMMAND airgap_inner)

  add_executable(airgap_channel_sim tests/airgap_channel_sim.cpp)
  target_link_libraries(airgap_channel_sim PRIVATE airgap)
  target_compile_options(airgap_channel_sim PRIVATE ${AIRGAP_WARN_FLAGS} -fno-lto)
  if(AIRGAP_PAGE_LINK_OPTS)
    target_link_options(airgap_channel_sim PRIVATE ${AIRGAP_PAGE_LINK_OPTS})
  endif()
  add_test(NAME airgap_channel_sim COMMAND airgap_channel_sim)

  add_executable(airgap_partial_crop tests/airgap_partial_crop.cpp)
  target_link_libraries(airgap_partial_crop PRIVATE airgap $<BUILD_INTERFACE:bobcat::bobcat>)
  target_compile_options(airgap_partial_crop PRIVATE ${AIRGAP_WARN_FLAGS} -fno-lto)
  if(AIRGAP_PAGE_LINK_OPTS)
    target_link_options(airgap_partial_crop PRIVATE ${AIRGAP_PAGE_LINK_OPTS})
  endif()
  add_test(NAME airgap_partial_crop COMMAND airgap_partial_crop "${CMAKE_CURRENT_SOURCE_DIR}/web/secret-photo.jpg")
endif()

if(_airgap_top_level AND NOT _airgap_is_wasm)
  install(DIRECTORY include/airgap DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
  if(AIRGAP_BUILD_TOOLS)
    install(TARGETS airgap_cli RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
  endif()

  # Compute the relative path even for multiarch install directories.
  if(IS_ABSOLUTE "${CMAKE_INSTALL_LIBDIR}")
      set(AIRGAP_PC_PREFIX "${CMAKE_INSTALL_PREFIX}")
      set(AIRGAP_PC_LIBDIR "${CMAKE_INSTALL_LIBDIR}")
  else()
      file(RELATIVE_PATH _rel "/${CMAKE_INSTALL_LIBDIR}/pkgconfig" "/")
      set(AIRGAP_PC_PREFIX "\${pcfiledir}/${_rel}")
      set(AIRGAP_PC_LIBDIR "\${prefix}/${CMAKE_INSTALL_LIBDIR}")
  endif()
  if(IS_ABSOLUTE "${CMAKE_INSTALL_INCLUDEDIR}")
      set(AIRGAP_PC_INCLUDEDIR "${CMAKE_INSTALL_INCLUDEDIR}")
  else()
      set(AIRGAP_PC_INCLUDEDIR "\${prefix}/${CMAKE_INSTALL_INCLUDEDIR}")
  endif()
  configure_file(
      "${CMAKE_CURRENT_SOURCE_DIR}/cmake/airgap.pc.in"
      "${CMAKE_CURRENT_BINARY_DIR}/airgap.pc"
      @ONLY)
  install(FILES "${CMAKE_CURRENT_BINARY_DIR}/airgap.pc"
          DESTINATION "${CMAKE_INSTALL_LIBDIR}/pkgconfig")

  install(TARGETS airgap
      EXPORT airgapTargets
      LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
      ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
      RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
  install(EXPORT airgapTargets
      FILE airgapTargets.cmake
      NAMESPACE airgap::
      DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/airgap")
  configure_package_config_file(
      "${CMAKE_CURRENT_SOURCE_DIR}/cmake/airgapConfig.cmake.in"
      "${CMAKE_CURRENT_BINARY_DIR}/airgapConfig.cmake"
      INSTALL_DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/airgap")
  write_basic_package_version_file(
      "${CMAKE_CURRENT_BINARY_DIR}/airgapConfigVersion.cmake"
      VERSION ${PROJECT_VERSION}
      COMPATIBILITY SameMajorVersion)
  install(FILES
      "${CMAKE_CURRENT_BINARY_DIR}/airgapConfig.cmake"
      "${CMAKE_CURRENT_BINARY_DIR}/airgapConfigVersion.cmake"
      DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/airgap")
endif()
