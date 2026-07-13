# 데이터 파이프라인 구조 분석

## 프로젝트 개요

FHE2는 Microsoft SEAL의 CKKS를 사용하는 영화 추천 시스템입니다. 본 문서는 오프라인 데이터 처리 단계의 구조를 정리합니다.

---

## 파일 구조 및 기능

### Python Pipeline (`pipeline/`)

| 파일 | 기능 |
|------|------|
| `loader.py` | CSV/Kaggle 데이터셋 로드 |
| `cleaning.py` | 데이터프레임 정제 (결측치, 중복, 인코딩 오류 제거) |
| `features.py` | Feature matrix 생성 (one-hot encoding, SBERT embedding, normalization) |
| `reduction.py` | PCA를 이용한 차원 축소 |
| `synthetic.py` | Taste prototype 및 synthetic user 생성 |
| `writer.py` | CSV/JSON 파일 저장 |
| `pipeline.py` | 전체 파이프라인 오케스트레이션 |
| `config.py` | 파이프라인 설정 (경로, 모델, 파라미터) |
| `preprocessing.py` | CLI 진입점 및 인자 파싱 |

### C++ 컴포넌트 (`src/`)

| 파일 | 기능 |
|------|------|
| `main.cpp` | 온라인 추천 앱 (사용자 입력 처리) |
| `prepack_main.cpp` | Prepack 실행파일 (synthetic profile/rating을 SEAL packed cache로 변환) |
| `cf.cpp/hpp` | Collaborative filtering 연산 (유사도, 이웃 선택, 집계) |
| `movie_loader.cpp/hpp` | CSV에서 영화 데이터 로드 |

### 데이터 (`data/`)

| 파일 | 설명 |
|------|------|
| `movie_vectors.csv` | 정제 + 임베딩 + 벡터화된 영화 데이터 |
| `synthetic_user_profiles.csv` | 생성된 synthetic user 프로필 |
| `synthetic_user_ratings.csv` | Synthetic user의 영화 평점 |
| `eda_report.json` | 탐색적 데이터 분석 결과 |

---

## 데이터 로드 및 전처리 절차

### 1. DataSet 선택

**Kaggle TMDB Top-Rated Movies Dataset**

- **다운로드**: https://www.kaggle.com/datasets/arijit5122/tmdb-top-rated-movie-dataset
- **파일명**: `tmdb_top_rated_movies.csv`
- **로드 방식**: `pipeline.loader.load_kaggle_dataset()`
  ```python
  # config.py의 설정
  kaggle_dataset: str = "arijit5122/tmdb-top-rated-movie-dataset"
  kaggle_file_path: str = "tmdb_top_rated_movies.csv"
  ```
- **필수 Column**: `title`, `original_language`, `overview`, `release_date`, `popularity`, `vote_average`, `id`

---

### 2. Data 전처리

#### 2.1 CSV 데이터 로드
```python
# pipeline/pipeline.py - [1/9] Loading dataset
raw_df = load_kaggle_dataset(config.kaggle_dataset, config.kaggle_file_path)
# 또는 로컬 CSV의 경우
raw_df = load_csv_dataset(config.input_csv)
```

**처리 방식**:
- `pandas.read_csv(dtype=str, keep_default_na=False)`로 모든 값을 문자열로 로드하여 형변환 오류 방지

---

#### 2.2 필수 Column 검증 및 정제
```python
# pipeline/pipeline.py - [2/9] Cleaning CSV rows
cleaned_df, report = clean_dataframe(
    raw_df,
    required_columns=config.required_columns,
    text_columns_for_quality_check=config.text_columns_for_quality_check,
    numeric_columns=config.numeric_columns,
)
```

**정제 규칙** (`pipeline/cleaning.py`):

| 조건 | 제거 여부 | 설명 |
|------|---------|------|
| **결측치 (NULL)** | ✓ | `required_columns` 중 하나라도 NaN인 row |
| **공백 문자열** | ✓ | strip() 후 빈 문자열인 row |
| **NULL-like 값** | ✓ | "null", "none", "nan", "na", "n/a", "<na>" |
| **제어 문자** | ⚠️ | 0x00-0x1F, 0x7F 문자 → 공백으로 치환 |
| **잘못된 날짜** | ✓ | `release_date` parsing 실패 |
| **중복 ID** | ✓ | `id` column 중복 (첫 건만 유지) |
| **전체 중복** | ✓ | 모든 column이 동일 (첫 건만 유지) |

**제거 통계 출력** (현재 데이터셋 실제 값, 10,000행 → 9,771행):
```
[Info] Removed rows: 229 (null=2, null_like=0, blank=0, control_normalized=3,
                        invalid_date=2, dup_id=227, full_dup=213)
```

---

#### 2.3 Title Column을 제일 앞으로 이동
```python
# pipeline/features.py - build_feature_matrix()
working = move_column_to_front(df.copy(), "title")
```

**결과**: Column 순서를 `["title", "id", "original_language", "overview", ...]`로 정렬

---

#### 2.4 불필요한 Column 제거
```python
# pipeline/pipeline.py - [3/9] Dropping unnecessary attributes
trimmed_df = drop_unnecessary_columns(cleaned_df, config.drop_columns)
```

**설정값**:
```python
# config.py
drop_columns: tuple[str, ...] = ("vote_count",)
```

**Excel에서의 수동 제거 항목**:
- `id` → 영화 벡터 생성 후 보존 필요 (제외)
- `vote_count` → Python에서 자동 제거 ✓

---

#### 2.5 Feature Matrix 생성 (벡터화)
```python
# pipeline/pipeline.py - [4/9] Building embeddings/features
featured_df, feature_matrix, feature_stats = build_feature_matrix(
    trimmed_df,
    title_column="title",
    language_column="original_language",
    embedding_column="overview",
    numeric_columns=("popularity", "vote_average"),
    embedding_model_name="sentence-transformers/all-mpnet-base-v2",
)
```

**처리 과정**:

1. **Language Column (원-핫 인코딩)**
   ```python
   # pipeline/features.py
   encoder = OneHotEncoder(sparse_output=False, handle_unknown="ignore")
   language_onehot = encoder.fit_transform(working[["original_language"]])
   # 출력: 각 language별 binary feature
   ```
   - 차원: `n_languages` (현재 데이터셋 기준 48개 언어 → 48D)

2. **Title + Overview (SBERT 임베딩)**
   ```python
   model = SentenceTransformer("sentence-transformers/all-mpnet-base-v2")
   text = "Title: " + title + ". Overview: " + overview
   text_embeddings = model.encode(text, show_progress_bar=True)
   # 출력: 768D 벡터
   ```
   - 모델: `all-mpnet-base-v2` (768차원 임베딩)
   - 입력: 제목 + 개요를 결합한 텍스트

3. **Numeric Columns (정규화)**
   ```python
   # popularity, vote_average
   for col in ["popularity", "vote_average"]:
       working[col] = pd.to_numeric(working[col], errors="coerce").fillna(0.0)
   
   # log1p 변환 (optional)
   working["popularity"] = np.log1p(working["popularity"].clip(lower=0.0))
   
   # MinMaxScaler [0, 1]로 정규화
   scaler = MinMaxScaler()
   normalized_numeric = scaler.fit_transform(working[numeric_cols])
   ```
   - 차원: `len(numeric_columns)` (2개 → 2D)

4. **Feature 결합**
   ```python
   feature_matrix = np.hstack([language_onehot, text_embeddings, normalized_numeric])
   # 최종 차원: language(48) + embedding(768) + numeric(2) = 818D
   ```

**출력 통계**:
```
[Info] Feature matrix shape: (9771, 818)
       (one-hot=48, embedding=768, numeric=2)
```

---

#### 2.6 차원 축소 (PCA)
```python
# pipeline/pipeline.py - [5/9] Reducing dimensionality
reduced_vectors, effective_dim = reduce_dimension_with_pca(
    feature_matrix,
    target_dim=config.reduced_dim,  # default: 32
    random_seed=config.random_seed,  # default: 42
)
```

**처리**:
```python
# pipeline/reduction.py
pca = PCA(n_components=32, random_state=42)
reduced_vectors = pca.fit_transform(feature_matrix)  # (9771, 32)
```

**목적**:
- 원본 818D → 32D로 축소
- 이 시스템에서는 벡터 차원이 곧 암호문 개수이므로, 차원 축소가 그대로 암호 연산 비용 감소로 이어진다

**출력**:
```
[Info] Reduced vectors shape: (9771, 32)
```

---

### 3. 파일 입출력

#### 3.1 영화 벡터 저장
```python
# pipeline/pipeline.py - [6/9] Saving movie vectors
movie_vectors_df = build_output_dataframe(
    featured_df,
    reduced_vectors,
    base_columns=("id", "title", "original_language", "overview", "release_date", "popularity", "vote_average"),
)
movie_output_path = save_preprocessed_csv(movie_vectors_df, config.output_csv)
# 출력: data/movie_vectors.csv
```

**CSV 구조**:
```
id,title,original_language,overview,release_date,popularity,vote_average,v0,v1,v2,...,v31
550,The Shawshank Redemption,en,"Two imprisoned men bond...",1994-10-14,87.3,8.7,0.123,-0.456,...
278,The Dark Knight,en,"When the menace known as...",2008-07-18,94.2,8.5,-0.234,0.567,...
```

- **행 수**: 정제 후 영화 개수 (9,771개)
- **열 수**: 7개 기본 column + 32개 벡터 = 39개

#### 3.2 Synthetic User 생성 및 저장
```python
# pipeline/pipeline.py - [7/9] Generating synthetic users
profiles_df, ratings_df = generate_synthetic_users(
    movie_df=movie_vectors_df,
    vector_columns=vector_columns,  # ["v0", "v1", ..., "v31"]
    num_users=512,
    num_prototypes=10,
    min_ratings_per_user=80,
    max_ratings_per_user=150,
)

# pipeline/writer.py - 저장
save_dataframe_csv(profiles_df, config.synthetic_profiles_csv)  # data/synthetic_user_profiles.csv
save_dataframe_csv(ratings_df, config.synthetic_ratings_csv)    # data/synthetic_user_ratings.csv
```

**Taste Prototype** (`pipeline/synthetic.py`):
- KMeans로 10개의 영화 클러스터 생성
- 각 클러스터의 중심(정규화)을 prototype 벡터로 사용

**Synthetic User 생성**:
- 각 user: 10개 prototype의 가중합 + 랜덤 노이즈 (std=0.05)
- 각 user: 80-150개의 영화 평점 부여
  - Top 70%는 높은 점수, Bottom 30%는 낮은 점수

**출력 파일**:

**synthetic_user_profiles.csv**:
```
user_id,p0,p1,p2,...,p31
0,-0.123,0.456,-0.789,...
1,0.234,-0.567,0.890,...
```

**synthetic_user_ratings.csv**:
```
user_id,movie_id,rating
0,550,4.5
0,278,3.8
1,550,2.1
```

#### 3.3 병렬 처리 (C++ Prepack)
```python
# pipeline/pipeline.py - [8/9] Running offline prepack
prepack_result = _run_offline_prepack()
```

- `build/fhe2_prepack` 실행 파일이 있으면 자동 실행
- 생성 파일: `prepacked_offline_db.bin` (SEAL packed plaintext cache)

---

## 전체 파이프라인 실행 흐름

```
┌─────────────────────────────────────────────────────────────┐
│ 1. 데이터 로드                                              │
│    └─> Kaggle 또는 로컬 CSV에서 raw DataFrame 로드         │
└─────────────────────────────────────────────────────────────┘
                           ↓
┌─────────────────────────────────────────────────────────────┐
│ 2. 데이터 정제                                              │
│    ├─ 결측치/공백 제거                                     │
│    ├─ 중복 행 제거                                         │
│    ├─ 날짜 검증                                            │
│    └─ 제어 문자 정규화                                     │
└─────────────────────────────────────────────────────────────┘
                           ↓
┌─────────────────────────────────────────────────────────────┐
│ 3. Column 정리                                              │
│    ├─ 불필요한 column 제거 (vote_count)                  │
│    └─ Title column을 맨 앞으로 이동                        │
└─────────────────────────────────────────────────────────────┘
                           ↓
┌─────────────────────────────────────────────────────────────┐
│ 4. Feature 생성 (벡터화)                                   │
│    ├─ One-hot encoding: language                            │
│    ├─ SBERT embedding: title + overview → 768D             │
│    └─ MinMaxScaler: popularity, vote_average → [0,1]       │
│    결과 차원: ~820D                                         │
└─────────────────────────────────────────────────────────────┘
                           ↓
┌─────────────────────────────────────────────────────────────┐
│ 5. 차원 축소 (PCA)                                          │
│    └─> 820D → 32D                                           │
└─────────────────────────────────────────────────────────────┘
                           ↓
┌─────────────────────────────────────────────────────────────┐
│ 6. 영화 벡터 저장                                           │
│    └─> data/movie_vectors.csv (32개 벡터 column 포함)      │
└─────────────────────────────────────────────────────────────┘
                           ↓
┌─────────────────────────────────────────────────────────────┐
│ 7. Synthetic User 생성                                      │
│    ├─ Taste Prototype: KMeans(n=10)로 클러스터링           │
│    ├─ Profile 생성: prototype 가중합 + 노이즈              │
│    └─ Rating 부여: 80-150개 영화에 점수 할당               │
└─────────────────────────────────────────────────────────────┘
                           ↓
┌─────────────────────────────────────────────────────────────┐
│ 8. Synthetic 데이터 저장                                    │
│    ├─> data/synthetic_user_profiles.csv                     │
│    └─> data/synthetic_user_ratings.csv                      │
└─────────────────────────────────────────────────────────────┘
                           ↓
┌─────────────────────────────────────────────────────────────┐
│ 9. Prepack 실행 (C++)                                       │
│    └─> prepacked_offline_db.bin 생성 (옵션)                │
└─────────────────────────────────────────────────────────────┘
```

---

## 실행 방법

### CLI 사용

```bash
cd /Users/jaehwan/Desktop/JaeHwan/workspace/fhe2

# 기본 설정으로 실행
python -m pipeline.preprocessing

# 커스텀 파라미터
python -m pipeline.preprocessing \
  --dim 32 \
  --synthetic-users 512 \
  --taste-prototypes 10 \
  --min-ratings-per-user 80 \
  --max-ratings-per-user 150
```

### Python 스크립트에서 직접 호출

```python
from pipeline.pipeline import run_preprocessing
from pipeline.config import PipelineConfig

config = PipelineConfig(reduced_dim=32, num_synthetic_users=512)
result_df = run_preprocessing(config)
```

---

## 현재 설정값 (`config.py`)

| 파라미터 | 값 | 설명 |
|---------|-----|------|
| `input_csv` | `tmdb_top_rated_movies.csv` | 입력 CSV 파일명 |
| `output_csv` | `data/movie_vectors.csv` | 출력 영화 벡터 파일 |
| `reduced_dim` | `32` | PCA 목표 차원 |
| `embedding_model_name` | `sentence-transformers/all-mpnet-base-v2` | 텍스트 임베딩 모델 |
| `num_synthetic_users` | `512` | 생성할 synthetic user 수 |
| `num_taste_prototypes` | `10` | Taste prototype 수 |
| `min_ratings_per_user` | `80` | 사용자당 최소 평점 수 |
| `max_ratings_per_user` | `150` | 사용자당 최대 평점 수 |
| `synthetic_noise_std` | `0.05` | Synthetic user 생성 노이즈 표준편차 |
| `random_seed` | `42` | 재현성을 위한 난수 시드 |

---

## 주요 의존성

```
pandas
numpy
scikit-learn (PCA, OneHotEncoder, MinMaxScaler, KMeans)
sentence-transformers (SBERT embedding)
kagglehub (Kaggle 데이터셋 로드)
```

---

## 상태 및 로깅

파이프라인 실행 시 9단계의 진행 상황이 출력됩니다:

```
[1/9] Loading dataset ...
[2/9] Cleaning CSV rows ...
[3/9] Dropping unnecessary attributes ...
[4/9] Building embeddings/features ...
[5/9] Reducing dimensionality ...
[6/9] Saving movie vectors ...
[7/9] Generating structured synthetic users ...
[8/9] Saving structured synthetic users ...
[9/9] Running offline prepack ...
```

각 단계의 통계 정보(행 수, 차원, 소요 시간 등)도 함께 출력됩니다.
