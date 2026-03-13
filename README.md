# Microsoft SEAL 기반 영화 추천 시스템

Microsoft SEAL을 사용해 `User / SP / PSP` 구조를 반영한 synthetic user 기반 영화 추천을 수행하는 C++ 프로젝트입니다. 오프라인 단계에서 영화 벡터와 synthetic user 데이터를 생성하고, 온라인 단계에서 CKKS 패킹을 이용해 유사도 계산과 선택된 이웃의 평점 집계를 수행합니다.

## 개발환경 설정 (일반 양식)

### 1) 필수 요구사항

- CMake 3.16 이상
- C++17 지원 컴파일러
- Microsoft SEAL 4.1.x

### 2) 의존성 설치 양식

아래 명령은 패키지 매니저에 맞게 치환해서 사용합니다.

```bash
<package-manager> install cmake
<package-manager> install seal
```

예시:
- macOS(Homebrew): `brew install cmake seal`
- Ubuntu/Debian(직접 빌드/패키지 혼합): `apt` 또는 소스 빌드 사용
- Windows(vcpkg): `vcpkg install seal`

### 3) 경로 변수 양식

- `CMAKE_PREFIX_PATH=<SEAL_INSTALL_PREFIX>`

`SEAL_INSTALL_PREFIX` 예시:

```text
/opt/homebrew
/usr/local
C:/local/vcpkg/installed/x64-windows
```

### 4) 설치 확인 양식

```bash
cmake --version
c++ --version
```

## 설정 파일 양식

### `CMakeLists.txt` 양식

```cmake
cmake_minimum_required(VERSION 3.16)
project(fhe2 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(fhe2_app
    src/main.cpp
    src/cf.cpp
    src/movie_loader.cpp
)

find_package(SEAL 4.1 REQUIRED)

if(TARGET SEAL::seal)
    set(SEAL_TARGET SEAL::seal)
elseif(TARGET SEAL::seal_shared)
    set(SEAL_TARGET SEAL::seal_shared)
elseif(TARGET SEAL::seal_static)
    set(SEAL_TARGET SEAL::seal_static)
else()
    message(FATAL_ERROR "No supported Microsoft SEAL target found.")
endif()

target_link_libraries(fhe2_app PRIVATE ${SEAL_TARGET})
```

### `.vscode/launch.json` 양식 (선택)

```json
{
  "version": "0.2.0",
  "configurations": [
    {
      "name": "Run fhe2_app",
      "type": "cppdbg",
      "request": "launch",
      "program": "${workspaceFolder}/build/fhe2_app",
      "args": [],
      "cwd": "${workspaceFolder}",
      "stopAtEntry": false,
      "externalConsole": false,
      "MIMode": "lldb"
    }
  ]
}
```

## 빌드 및 실행

프로젝트 루트에서 실행합니다.

### 1) Configure

```bash
cmake -S . -B build -DCMAKE_PREFIX_PATH=<SEAL_INSTALL_PREFIX>
```

### 2) Build

```bash
cmake --build build --config Release
```

### 3) Offline Prepack

오프라인 산출물을 SEAL plaintext packed cache로 변환합니다. 이 단계는 추천 요청 직전에 실행하지 않고, 사전 작업으로 한 번 수행하는 것이 기준입니다.

macOS/Linux:
```bash
./build/fhe2_prepack
```

Windows:
```powershell
.\build\Release\fhe2_prepack.exe
```

강제로 다시 만들고 싶으면 `--force`를 사용합니다.

macOS/Linux:
```bash
./build/fhe2_prepack --force
```

### 4) Run

권장 흐름은 오프라인 데이터 생성 후 prepack 생성입니다.

```bash
python -m pipeline.preprocessing
./build/fhe2_prepack
```

`python -m pipeline.preprocessing`는 `build/fhe2_prepack` 실행 파일이 이미 존재하면 마지막 단계에서 `data/prepacked_offline_db.bin`도 자동으로 다시 생성합니다. 위 명령은 수동으로 prepack만 다시 만들고 싶을 때 유지하면 됩니다.

실행 파일은 아래 파일들을 읽습니다.

- `data/movie_vectors.csv`
- `data/synthetic_user_profiles.csv`
- `data/synthetic_user_ratings.csv`
- `data/prepacked_offline_db.bin` (오프라인 prepack 결과)

`data/prepacked_offline_db.bin`이 없거나 오래된 경우, 앱은 시작 시 자동으로 다시 만듭니다. 다만 첫 실행 시간을 줄이려면 권장대로 `./build/fhe2_prepack`을 먼저 실행하는 편이 낫습니다.

macOS/Linux:
```bash
./build/fhe2_app
```

Windows:
```powershell
.\build\Release\fhe2_app.exe
```

## 직접 g++로 빌드할 때 양식 (선택)

```bash
g++ -std=c++17 *.cpp \
  -I<SEAL_INCLUDE_DIR> \
  -I<GSL_INCLUDE_DIR> \
  -L<SEAL_LIB_DIR> -Wl,-rpath,<SEAL_LIB_DIR> -lseal \
  -o main
./main
```

## 문제 해결

트러블슈팅은 [trouble_shooting.md](trouble_shooting.md)에서 확인할 수 있습니다.

## 관련 링크

[![Microsoft SEAL Repo Card](https://gh-card.dev/repos/microsoft/SEAL.svg)](https://github.com/microsoft/SEAL)
