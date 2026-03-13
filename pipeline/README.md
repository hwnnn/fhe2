# Pipeline Module

`pipeline/`은 이 프로젝트의 오프라인 데이터 준비 단계입니다.

역할은 다음과 같습니다.

- 고정 Kaggle 데이터셋 로드
- EDA 수행
- 데이터 정제
- 영화 벡터 생성
- structured synthetic user/profile/rating 생성
- C++ 추천 시스템이 읽는 오프라인 자산 저장

## 입력 데이터

고정 입력:

- dataset: `arijit5122/tmdb-top-rated-movie-dataset`
- file: `tmdb_top_rated_movies.csv`

기본 임베딩 모델:

- `sentence-transformers/all-mpnet-base-v2`

## 주요 파일

- `preprocessing.py`
  - 오프라인 전처리 CLI
- `eda.py`
  - EDA CLI
- `pipeline.py`
  - 전체 오프라인 파이프라인 orchestration
- `loader.py`
  - Kaggle 데이터 로더
- `cleaning.py`
  - row cleaning 규칙
- `features.py`
  - `title + overview` 임베딩, 언어/수치형 피처 구성
- `reduction.py`
  - PCA 차원 축소
- `synthetic.py`
  - taste prototype 기반 synthetic user/profile/rating 생성
- `writer.py`
  - CSV/JSON 저장 유틸
- `env.py`
  - `.env` 로더

## Python 의존성

```bash
pip install -r pipeline/requirements.txt
```

## `.env` 로드

리포지토리 루트 `.env`를 자동으로 읽습니다.

지원하는 Hugging Face 토큰 키:

- `HF_TOKEN=...`
- `HUGGINGFACEHUB_API_TOKEN=...`

이 값은 임베딩 모델 다운로드 시 HF Hub 인증에 사용됩니다.

## 전처리 실행

기본 실행:

```bash
python -m pipeline.preprocessing
```

조정 가능한 옵션:

```bash
python -m pipeline.preprocessing \
  --dim 32 \
  --synthetic-users 512 \
  --taste-prototypes 10 \
  --min-ratings-per-user 80 \
  --max-ratings-per-user 150
```

## 전처리 단계

`python -m pipeline.preprocessing`는 현재 다음 순서로 동작합니다.

1. Kaggle 데이터셋 로드
2. 결측치, invalid date, duplicate id, full duplicate 정제
3. 불필요 컬럼 제거
4. `title + overview` 임베딩 및 categorical/numeric feature 생성
5. PCA로 `32`차원 movie vector 생성
6. `movie_vectors.csv` 저장
7. structured synthetic user/profile/rating 생성
8. synthetic CSV/summary 저장
9. `build/fhe2_prepack`가 존재하면 `prepacked_offline_db.bin` 자동 생성

## 생성 산출물

- `data/movie_vectors.csv`
- `data/synthetic_user_profiles.csv`
- `data/synthetic_user_ratings.csv`
- `data/synthetic_user_summary.json`

조건부 생성:

- `data/prepacked_offline_db.bin`

마지막 파일은 C++ `fhe2_prepack` 실행 파일이 빌드되어 있을 때만 preprocessing 마지막 단계에서 자동 생성됩니다.

## EDA 실행

```bash
python -m pipeline.eda
```

출력 파일명만 바꾸고 싶으면:

```bash
python -m pipeline.eda --output-name my_report
```

기본 출력:

- `data/eda_report.json`

## C++ 쪽과의 연결

이 파이프라인 산출물은 C++ 추천 앱에서 그대로 사용됩니다.

- `movie_vectors.csv`
- `synthetic_user_profiles.csv`
- `synthetic_user_ratings.csv`
- `prepacked_offline_db.bin`

즉 `pipeline/`은 현재 프로젝트에서 단순 보조 스크립트가 아니라,
온라인 추천 시스템을 위한 오프라인 자산 생성 단계입니다.
