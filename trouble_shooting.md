# Troubleshooting

이 문서는 프로젝트 개발 중 발생한 대표 이슈를 원인-과정-결과 순서로 정리합니다.

## 1) CMake 링크 오류: `SEAL::seal` 타겟을 찾지 못함

### 원인

- Homebrew로 설치된 SEAL 4.1.2가 `SEAL::seal` 대신 `SEAL::seal_shared` 타겟을 export함.
- `CMakeLists.txt`가 `SEAL::seal`만 고정 링크하고 있었음.

### 과정

1. `cmake -S . -B build -DCMAKE_PREFIX_PATH=/opt/homebrew` 실행 로그에서  
   `Targets available: SEAL::seal_shared` 확인.
2. `CMakeLists.txt`에서 사용 가능한 타겟을 순차 탐색하도록 수정:
   - `SEAL::seal`
   - `SEAL::seal_shared`
   - `SEAL::seal_static`
3. 발견된 타겟을 `SEAL_TARGET`으로 지정 후 링크.

### 결과

- CMake configure/generate가 정상 완료됨.
- Homebrew 환경에서도 프로젝트가 정상 링크됨.

## 2) 수동 g++ 컴파일 오류: `fatal error: 'seal/seal.h' file not found`

### 원인

- `g++ -std=c++17 *.cpp -o main`처럼 기본 옵션만 사용하면  
  Homebrew SEAL include 경로를 찾지 못함.
- SEAL 헤더는 `/opt/homebrew/include/SEAL-4.1/seal/seal.h`에 위치.

### 과정

1. SEAL 헤더 위치 확인:
   - `/opt/homebrew/include/SEAL-4.1/seal/seal.h`
2. 수동 컴파일 명령에 include/lib 경로 추가:
   - `-I/opt/homebrew/include/SEAL-4.1`
   - `-L/opt/homebrew/lib -lseal`

### 결과

- `seal/seal.h` include 오류가 해결됨.

## 3) 수동 g++ 컴파일 추가 오류: `fatal error: 'gsl/span' file not found`

### 원인

- SEAL 내부에서 GSL 헤더를 사용함.
- `/opt/homebrew/include`가 include 경로에 없어서 `gsl/span` 탐색 실패.

### 과정

1. 컴파일 옵션에 기본 Homebrew include 경로 추가:
   - `-I/opt/homebrew/include`
2. 최종 수동 빌드 명령 검증:
   - `g++ -std=c++17 *.cpp -I/opt/homebrew/include -I/opt/homebrew/include/SEAL-4.1 -L/opt/homebrew/lib -Wl,-rpath,/opt/homebrew/lib -lseal -o main`

### 결과

- `gsl/span` 오류가 해결되고 수동 빌드 성공.

## 4) 런타임 데이터 파일 로딩 실패: 오프라인 산출물 CSV를 찾지 못함

### 원인

- `src/main.cpp`가 아래 오프라인 산출물을 읽도록 변경됨.
  - `data/movie_vectors.csv`
  - `data/synthetic_user_profiles.csv`
  - `data/synthetic_user_ratings.csv`
- `python -m pipeline.preprocessing`를 먼저 실행하지 않았거나, 실행 위치(current working directory)에 따라 파일을 찾지 못할 수 있음.

### 과정

1. 오프라인 파이프라인 실행:
   - `python -m pipeline.preprocessing`
2. 루트의 `data/` 폴더 아래에 다음 파일이 생성되었는지 확인:
   - `data/movie_vectors.csv`
   - `data/synthetic_user_profiles.csv`
   - `data/synthetic_user_ratings.csv`
3. 프로젝트 루트에서 실행:
   - `./build/fhe2_app`

### 결과

- 오프라인 산출물 로딩이 정상 동작함.

## 5) 컴파일 경고: `unqualified call to 'std::move'`

### 원인

- `movie_loader.cpp`에서 `move(m)`를 네임스페이스 없이 호출.

### 과정

1. `movies.emplace_back(move(m));`를
2. `movies.emplace_back(std::move(m));`로 수정.

### 결과

- `-Wunqualified-std-cast-call` 경고가 제거됨.
