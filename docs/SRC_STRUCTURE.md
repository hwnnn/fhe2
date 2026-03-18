# C++ 소스 코드 구조 분석

## 개요

본 문서는 `src/` 폴더의 C++ 프로그램 구조를 설명합니다. 이 폴더는 Microsoft SEAL 라이브러리를 사용하여 **암호화된 협력 필터링 기반 영화 추천 시스템**을 구현합니다.

---

## 파일 구조 및 역할

### 헤더 파일 (Interface)

#### [cf.hpp](src/cf.hpp)
**목적**: 협력 필터링 기반 추천 시스템의 공개 인터페이스 정의

**주요 컨셉**:
- `PrepackStatus`: Prepacked database의 상태 (Built/UpToDate)
- 공개 함수 3개

| 함수 | 설명 |
|------|------|
| `build_prepacked_database()` | Offline dataset을 기반으로 prepacked database를 구축 |
| `warmup_recommendation_runtime()` | 추천 시스템 runtime을 메모리에 로드 및 초기화 |
| `run_recommendation()` | 사용자 입력을 받아 암호화된 상태에서 추천 수행 |

---

#### [movie_loader.hpp](src/movie_loader.hpp)
**목적**: 영화 데이터, Synthetic user, 평점 정보를 관리

**주요 구조체**:

```cpp
// 개별 영화 정보
struct Movie {
    std::string id, title, original_language, overview, release_date;
    double popularity, vote_average;
    double user_rating;                    // 사용자가 부여한 평점
    double cf_score, rerank_score;         // 추천 점수
    std::vector<double> v_dense;           // 32차원 벡터
};

// Synthetic user 프로필
struct SyntheticUserProfile {
    std::string user_id;
    std::size_t dominant_prototype;        // 가장 영향력 있는 prototype
    std::size_t num_ratings;               // 평가한 영화 수
    std::vector<double> profile_vector;    // 32차원 사용자 프로필 벡터
};

// 전체 오프라인 데이터셋
struct OfflineDataset {
    std::vector<Movie> movies;                                    // 영화 목록
    std::vector<SyntheticUserProfile> synthetic_users;           // Synthetic user 목록
    std::vector<std::vector<double>> user_movie_ratings;         // (user, movie) → rating 행렬
    std::unordered_map<std::string, std::size_t> movie_id_to_index;
};
```

| 함수 | 설명 |
|------|------|
| `load_offline_dataset()` | CSV 3개 파일을 로드하여 OfflineDataset 구성 |
| `update_user_rating()` | 사용자가 입력한 평점을 Movie 객체에 반영 |
| `print_rated_movies()` | 사용자가 평가한 영화 목록을 출력 |

---

### 구현 파일 (Implementation)

#### [cf.cpp](src/cf.cpp) - 핵심 알고리즘 구현
**크기**: ~1000+ 라인  
**목적**: Microsoft SEAL를 사용한 암호화된 협력 필터링 계산

**주요 내부 구조**:

1. **Packed Database 관리**
   - `struct PackedUserBatch`: Synthetic user 배치 (SEAL packed plaintext 형식)
   - `struct PackedOfflineDatabase`: 여러 batch의 user profile과 movie rating 저장

2. **Runtime 구조**
   - `struct RecommendationRuntime`: SEAL context, 암호화 키, packed database를 관리
   - `unique_ptr<RecommendationRuntime> g_runtime`: 전역 runtime 객체

3. **주요 알고리즘 함수**

| 함수 | 설명 |
|------|------|
| `write_u64()`, `read_u64()` | 바이너리 스트림 I/O 헬퍼 |
| `save_packed_offline_database()` | Prepacked DB를 파일(`prepacked_offline_db.bin`)로 저장 |
| `packed_database_cache_is_current()` | 캐시 파일의 최신 여부 확인 (file timestamp 기반) |
| `create_ckks_context()` | CKKS 동형암호 context 생성 (poly_degree=8192, coeff_modulus=[60,40,40,60]) |
| `load_packed_offline_database()` | 바이너리 캐시에서 packed DB 로드 |
| `vector_norm()` | L2 norm 계산 |
| `normalize_vector()` | L2 norm으로 정규화 |
| `cosine_similarity()` | 두 벡터 간 코사인 유사도 |
| `next_power_of_two()` | 2의 거듭제곱 올림 |
| `find_rated_movie_indices()` | 사용자가 평가한 영화의 인덱스 찾기 |
| `build_active_user_profile()` | 사용자 평점 기반 활성 사용자 프로필 벡터 생성 |
| `build_prepacked_database()` | 주 public function - prepacked database 구축 |
| `warmup_recommendation_runtime()` | 주 public function - runtime 초기화 |
| `run_recommendation()` | 주 public function - 암호화 추천 수행 |

**내부 클래스**:
- `UserClient`: 공개키로 사용자 프로필을 암호화
- `SymmetricEvaluator`: 암호화된 유사도 계산 수행
- `NeighborSelector`: 상위 이웃 선택 로직
- `RecommendationAggregator`: 등급 집계 및 재순위 매김

---

#### [movie_loader.cpp](src/movie_loader.cpp) - CSV 데이터 파싱

**목적**: 3개 CSV 파일에서 영화, 사용자, 평점 데이터를 파싱

| 함수 | 설명 |
|------|------|
| `parse_quoted_csv_line()` | 따옴표를 고려한 CSV 라인 파싱 |
| `strip_quotes()` | 문자열의 앞/뒤 따옴표 제거 |
| `parse_header()` | CSV 헤더 라인 파싱 |
| `build_column_index()` | 컬럼명 → 인덱스 맵 생성 |
| `is_numbered_vector_column()` | "v0", "v1", ... 형식의 벡터 컬럼 검증 |
| `find_vector_columns()` | 벡터 컬럼의 인덱스 목록 반환 |
| `parse_double_or_default()` | 문자열을 double로 파싱 (오류 시 기본값) |
| `parse_size_or_default()` | 문자열을 size_t로 파싱 (오류 시 기본값) |
| `load_movie_vectors_csv()` | `movie_vectors.csv` 로드 → Movie 벡터 반환 |
| `load_synthetic_profiles_csv()` | `synthetic_user_profiles.csv` 로드 → SyntheticUserProfile 벡터 반환 |
| `load_offline_dataset()` | 3개 파일을 통합 로드하여 OfflineDataset 구성 |

---

### 진입점 파일

#### [main.cpp](src/main.cpp)
**목적**: 온라인 추천 애플리케이션의 진입점

**실행 흐름**:
```
1. resolve_existing_path() → CSV 파일 경로 확인
2. load_offline_dataset()  → 데이터 로드
3. warmup_recommendation_runtime() → Runtime 초기화 (prepacked DB 로드)
4. run_recommendation()    → 사용자 인터랙션 모드
```

**출력 예**:
```
[Load] 오프라인 산출물을 읽는 중입니다.
[Done] movie vectors: 4903
[Done] synthetic users: 512
[Done] vector dim: 32
[Load] prepacked offline DB를 메모리에 올리는 중입니다.
...
```

---

#### [prepack_main.cpp](src/prepack_main.cpp)
**목적**: Offline dataset으로부터 prepacked database를 구축하는 전용 실행 파일

**실행 인자**:
- `--force`: 캐시를 무시하고 강제로 재구축

**실행 흐름**:
```
1. 커맨드라인 인자 파싱 (--force 옵션)
2. resolve_existing_path() → CSV 파일 경로 확인
3. load_offline_dataset()  → 데이터 로드
4. build_prepacked_database(force_rebuild) → Database 구축 및 캐시 저장
```

---

#### [example.cpp](src/example.cpp)
**목적**: Microsoft SEAL 라이브러리의 기본 사용 예제 (현재 주석 처리)

**내용**: BFV 동형암호 기법의 다음 과정을 시연
- Encryption parameters 설정
- Key generation (public/secret key)
- Plaintext encoding
- Encryption/Decryption
- Ciphertext arithmetic (addition, multiplication)
- Batch encoding/decoding

---

### 유틸리티 헤더

#### [csv.h](src/csv.h)
**출처**: Ben Strasser (BSD-3 License)  
**목적**: CSV 파싱 유틸리티 (현재 미사용)

---

## 데이터 흐름

### 오프라인 단계 (Python Pipeline)
```
Raw CSV (Kaggle)
     ↓
[preprocessing.py 파이프라인]
     ├─ cleaning.py: 결측치, 중복 제거
     ├─ features.py: One-hot + SBERT + MinMaxScaler
     ├─ reduction.py: PCA 차원 축소
     ├─ synthetic.py: Taste prototype + Synthetic user
     └─ writer.py: CSV 저장
     ↓
data/movie_vectors.csv
data/synthetic_user_profiles.csv
data/synthetic_user_ratings.csv
```

### Prepack 단계 (C++)
```
data/*.csv
     ↓
[prepack_main: load_offline_dataset()]
     ↓
OfflineDataset (메모리)
     ↓
[cf.cpp: build_prepacked_database()]
     ├─ SEAL context 생성
     ├─ Plaintext로 user profile, movie rating 인코딩
     ├─ Packed plaintext 형식으로 배치
     └─ 바이너리 캐시 저장
     ↓
data/prepacked_offline_db.bin
```

### 온라인 단계 (C++)
```
사용자 입력 (영화 평점)
     ↓
[main: update_user_rating()]
     ├─ Movie 객체에 평점 저장
     └─ 활성 사용자 프로필 벡터 생성
     ↓
[cf.cpp: run_recommendation()]
     ├─ 사용자 프로필 암호화
     ├─ Synthetic user와의 유사도 계산 (SEAL packed arithmetic)
     ├─ Top-32 이웃 선택
     ├─ 이웃의 평점 기반 영화 선택
     ├─ CF score + 재순위 점수 결합
     └─ Top-20 추천 영화 출력
```

---

## 빌드 및 실행

### 빌드
```bash
cd /path/to/fhe2
mkdir -p build
cd build
cmake ..
cmake --build . --target fhe2_prepack fhe2_app
```

### Prepack 실행
```bash
cd /path/to/fhe2
./build/fhe2_prepack [--force]
# 생성 파일: data/prepacked_offline_db.bin
```

### 온라인 추천 실행
```bash
cd /path/to/fhe2
./build/fhe2_app
# 사용자 상호작용 모드로 진입
```

---

## 핵심 알고리즘

### 1. Taste Prototype 기반 Synthetic User
- **목적**: 실제 사용자 데이터 부재 시, 구조적이고 다양한 가상 사용자 생성
- **방법**:
  1. 영화 벡터를 KMeans로 클러스터링 (10개 cluster)
  2. 각 클러스터 중심을 prototype으로 정규화
  3. 각 synthetic user는 여러 prototype의 가중합 + 노이즈로 구성
  4. 각 user는 80~150개 영화에 평점 부여

### 2. 암호화된 협력 필터링
- **공개키 암호화 (SEAL CKKS)**:
  - Poly degree: 8192 (4096개 slot)
  - Coeff modulus: [60, 40, 40, 60] bits
  - Scale: $2^{30}$ (고정소수점 표현)

- **유사도 계산**:
  ```
  활성 사용자 프로필 v_active (평점 기반 가중합)
  Synthetic user 프로필 v_synth (prototype 기반)
  
  유사도 = v_active · v_synth / (|v_active| × |v_synth|)
  ```

- **이웃 선택**:
  - Top-32 synthetic user 선택 (유사도 기준)
  - 각 이웃의 평점을 weighted average로 집계

- **추천 점수**:
  ```
  final_score = 0.75 × cf_score + 0.25 × rerank_score
  
  - cf_score: synthetic user의 평점 기반
  - rerank_score: 영화의 인기도 및 투표 점수
  ```

---

## 주요 설정값 (cf.cpp)

```cpp
struct RecommendationTuning {
    size_t top_neighbor_count = 32;              // 고려할 이웃 수
    size_t encrypted_candidate_limit = 300;      // 암호화 연산 최대 영화 수
    double cf_weight = 0.75;                     // CF 점수 가중치
    double rerank_weight = 0.25;                 // 재순위 점수 가중치
};
```

---

## 성능 특성

| 항목 | 값 |
|------|-----|
| 영화 개수 | ~4,900개 |
| Synthetic user | 512개 |
| 벡터 차원 | 32차원 |
| 예상 암호화 연산 시간 | 수십 초 (복잡도 O(users × movies)) |
| Prepacked DB 캐시 크기 | ~200-500MB |

---

## 주의사항

1. **CSV 형식**: 모든 CSV 파일에서 따옴표로 감싼 문자열 지원
2. **벡터 표기**: "v0", "v1", ..., "v31" 컬럼명 (정규 표현: `^v\d+$`)
3. **파일 경로**: data 폴더가 워킹 디렉토리([fhe2](fhe2) 루트)에 있어야 함
4. **SEAL 의존성**: Microsoft SEAL 라이브러리 설치 필수

---

## 참고 문서

- [DATA_PIPELINE.md](DATA_PIPELINE.md) - Python 데이터 처리 파이프라인
- Microsoft SEAL Documentation: https://github.com/microsoft/SEAL
- Homomorphic Encryption resources: https://homomorphicencryption.org/
