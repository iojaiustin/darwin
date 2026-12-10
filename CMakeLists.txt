cmake_minimum_required(VERSION 3.16)
project(Darwin LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

option(DARWIN_STATIC_LIBS "Link libstdc++ and libgcc statically into the fuzzer" ON)

find_package(Threads REQUIRED)

# ── Fuzzer (Linux) ────────────────────────────────────────────────────────────
add_executable(fuzzer_portable
    src/fuzzer_lin.cpp
    src/mutate.cpp
    src/seed_gen.cpp
    src/seed_scanner.cpp
)
target_include_directories(fuzzer_portable PRIVATE include)
target_compile_options(fuzzer_portable PRIVATE -Wall -Wextra)
target_link_libraries(fuzzer_portable PRIVATE Threads::Threads)
if(DARWIN_STATIC_LIBS)
    target_link_options(fuzzer_portable PRIVATE -static-libstdc++ -static-libgcc)
endif()

# ── Test targets ──────────────────────────────────────────────────────────────
add_executable(target_easy target/target_easy.cpp)
target_include_directories(target_easy PRIVATE include)

add_executable(target_hard target/target_hard.cpp src/darwin_forkserver.cpp)
target_include_directories(target_hard PRIVATE include)

add_executable(gen_seed target/gen_seed.cpp)
target_include_directories(gen_seed PRIVATE include)

# ── Convenience target: everything ────────────────────────────────────────────
add_custom_target(all_targets DEPENDS fuzzer_portable target_easy target_hard gen_seed)
