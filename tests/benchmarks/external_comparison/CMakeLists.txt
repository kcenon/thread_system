##################################################
# External Comparison Benchmarks CMakeLists.txt
#
# Opt-in (-DTHREAD_BUILD_EXTERNAL_BENCHMARKS=ON, default OFF)
# Compares thread_system against oneTBB, Taskflow, BS::thread_pool,
# and moodycamel::ConcurrentQueue on the same machine.
##################################################

include(FetchContent)

set(_TS_SAVED_CXX_STANDARD ${CMAKE_CXX_STANDARD})
set(_TS_SAVED_CXX_STANDARD_REQUIRED ${CMAKE_CXX_STANDARD_REQUIRED})
set(_TS_SAVED_CXX_EXTENSIONS ${CMAKE_CXX_EXTENSIONS})
set(_TS_SAVED_BUILD_TESTING ${BUILD_TESTING})
set(_TS_SAVED_VERBOSE_MAKEFILE ${CMAKE_VERBOSE_MAKEFILE})

set(BUILD_TESTING OFF CACHE BOOL "" FORCE)

# 1. oneTBB (v2022.0.0)
find_package(TBB CONFIG QUIET)
if(NOT TBB_FOUND)
    message(STATUS "[external_comparison] TBB not found via find_package; fetching oneTBB v2022.0.0...")
    set(TBB_TEST OFF CACHE BOOL "" FORCE)
    set(TBB_STRICT OFF CACHE BOOL "" FORCE)
    set(TBB_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(TBB_INSTALL OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(
        oneTBB
        GIT_REPOSITORY https://github.com/oneapi-src/oneTBB.git
        GIT_TAG v2022.0.0
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(oneTBB)
else()
    message(STATUS "[external_comparison] Found system oneTBB: ${TBB_VERSION}")
endif()

# 2. Taskflow (v3.9.0, header-only)
find_package(Taskflow CONFIG QUIET)
if(NOT TARGET Taskflow::Taskflow AND NOT TARGET Taskflow)
    message(STATUS "[external_comparison] Taskflow not found via find_package; fetching Taskflow v3.9.0...")
    set(TF_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(TF_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(TF_BUILD_BENCHMARKS OFF CACHE BOOL "" FORCE)
    set(TF_BUILD_CUDA OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(
        Taskflow
        GIT_REPOSITORY https://github.com/taskflow/taskflow.git
        GIT_TAG v3.9.0
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(Taskflow)
else()
    message(STATUS "[external_comparison] Found system Taskflow")
endif()
if(TARGET Taskflow::Taskflow)
    set(_TASKFLOW_TARGET Taskflow::Taskflow)
else()
    set(_TASKFLOW_TARGET Taskflow)
endif()

# 3. BS::thread_pool (v5.0.0, header-only)
message(STATUS "[external_comparison] Fetching BS::thread_pool v5.0.0...")
FetchContent_Declare(
    bs_thread_pool
    GIT_REPOSITORY https://github.com/bshoshany/thread-pool.git
    GIT_TAG v5.0.0
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(bs_thread_pool)
if(NOT TARGET bs_thread_pool_headers)
    add_library(bs_thread_pool_headers INTERFACE)
    target_include_directories(bs_thread_pool_headers INTERFACE
        "${bs_thread_pool_SOURCE_DIR}/include"
    )
endif()

# 4. moodycamel::ConcurrentQueue (v1.0.4, header-only)
find_package(concurrentqueue CONFIG QUIET)
if(NOT TARGET concurrentqueue::concurrentqueue AND NOT TARGET concurrentqueue)
    message(STATUS "[external_comparison] Fetching moodycamel::ConcurrentQueue v1.0.4...")
    FetchContent_Declare(
        moodycamel_concurrentqueue
        GIT_REPOSITORY https://github.com/cameron314/concurrentqueue.git
        GIT_TAG v1.0.4
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(moodycamel_concurrentqueue)
endif()
if(TARGET concurrentqueue::concurrentqueue)
    set(_MOODYCAMEL_TARGET concurrentqueue::concurrentqueue)
elseif(TARGET concurrentqueue)
    set(_MOODYCAMEL_TARGET concurrentqueue)
else()
    add_library(moodycamel_headers INTERFACE)
    target_include_directories(moodycamel_headers INTERFACE
        "${moodycamel_concurrentqueue_SOURCE_DIR}"
    )
    set(_MOODYCAMEL_TARGET moodycamel_headers)
endif()

# Restore project C++20 and testing defaults
set(CMAKE_CXX_STANDARD ${_TS_SAVED_CXX_STANDARD})
set(CMAKE_CXX_STANDARD_REQUIRED ${_TS_SAVED_CXX_STANDARD_REQUIRED})
set(CMAKE_CXX_EXTENSIONS ${_TS_SAVED_CXX_EXTENSIONS})
set(BUILD_TESTING ${_TS_SAVED_BUILD_TESTING} CACHE BOOL "" FORCE)
set(CMAKE_VERBOSE_MAKEFILE ${_TS_SAVED_VERBOSE_MAKEFILE})

set(_TS_EXT_COMPILER "${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}")
set(_TS_EXT_FLAGS "${CMAKE_BUILD_TYPE} ${CMAKE_CXX_FLAGS}")
if(CMAKE_BUILD_TYPE STREQUAL "Release")
    string(APPEND _TS_EXT_FLAGS " ${CMAKE_CXX_FLAGS_RELEASE}")
elseif(CMAKE_BUILD_TYPE STREQUAL "RelWithDebInfo")
    string(APPEND _TS_EXT_FLAGS " ${CMAKE_CXX_FLAGS_RELWITHDEBINFO}")
endif()
string(STRIP "${_TS_EXT_FLAGS}" _TS_EXT_FLAGS)

# Pool comparison benchmark
add_executable(pool_comparison_benchmark pool_comparison_benchmark.cpp)
target_link_libraries(pool_comparison_benchmark PRIVATE
    thread_system
    TBB::tbb
    ${_TASKFLOW_TARGET}
    bs_thread_pool_headers
)
target_compile_features(pool_comparison_benchmark PRIVATE cxx_std_20)
target_compile_definitions(pool_comparison_benchmark PRIVATE
    THREAD_EXT_COMPILER_STR="${_TS_EXT_COMPILER}"
    THREAD_EXT_FLAGS_STR="${_TS_EXT_FLAGS}"
)
set_target_properties(pool_comparison_benchmark PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    BUILD_RPATH "${CMAKE_BINARY_DIR}/lib;${CMAKE_BINARY_DIR}/bin"
)

# Queue comparison benchmark
add_executable(queue_comparison_benchmark queue_comparison_benchmark.cpp)
target_link_libraries(queue_comparison_benchmark PRIVATE
    thread_system
    ${_MOODYCAMEL_TARGET}
)
target_compile_features(queue_comparison_benchmark PRIVATE cxx_std_20)
target_compile_definitions(queue_comparison_benchmark PRIVATE
    THREAD_EXT_COMPILER_STR="${_TS_EXT_COMPILER}"
    THREAD_EXT_FLAGS_STR="${_TS_EXT_FLAGS}"
)
set_target_properties(queue_comparison_benchmark PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    BUILD_RPATH "${CMAKE_BINARY_DIR}/lib;${CMAKE_BINARY_DIR}/bin"
)

add_custom_target(external_comparison_benchmarks
    DEPENDS pool_comparison_benchmark queue_comparison_benchmark
    COMMENT "Building external comparison benchmarks..."
)
