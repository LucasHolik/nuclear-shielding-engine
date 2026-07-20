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


@pytest.fixture(scope="session")
def neutron_processed() -> Path:
    if not (PROCESSED / "neutron.bin").exists():
        pytest.skip(
            "committed neutron binaries not present "
            "(run `python -m data_pipeline build-neutron`)"
        )
    return PROCESSED


@pytest.fixture(scope="session")
def neutron_lib_dir() -> Path:
    """The extracted ENDF/B-VIII.0 HDF5 subset + a working openmc."""
    lib = RAW_DIR / "endfb-viii.0-hdf5"
    if not (lib / "neutron" / "H1.h5").exists():
        pytest.skip(
            "ENDF/B-VIII.0 HDF5 subset not extracted (run "
            "`python -m data_pipeline fetch` then `build-neutron`)"
        )
    pytest.importorskip("openmc.data")
    return lib
