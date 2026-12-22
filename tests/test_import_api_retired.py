"""Static regression coverage for the retired unowned import HTTP surface."""

from pathlib import Path
import unittest


ROOT = Path(__file__).resolve().parents[1]


class ImportApiRetirementTests(unittest.TestCase):
    def test_handler_and_wizard_are_not_present_or_built(self) -> None:
        removed = (
            "include/server/import_api_handler.h",
            "src/server/import_api_handler.cpp",
            "include/server/import_wizard_builder.h",
            "src/server/import_wizard_builder.cpp",
        )
        for relative in removed:
            self.assertFalse((ROOT / relative).exists(), relative)

        build_text = "\n".join(
            (ROOT / path).read_text(encoding="utf-8")
            for path in (
                "cmake/CMakeLists.txt",
                "cmake/ModularBuild.cmake",
                "tests/CMakeLists.txt",
            )
        )
        for relative in removed:
            self.assertNotIn(Path(relative).name, build_text)

    def test_removed_routes_are_absent_from_active_server_sources(self) -> None:
        server_sources = "\n".join(
            path.read_text(encoding="utf-8")
            for path in (ROOT / "src/server").glob("*.cpp")
        )
        removed_route_fragments = (
            '"/api/v1/import/',
            'R"(/api/v1/import/',
            '"/import/wizard"',
        )
        for fragment in removed_route_fragments:
            self.assertNotIn(fragment, server_sources)

    def test_content_ingestion_route_remains_owned_by_content_server_path(self) -> None:
        server = (ROOT / "src/server/http_server.cpp").read_text(encoding="utf-8")
        self.assertIn('target == "/content/import"', server)


if __name__ == "__main__":
    unittest.main()
