import importlib.util
import json
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
SCRIPT = ROOT / "scripts/release/validate_publishing_metadata.py"
SPEC = importlib.util.spec_from_file_location("validate_publishing_metadata", SCRIPT)
VALIDATOR = importlib.util.module_from_spec(SPEC)
assert SPEC.loader is not None
SPEC.loader.exec_module(VALIDATOR)


def test_central_publishing_metadata_is_consistent() -> None:
    report = VALIDATOR.validate(ROOT, "2.4.5")
    assert report["product"] == "ThemisDB"
    assert report["docker_repository"] == "themisdb/themisdb"
    assert report["winget_package"] == "ThemisDB.ThemisDB"
    assert report["logo_asset"] == ".logo/themisdb_logo_20261221.png"
    assert report["logo_url"].endswith(
        "/v2.4.5/.logo/themisdb_logo_20261221.png"
    )


def test_validator_rejects_parallel_sot(tmp_path: Path) -> None:
    (tmp_path / "packaging").mkdir()
    (tmp_path / ".logo").mkdir()
    (tmp_path / ".logo/themisdb_logo_20261221.png").write_bytes(b"png")
    data = json.loads(
        (ROOT / "packaging/PUBLISHING_METADATA.json").read_text(encoding="utf-8")
    )
    data["product"]["short_description"] = "x" * 101
    (tmp_path / "packaging/PUBLISHING_METADATA.json").write_text(
        json.dumps(data), encoding="utf-8"
    )
    try:
        VALIDATOR.validate(tmp_path, "2.4.5")
    except VALIDATOR.MetadataValidationError as error:
        assert "100 characters" in str(error)
    else:
        raise AssertionError("Expected overlong Docker Hub description to fail.")
