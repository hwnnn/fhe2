import numpy as np
from sklearn.decomposition import PCA


def reduce_dimension_with_pca(
    feature_matrix: np.ndarray,
    target_dim: int,
    random_seed: int,
) -> tuple[np.ndarray, int]:
    if feature_matrix.ndim != 2:
        raise ValueError("feature_matrix must be 2-dimensional.")
    if feature_matrix.shape[0] == 0:
        raise ValueError("feature_matrix has no rows.")

    effective_dim = min(target_dim, feature_matrix.shape[0], feature_matrix.shape[1])
    pca = PCA(n_components=effective_dim, random_state=random_seed)
    reduced_vectors = pca.fit_transform(feature_matrix)
    return reduced_vectors, effective_dim
