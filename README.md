# Microsoft SEAL 기반 영화 추천 시스템

이 프로젝트는 Microsoft SEAL의 CKKS를 사용해 `User / SP / PSP` 구조를 반영한 영화 추천 시스템을 구현합니다.

- 오프라인 단계: TMDB Kaggle 데이터셋에서 영화 벡터와 synthetic user 데이터를 생성
- prepack 단계: synthetic profile/rating 데이터를 SEAL packed plaintext cache로 변환
- 온라인 단계: 사용자가 평점을 입력하면 packed similarity, neighbor selection, encrypted aggregation을 거쳐 추천 결과를 출력

## 프로젝트 한눈에 보기

이 프로젝트는 "암호화된 상태에서 추천 계산을 최대한 유지하면서, 실제로 실행 가능한 영화 추천 시스템을 만드는 것"을 목표로 합니다.

핵심 아이디어는 두 가지입니다.

- 영화 자체를 벡터로 표현한다.
- 그 영화 벡터를 바탕으로 synthetic user를 만들고, 이 synthetic user 집합을 user-user collaborative filtering의 기준 데이터베이스처럼 사용한다.

즉 실제 사용자는 몇 편의 영화를 평가하기만 하면 되고, 시스템은 그 입력으로 active user profile을 만든 뒤 저장된 synthetic user들과의 유사도를 계산해 추천을 생성합니다.

## 왜 이런 구조를 쓰는가

이 프로젝트는 논문 기반 아이디어를 참고하지만, 구현은 Microsoft SEAL만 사용하는 방향으로 맞춰져 있습니다.

논문 쪽 핵심:

- `User / SP / PSP` 역할 분리
- 암호화된 상태의 유사도 계산
- 데이터 패킹을 통한 성능 개선

현재 구현 쪽 현실 제약:

- SEAL은 덧셈, 뺄셈, 곱셈 중심의 HE 연산에는 적합하지만, 논문에서 쓰는 비교 프로토콜을 그대로 재현하기는 어렵다.
- 실제 사용자 평점 데이터셋이 없으므로, 영화 벡터 기반으로 구조적인 synthetic user를 생성해 추천 흐름을 구성한다.

그래서 현재 시스템은 다음 절충안을 사용합니다.

- similarity와 candidate aggregation은 CKKS 기반 packed 연산으로 수행
- neighbor 선택은 `PSP`가 복호화 후 top-`L`을 고르는 방식으로 처리
- 추천 품질의 기반 데이터는 synthetic user profile/rating DB가 담당

## 전체 아키텍처

### 1) Offline

Python `pipeline/`이 담당합니다.

1. Kaggle에서 TMDB CSV 로드
2. 데이터 정제 및 EDA
3. `title + overview` 기반 영화 임베딩 생성
4. categorical/numeric feature 결합 후 PCA로 영화 벡터 축소
5. 영화 벡터를 기반으로 taste prototype과 synthetic user 생성
6. synthetic profile/rating CSV 저장
7. C++ prepack 실행 파일이 있으면 packed offline cache까지 생성

이 단계의 결과는 C++ 추천 앱이 직접 읽는 정적 자산입니다.

### 2) Prepack

C++ `fhe2_prepack`이 담당합니다.

- synthetic user profile을 packed plaintext block으로 변환
- 영화별 rating을 movie-major packed plaintext block으로 변환
- 결과를 `data/prepacked_offline_db.bin`에 저장

이 단계는 추천 요청 때 매번 다시 하지 않도록 분리되어 있습니다.

### 3) Online

C++ `fhe2_app`이 담당합니다.

1. 사용자가 본 영화와 평점 입력
2. 그 입력으로 active user profile 생성
3. packed synthetic user profile과의 encrypted similarity 계산
4. `PSP`가 복호화 후 top-`L` neighbor 선택
5. selection mask와 packed rating block으로 encrypted aggregation 수행
6. movie vector cosine으로 rerank
7. 최종 추천 출력

## 오프라인 산출물이 중요한 이유

이 프로젝트는 추천 품질과 응답 시간을 분리해서 다룹니다.

- `movie_vectors.csv`: 영화 자체의 의미 표현
- `synthetic_user_profiles.csv`: 유사도 계산용 synthetic user profile
- `synthetic_user_ratings.csv`: 추천 점수 집계용 sparse rating
- `prepacked_offline_db.bin`: 온라인 성능을 위한 packed cache

즉 `pipeline.preprocessing`은 단순 데이터 정제가 아니라, 온라인 추천 엔진이 바로 사용할 수 있는 추천용 자산을 만드는 단계입니다.

## 현재 추천 모델의 성격

현재 추천은 완전한 실사용 로그 기반 collaborative filtering이 아니라, 아래 두 요소를 결합한 형태입니다.

- synthetic user 기반 collaborative filtering score
- active user와 candidate movie 간의 vector cosine rerank

이 구조는 다음 장점이 있습니다.

- 실제 사용자 데이터 없이도 논문형 추천 흐름을 실험할 수 있음
- `User / SP / PSP` 구조를 코드에 반영할 수 있음
- 데이터 패킹이 성능에 실제 의미를 가지도록 만들 수 있음

반대로 다음 한계도 있습니다.

- synthetic user는 실제 사용자 행동 데이터가 아님
- neighbor selection은 완전한 암호문 내부 비교가 아니라 PSP 보조 방식
- 추천 품질 평가는 구조 검증 성격이 강하고, 실제 서비스 품질과는 구분해서 봐야 함

## 구성 요소

- `pipeline/`
  - Kaggle 데이터 로드
  - EDA
  - 전처리
  - `movie_vectors.csv`, `synthetic_user_profiles.csv`, `synthetic_user_ratings.csv` 생성
- `src/`
  - `fhe2_prepack`: packed offline cache 생성
  - `fhe2_app`: 추천 실행

## 요구사항

- Python 3.10+
- CMake 3.16+
- C++17 지원 컴파일러
- Microsoft SEAL 4.1 이상 (4.3에서 동작 확인)

## Python 의존성 설치

```bash
pip install -r pipeline/requirements.txt
```

가상환경을 쓰는 경우 해당 환경의 `pip`를 사용하면 됩니다.

## 환경변수

리포지토리 루트의 `.env`를 자동으로 읽습니다.

지원하는 Hugging Face 토큰 키:

- `HF_TOKEN=...`
- `HUGGINGFACEHUB_API_TOKEN=...`

Kaggle 인증은 사용하는 로더 방식에 맞게 별도로 준비되어 있어야 합니다.

## C++ 빌드

SEAL 설치 경로를 알고 있다면 아래처럼 설정합니다.

```bash
cmake -S . -B build -DCMAKE_PREFIX_PATH=<SEAL_INSTALL_PREFIX>
cmake --build build --config Release
```

예시 `SEAL_INSTALL_PREFIX`:

- macOS Homebrew: `/opt/homebrew`
- macOS Intel/Homebrew: `/usr/local`
- Windows vcpkg: `C:/local/vcpkg/installed/x64-windows`

빌드 결과 실행 파일:

- `build/fhe2_app`
- `build/fhe2_prepack`
- `build/fhe2_bench`

Windows에서는 보통 `build/Release/` 아래에 생성됩니다.

## 권장 실행 순서

처음 세팅하는 사람 기준으로는 아래 순서가 가장 이해하기 쉽습니다.

### 1) 오프라인 데이터 생성

```bash
python -m pipeline.preprocessing
```

이 단계는 아래 파일들을 생성합니다.

- `data/movie_vectors.csv`
- `data/synthetic_user_profiles.csv`
- `data/synthetic_user_ratings.csv`
- `data/synthetic_user_summary.json`

`build/fhe2_prepack` 실행 파일이 이미 존재하면, 마지막 단계에서
`data/prepacked_offline_db.bin`도 자동으로 생성합니다.

### 2) prepack만 별도로 다시 만들기

오프라인 CSV는 그대로 두고 packed cache만 다시 만들고 싶을 때 사용합니다.

macOS/Linux:

```bash
./build/fhe2_prepack
```

강제로 다시 생성:

```bash
./build/fhe2_prepack --force
```

Windows:

```powershell
.\build\Release\fhe2_prepack.exe
```

### 3) 추천 실행

macOS/Linux:

```bash
./build/fhe2_app
```

Windows:

```powershell
.\build\Release\fhe2_app.exe
```

앱은 시작 시 아래 오프라인 자산을 읽습니다.

- `data/movie_vectors.csv`
- `data/synthetic_user_profiles.csv`
- `data/synthetic_user_ratings.csv`
- `data/prepacked_offline_db.bin`

`data/prepacked_offline_db.bin`이 없거나 오래된 경우, 앱은 warmup 단계에서 자동으로 다시 생성합니다.
다만 시작 시간을 줄이려면 `python -m pipeline.preprocessing` 또는 `./build/fhe2_prepack`으로 미리 만들어 두는 편이 낫습니다.

## 처음 실행할 때와 이후 실행이 다른 이유

추천 시스템 체감 속도는 두 구간으로 나뉩니다.

- prepack/warmup 시간
- 실제 추천 연산 시간

`prepacked_offline_db.bin`이 이미 준비되어 있으면, 사용자가 평점을 입력한 뒤 기다리는 시간은 훨씬 짧아집니다.
반대로 packed cache가 없거나 stale이면, 앱 시작 시 warmup 단계에서 다시 생성해야 하므로 첫 실행이 더 오래 걸릴 수 있습니다.

즉 성능을 볼 때는 아래 둘을 구분해서 보는 것이 맞습니다.

- 오프라인 준비 시간
- 온라인 추천 latency

## 현재 온라인 흐름

1. 사용자 평점 입력
2. 입력 평점으로 active user profile 생성
3. packed synthetic user profile과 similarity 계산
4. PSP가 top-`L` neighbor 선택
5. selection mask와 packed rating block으로 후보 영화 점수 집계
6. movie vector cosine으로 rerank
7. 최종 추천 출력

현재 기본 튜닝값:

- synthetic users: `512`
- movie vector dim: `32`
- selected neighbors: `32`
- encrypted candidate limit: `300`

## 예시 실행 결과

마크다운만으로 완전히 동일한 터미널 UI를 재현하긴 어렵지만, 아래처럼 입력과 출력 예시를 코드 블록으로 넣으면 README에서도 충분히 비슷한 느낌을 줄 수 있습니다.

입력 예시:

- 평가한 영화: `The Shawshank Redemption`
- 부여한 평점: `10`
- 조건: `data/prepacked_offline_db.bin`이 이미 준비된 상태

요약하면:

> Input
> `The Shawshank Redemption -> 10`
>
> Output
> `The Color Purple`, `Emancipation`, `American Beauty` 등이 상위 추천으로 반환되고,
> online latency는 대략 `2초대`로 측정됩니다.

예시 로그:

```text
[Load] 오프라인 산출물을 읽는 중입니다.
[Done] movie vectors: 9771
[Done] synthetic users: 512
[Done] vector dim: 32

[Load] prepacked offline DB를 메모리에 올리는 중입니다.
[Done] packed runtime warmup: 2.04771s

[User] 시청한 영화 평점을 입력합니다.
평가할 영화 제목 입력 (종료:q): The Shawshank Redemption
평점(0~10): 10
입력 완료: The Shawshank Redemption -> 10

[Online] synthetic user 기반 추천을 시작합니다.
[Info] active profile dim: 32
[Info] synthetic users: 512 | selected neighbors: 32
[Info] users per packed batch: 512
[Info] packed DB cache: preloaded
[Info] encrypted candidates: 300
[Info] tuning: top_l=32, candidate_limit=300, cf_weight=0.75, rerank_weight=0.25

[Recommendation] 상위 추천 결과
1. The Color Purple | final=0.714939 | cf=0.667211 | rerank=0.858122
2. Emancipation | final=0.64677 | cf=0.575168 | rerank=0.861575
3. American Beauty | final=0.599616 | cf=0.521509 | rerank=0.833935

[Timing] similarity: 0.0825726s
[Timing] selection: 0.00249512s
[Timing] aggregation: 2.21271s
[Timing] total online latency: 2.29878s
```

같은 입력에 대해서는 매 실행 같은 결과가 나옵니다.
CKKS는 근사 연산이라 scale이 충분하지 않으면 결과가 노이즈에 흔들리는데,
이 프로젝트는 그 값을 `2^40`으로 잡아 평문으로 계산한 정답과 일치하는 순위를 냅니다.
(관련 이슈: [trouble_shooting.md](./docs/trouble_shooting.md) 6번)

## 이 README를 읽은 뒤 바로 해보는 최소 경로

1. Python 의존성 설치
2. C++ 빌드
3. `python -m pipeline.preprocessing`
4. `./build/fhe2_app`

즉 최소 실행 경로는 아래 네 줄입니다.

```bash
pip install -r pipeline/requirements.txt
cmake -S . -B build -DCMAKE_PREFIX_PATH=<SEAL_INSTALL_PREFIX>
cmake --build build --config Release
python -m pipeline.preprocessing
./build/fhe2_app
```

## 프로젝트 구조

- `src/main.cpp`: 추천 앱 진입점
- `src/prepack_main.cpp`: prepack 전용 실행 파일 진입점
- `src/bench_main.cpp`: packed / unpacked 비교 측정 및 정확도 검증
- `src/cf.cpp`: CKKS 기반 similarity, selection mask aggregation, runtime warmup
- `src/movie_loader.cpp`: 오프라인 CSV 로더
- `pipeline/preprocessing.py`: 오프라인 전처리 CLI
- `pipeline/eda.py`: EDA CLI

## 데이터 패킹은 실제로 얼마나 이득인가

`fhe2_bench`는 같은 데이터와 같은 CKKS 파라미터 위에서 두 가지 레이아웃을 나란히 돌립니다.

- `unpacked`: synthetic user 1명당 암호문 1개 (패킹 적용 이전 방식)
- `packed`: 차원 1개당 암호문 1개, 사용자를 슬롯 축으로 배치 (현재 방식)

```bash
./build/fhe2_bench
```

측정 결과(영화 9,771편 · synthetic user 512명 · 후보 300편 기준):

| 단계 | unpacked | packed | 개선 |
| ------ | ------ | ------ | ------ |
| similarity | 0.33초 (동형곱 512회) | 0.07초 (동형곱 32회) | 4.5배 |
| aggregation | 85.6초 (동형곱 153,600회) | 1.95초 (동형곱 300회 + 회전 2,700회) | 43.9배 |
| **온라인 합계** | **86.0초** | **2.0초** | **42.5배** |

두 방식 모두 평문으로 계산한 정답과 같은 TOP-20 순위를 냅니다. 즉 같은 답을 더 빨리 냅니다.

`--scale=30`을 주면 rescale 이후 남는 scale이 부족해 추천 순위가 실행마다 흔들리는 상태를 재현할 수 있습니다.

## 문제 해결

트러블슈팅은 [trouble_shooting.md](./docs/trouble_shooting.md)에서 확인할 수 있습니다.

## 관련 링크

[![Microsoft SEAL Repo Card](https://gh-card.dev/repos/microsoft/SEAL.svg)](https://github.com/microsoft/SEAL)

[![Reference Paper Badge](https://img.shields.io/badge/Reference%20Paper-Generating%20Private%20Recommendations%20Efficiently%20Using%20Homomorphic%20Encryption%20and%20Data%20Packing-0A66C2?style=for-the-badge)](https://doi.org/10.1109/TIFS.2012.2190726)
