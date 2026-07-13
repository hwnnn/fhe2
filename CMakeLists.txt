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

# packed / unpacked 레이아웃을 같은 조건에서 비교 측정하는 벤치마크
add_executable(fhe2_bench
    src/bench_main.cpp
    src/movie_loader.cpp
)

# SEAL의 config는 마이너 버전이 다르면 요청을 거부한다.
# 버전을 고정하면 4.3 등 상위 마이너가 설치된 환경에서 configure가 실패하므로,
# 설치된 버전을 받아들이고 최소 버전만 직접 검사한다.
find_package(SEAL REQUIRED)

if(DEFINED SEAL_VERSION AND SEAL_VERSION VERSION_LESS 4.1)
    message(FATAL_ERROR "Microsoft SEAL 4.1 or newer is required, but found ${SEAL_VERSION}.")
endif()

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
target_link_libraries(fhe2_bench PRIVATE ${SEAL_TARGET})
