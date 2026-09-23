"""Raw-data fixtures distinguish absent inputs from an absent reader dependency."""

import sys
from types import ModuleType

import conftest
import pytest


@pytest.mark.parametrize("name", ["raw_dir", "neutron_lib_dir"])
@pytest.mark.parametrize("available", [False, True])
def test_raw_fixture_requires_openmc_after_finding_inputs(
    tmp_path, monkeypatch, name, available
):
    for filename in conftest._EPICS2017_FILES:
        (tmp_path / filename).touch()
    neutron = tmp_path / "endfb-viii.0-hdf5"
    (neutron / "neutron").mkdir(parents=True)
    (neutron / "neutron" / "H1.h5").touch()
    monkeypatch.setattr(conftest, "RAW_DIR", tmp_path)
    package = ModuleType("openmc") if available else None
    data = ModuleType("openmc.data") if available else None
    if available:
        package.data = data
    monkeypatch.setitem(sys.modules, "openmc", package)
    monkeypatch.setitem(sys.modules, "openmc.data", data)
    fixture = getattr(conftest, name).__wrapped__
    if available:
        assert fixture() == (tmp_path if name == "raw_dir" else neutron)
    else:
        with pytest.raises(pytest.skip.Exception) as exc:
            fixture()
        assert str(exc.value) == conftest.SKIP_NO_OPENMC


@pytest.mark.parametrize("name", ["raw_dir", "neutron_lib_dir"])
def test_raw_fixture_reports_missing_files_first(tmp_path, monkeypatch, name):
    monkeypatch.setattr(conftest, "RAW_DIR", tmp_path)
    monkeypatch.setitem(sys.modules, "openmc", None)
    monkeypatch.setitem(sys.modules, "openmc.data", None)
    reason = conftest.SKIP_NO_RAW if name == "raw_dir" else conftest.SKIP_NO_NEUTRON_LIB
    with pytest.raises(pytest.skip.Exception) as exc:
        getattr(conftest, name).__wrapped__()
    assert str(exc.value) == reason
