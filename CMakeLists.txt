cmake_minimum_required(VERSION 3.16)
project(fhe2 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(FHE2_COMMON_SOURCES
    src/cf.cpp
    src/movie_loader.cpp
)

add_executable(fhe2_app
    src/main.cpp
    ${FHE2_COMMON_SOURCES}
)

add_executable(fhe2_prepack
    src/prepack_main.cpp
    ${FHE2_COMMON_SOURCES}
)

find_package(SEAL 4.1 REQUIRED)

set(SEAL_CANDIDATE_TARGETS
    SEAL::seal
    SEAL::seal_shared
    SEAL::seal_static
)

set(SEAL_TARGET "")
foreach(candidate IN LISTS SEAL_CANDIDATE_TARGETS)
    if(TARGET ${candidate})
        set(SEAL_TARGET ${candidate})
        break()
    endif()
endforeach()

if(NOT SEAL_TARGET)
    string(JOIN ", " SEAL_TARGET_HINT ${SEAL_CANDIDATE_TARGETS})
    message(FATAL_ERROR "No supported Microsoft SEAL target found. Expected one of: ${SEAL_TARGET_HINT}")
endif()

target_link_libraries(fhe2_app PRIVATE ${SEAL_TARGET})
target_link_libraries(fhe2_prepack PRIVATE ${SEAL_TARGET})
