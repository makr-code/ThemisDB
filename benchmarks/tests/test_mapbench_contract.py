"""Regression tests for the bounded MAP-Bench integration contract."""

import copy
import json
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from map_bench import validate_contract


class MapBenchContractTests(unittest.TestCase):
    def setUp(self):
        self.payload = validate_contract.load_contract(
            validate_contract.DEFAULT_CONTRACT
        )

    def test_upstream_query_catalog_is_complete(self):
        validate_contract.validate_contract(self.payload)
        self.assertEqual(19, len(self.payload["queries"]))

    def test_missing_query_is_rejected(self):
        payload = copy.deepcopy(self.payload)
        payload["queries"] = payload["queries"][1:]
        with self.assertRaisesRegex(validate_contract.ContractError, "query IDs"):
            validate_contract.validate_contract(payload)

    def test_model_coverage_uses_only_bounded_model_ids(self):
        payload = copy.deepcopy(self.payload)
        payload["queries"][0]["models"] = ["SQL"]
        with self.assertRaisesRegex(validate_contract.ContractError, "model coverage"):
            validate_contract.validate_contract(payload)

    def test_unverified_capabilities_require_blocked_status(self):
        payload = copy.deepcopy(self.payload)
        payload["status"] = "verified"
        with self.assertRaisesRegex(validate_contract.ContractError, "capabilities"):
            validate_contract.validate_contract(payload)

    def test_missing_cold_or_hot_state_is_rejected(self):
        payload = copy.deepcopy(self.payload)
        payload["measurement"]["cache_states"] = ["hot"]
        with self.assertRaisesRegex(validate_contract.ContractError, "Cold and hot"):
            validate_contract.validate_contract(payload)

    def test_promotion_requires_legal_and_dataset_pins(self):
        payload = copy.deepcopy(self.payload)
        payload["status"] = "verified"
        for item in payload["capabilities"].values():
            item["verified"] = True
        with self.assertRaisesRegex(validate_contract.ContractError, "legal"):
            validate_contract.validate_contract(payload)


if __name__ == "__main__":
    unittest.main()
