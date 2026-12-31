##################################################
# thread_system_targets.cmake
#
# Target creation and configuration for thread_system
# Handles library targets and subdirectory builds
##################################################

##################################################
# Configure build directories
##################################################
function(setup_build_directories)
  # Set output directories for binaries, libraries, and archives
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin PARENT_SCOPE)
  set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib PARENT_SCOPE)
  set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib PARENT_SCOPE)

  message(STATUS "Build directories configured")
endfunction()

##################################################
# Create thread_system library targets
##################################################
function(create_thread_system_targets)
  # Set up include directories for the standard layout
  set(THREAD_SYSTEM_INCLUDE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/include)
  set(THREAD_SYSTEM_SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/src)

  include_directories(${THREAD_SYSTEM_INCLUDE_DIR})

  # Collect source files from the standard layout
  file(GLOB_RECURSE THREAD_SYSTEM_HEADERS
    ${THREAD_SYSTEM_INCLUDE_DIR}/kcenon/thread/*.h
  )

  file(GLOB_RECURSE THREAD_SYSTEM_SOURCES
    ${THREAD_SYSTEM_SOURCE_DIR}/*.cpp
  )

  # Create the main library
  add_library(thread_system STATIC
    ${THREAD_SYSTEM_SOURCES}
    ${THREAD_SYSTEM_HEADERS}
  )

  target_include_directories(thread_system
    PUBLIC
      $<BUILD_INTERFACE:${THREAD_SYSTEM_INCLUDE_DIR}>
      $<INSTALL_INTERFACE:include>
  )

  # Aliases retained for downstream consumers (samples, benchmarks, integration
  # tests) that still link against the legacy target names. The forwarding
  # header stubs in utilities/include/ and core/{sync,base}/include/ remain
  # in place for one release per the EPIC #683 deprecation policy.
  # thread_pool / typed_thread_pool are included because in-tree tests and
  # examples link against those names while only thread_base/utilities/
  # interfaces were aliased before, so a clean configure with tests enabled
  # failed with "target thread_pool not found". The installed package already
  # exposes thread_system::thread_pool and thread_system::typed_thread_pool via
  # thread_system-config.cmake.in, so these aliases make the in-tree target
  # graph match the exported one (issue #696).
  add_library(thread_base ALIAS thread_system)
  add_library(thread_pool ALIAS thread_system)
  add_library(typed_thread_pool ALIAS thread_system)
  add_library(utilities ALIAS thread_system)
  add_library(interfaces ALIAS thread_system)

  # Note: fmt library is no longer used - using C++20 std::format exclusively
  # The HAS_FMT_LIBRARY definition and fmt linking have been removed

  # Link common_system when found via find_package(common_system CONFIG)
  # This is required for vcpkg/find_package consumers to get transitive
  # include directories and dependencies from the kcenon::common_system target
  if(TARGET kcenon::common_system)
    target_link_libraries(thread_system PUBLIC kcenon::common_system)
    message(STATUS "thread_system: linked kcenon::common_system target")
  elseif(COMMON_SYSTEM_INCLUDE_DIR)
    # common_system was found by path (a preset COMMON_SYSTEM_INCLUDE_DIR or a
    # sibling checkout) and provides no target. Export its include directory so
    # add_subdirectory() and FetchContent consumers can compile the public
    # headers, which include kcenon/common headers.
    target_include_directories(thread_system PUBLIC
      $<BUILD_INTERFACE:${COMMON_SYSTEM_INCLUDE_DIR}>
    )
    message(STATUS "thread_system: exporting common_system include directory ${COMMON_SYSTEM_INCLUDE_DIR}")
  endif()

  # Public headers read these definitions: di/service_registration.h is empty
  # without BUILD_WITH_COMMON_SYSTEM, and typed_thread_pool_t derives from
  # common::interfaces::IExecutor only when KCENON_HAS_COMMON_EXECUTOR is 1.
  # The library is always compiled with both (thread_system_dependencies.cmake),
  # so consumers must see the same values.
  target_compile_definitions(thread_system PUBLIC
    BUILD_WITH_COMMON_SYSTEM
    KCENON_HAS_COMMON_EXECUTOR=1
  )

  # Every selected public-header feature is applied to both the archive and
  # consumers. pkg-config reads this target property rather than redoing probes.
  get_property(_public_features DIRECTORY PROPERTY THREAD_SYSTEM_PUBLIC_FEATURES)
  target_compile_definitions(thread_system PUBLIC ${_public_features})
  if(THREAD_ENABLE_WORK_STEALING)
    target_compile_definitions(thread_system PUBLIC THREAD_WORK_STEALING_ENABLED=1)
  endif()
  if(THREAD_ENABLE_JOB_SLAB_ALLOCATOR)
    target_compile_definitions(thread_system PUBLIC THREAD_ENABLE_JOB_SLAB_ALLOCATOR=1)
  else()
    target_compile_definitions(thread_system PUBLIC THREAD_ENABLE_JOB_SLAB_ALLOCATOR=0)
  endif()

  # Test-only symbols are compiled into the actual library with its own flags.
  # Installed consumers compare their layout/feature snapshot with these symbols.
  if(THREAD_BUILD_ABI_TESTS)
    target_sources(thread_system PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}/tests/installed_consumer/library_probe.cpp)
  endif()

  if(DEFINED THREAD_SYSTEM_SIMDUTF_FOUND AND THREAD_SYSTEM_SIMDUTF_FOUND)
    target_link_libraries(thread_system PUBLIC ${THREAD_SYSTEM_SIMDUTF_TARGET})
    message(STATUS "thread_system: simdutf support enabled")
  endif()

  message(STATUS "Created thread_system library target with legacy aliases (thread_base, thread_pool, typed_thread_pool, utilities, interfaces)")
endfunction()

##################################################
# Add examples and samples
##################################################
function(add_examples_and_samples)
  if(NOT DEFINED BUILD_SAMPLES OR BUILD_SAMPLES)
    if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/examples)
      add_subdirectory(examples)
      message(STATUS "Added examples subdirectory")
    elseif(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/samples)
      add_subdirectory(samples)
      message(STATUS "Added samples subdirectory")
    endif()
  endif()
endfunction()

##################################################
# Add tests
##################################################
function(add_tests_subdirectory)
  if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tests AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt)
    add_subdirectory(tests)
    message(STATUS "Added tests subdirectory (new structure)")
  elseif(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/unittest)
    add_subdirectory(unittest)
    message(STATUS "Added unittest subdirectory (legacy)")
  endif()
endfunction()

##################################################
# Add benchmarks (optional)
##################################################
function(add_benchmarks_subdirectory)
  option(THREAD_BUILD_BENCHMARKS "Build performance benchmarks" OFF)
  option(BUILD_BENCHMARKS "Build performance benchmarks (deprecated alias for THREAD_BUILD_BENCHMARKS)" OFF)

  if(THREAD_BUILD_BENCHMARKS OR BUILD_BENCHMARKS OR THREAD_BUILD_EXTERNAL_BENCHMARKS)
    if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tests/benchmarks)
      add_subdirectory(tests/benchmarks)
      message(STATUS "Added benchmarks subdirectory")
    elseif(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/benchmarks)
      add_subdirectory(benchmarks)
      message(STATUS "Added legacy benchmarks subdirectory")
    endif()
  endif()
endfunction()

##################################################
# Setup documentation (Doxygen)
##################################################
function(setup_documentation)
  option(BUILD_DOCUMENTATION "Build Doxygen documentation" ON)

  if(BUILD_DOCUMENTATION)
    find_package(Doxygen)
    if(DOXYGEN_FOUND)
      add_custom_target(docs
        COMMAND ${DOXYGEN_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/Doxyfile
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        COMMENT "Generating API documentation with Doxygen"
        VERBATIM
      )
      message(STATUS "Doxygen documentation target added")
    else()
      message(WARNING "Doxygen not found; 'docs' target will not be available")
    endif()
  endif()
endfunction()
