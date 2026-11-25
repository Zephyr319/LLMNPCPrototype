import json
import unittest
from diagnose_step_switch_evidence import NO_EVIDENCE_RULE, assess, diagnostic_system


class EvidenceDiagnosticTests(unittest.TestCase):
    def setUp(self):
        self.context = {"local_evidence": {"local_suggestion": "go_to_customer_now",
                        "current_plan": {"score": 15.4}, "customer_request": {"score": 44.6}}}
        self.answer = {"customer_urgency": "normal", "observed_local_suggestion": "go_to_customer_now",
                       "evidence_direction": "go_to_customer_now", "decision": "finish_current_step_first",
                       "follows_local_suggestion": False, "decision_basis": "Customer urgency is not explicit."}

    def check(self):
        return assess(json.dumps(self.answer), self.context)

    def test_disagreement_is_valid_and_not_repaired(self):
        result = self.check()
        self.assertTrue(result["schema_valid"])
        self.assertTrue(result["suggestion_read_correct"])
        self.assertTrue(result["score_direction_correct"])
        self.assertTrue(result["overrides_local"])
        self.assertEqual(result["answer"]["decision"], "finish_current_step_first")

    def test_wrong_reading_is_separate_from_schema(self):
        self.answer["observed_local_suggestion"] = "finish_current_step_first"
        self.answer["evidence_direction"] = "finish_current_step_first"
        result = self.check()
        self.assertTrue(result["schema_valid"])
        self.assertFalse(result["suggestion_read_correct"])
        self.assertFalse(result["score_direction_correct"])

    def test_contradictory_agreement_flag(self):
        self.answer["follows_local_suggestion"] = True
        self.assertFalse(self.check()["agreement_flag_consistent"])

    def test_malformed_reply_and_boolean_type(self):
        self.assertFalse(assess("not json", self.context)["schema_valid"])
        self.answer["follows_local_suggestion"] = "false"
        self.assertFalse(self.check()["schema_valid"])

    def test_tie_is_not_the_local_tie_break_rule(self):
        self.context["local_evidence"]["current_plan"]["score"] = 44.6
        self.answer["evidence_direction"] = "tie"
        self.assertTrue(self.check()["score_direction_correct"])

    def test_prompt_replaces_old_output_contract(self):
        text = diagnostic_system()
        self.assertNotIn("Answer in three parts", text)
        self.assertEqual(text.count("Return one JSON object"), 1)
        self.assertIn("observed_local_suggestion", text)

    def test_v2_only_appends_no_evidence_rule(self):
        v1 = diagnostic_system()
        self.assertEqual(diagnostic_system("v1"), v1)  # default stays v1 (frozen)
        v2 = diagnostic_system("v2")
        self.assertTrue(v2.startswith(v1))
        self.assertEqual(v2[len(v1):], NO_EVIDENCE_RULE)
        for token in ("not_provided", "null", "tie only when local_evidence is present"):
            self.assertIn(token, NO_EVIDENCE_RULE)
        with self.assertRaises(ValueError):
            diagnostic_system("v3")


if __name__ == "__main__":
    unittest.main()
