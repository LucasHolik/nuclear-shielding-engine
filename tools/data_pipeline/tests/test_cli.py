"""Repository-root discovery tests for data_pipeline.cli."""

from pathlib import Path

import pytest

from data_pipeline.cli import ROOT_ENV, find_repo_root


def test_find_repo_root_from_repo_tree(monkeypatch):
    monkeypatch.delenv(ROOT_ENV, raising=False)
    expected = Path(__file__).resolve().parents[3]
    monkeypatch.chdir(Path(__file__).resolve().parent)
    assert find_repo_root() == expected


def test_find_repo_root_explicit_and_env(tmp_path, monkeypatch):
    explicit = tmp_path / "explicit_root"
    env_root = tmp_path / "env_root"
    explicit.mkdir()
    env_root.mkdir()
    monkeypatch.setenv(ROOT_ENV, str(env_root))
    assert find_repo_root(str(explicit)) == explicit.resolve()
    assert find_repo_root() == env_root.resolve()


def test_find_repo_root_missing_raises(tmp_path, monkeypatch):
    monkeypatch.delenv(ROOT_ENV, raising=False)
    monkeypatch.chdir(tmp_path)
    with pytest.raises(SystemExit) as excinfo:
        find_repo_root()
    assert "docs/rough_plan.md" in str(excinfo.value)
