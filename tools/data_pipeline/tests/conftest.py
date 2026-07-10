from pathlib import Path

import pytest

REPO_ROOT = Path(__file__).resolve().parents[3]
PROCESSED = REPO_ROOT / "data" / "processed"
XCOM_DIR = REPO_ROOT / "data" / "photon"
RAW_DIR = REPO_ROOT / "data" / "raw"


@pytest.fixture(scope="session")
def repo_root() -> Path:
    return REPO_ROOT


@pytest.fixture(scope="session")
def processed_dir() -> Path:
    if not (PROCESSED / "photon.bin").exists():
        pytest.skip(
            "committed binaries not present (run `python -m data_pipeline build`)"
        )
    return PROCESSED


@pytest.fixture(scope="session")
def xcom_dir() -> Path:
    return XCOM_DIR


@pytest.fixture(scope="session")
def raw_dir() -> Path:
    if not (RAW_DIR / "EPDL2017.ALL").exists():
        pytest.skip(
            "raw EPICS2017 files not fetched (run "
            "`python -m data_pipeline fetch`); this test needs them"
        )
    return RAW_DIR
