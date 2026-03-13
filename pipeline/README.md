# Pipeline Module

## Files
- `preprocessing.py`: CLI entrypoint for the fixed Kaggle offline pipeline
- `pipeline.py`: movie-vector + synthetic-user orchestration
- `loader.py`: dataset loader (Kaggle helper)
- `cleaning.py`: row cleaning rules
- `features.py`: `title + overview` embedding + categorical/numeric feature builder
- `reduction.py`: PCA dimensionality reduction
- `synthetic.py`: structured synthetic user/profile/rating generator
- `writer.py`: CSV/JSON output writer
- `eda.py`: EDA + preprocessing recommendation generator for the fixed Kaggle dataset

## Fixed Input
The offline pipeline always reads from the same Kaggle dataset:

- dataset: `arijit5122/tmdb-top-rated-movie-dataset`
- file: `tmdb_top_rated_movies.csv`
- default embedding model: `sentence-transformers/all-mpnet-base-v2`

## Run Offline Pipeline
```bash
python -m pipeline.preprocessing
```

Optional tuning:
```bash
python -m pipeline.preprocessing \
  --dim 32 \
  --synthetic-users 512 \
  --taste-prototypes 10 \
  --min-ratings-per-user 80 \
  --max-ratings-per-user 150
```

Generated outputs:
- `data/movie_vectors.csv`
- `data/synthetic_user_profiles.csv`
- `data/synthetic_user_ratings.csv`
- `data/synthetic_user_summary.json`

## Run EDA
```bash
python -m pipeline.eda
```

Optional output file name:
```bash
python -m pipeline.eda --output-name my_report
```
