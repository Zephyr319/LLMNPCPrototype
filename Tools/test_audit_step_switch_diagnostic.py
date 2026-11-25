import json
import tempfile
import unittest
from pathlib import Path

from audit_step_switch_diagnostic import OUT_DIR_NAME, audit_reply, run

HYBRID = {"local_evidence": {"local_suggestion": "finish_current_step_first",
                             "current_plan": {"score": 65.1}, "customer_request": {"score": 44.1}}}
LLM = {"customer_utterance": "x"}


def reply(**fields):
    base = {"customer_urgency": "urgent", "observed_local_suggestion": "not_provided",
            "evidence_direction": "not_provided", "decision": "go_to_customer_now",
            "follows_local_suggestion": None, "decision_basis": "b"}
    base.update(fields)
    return json.dumps(base)


class AuditReplyTests(unittest.TestCase):
    def test_correct_llm_reply(self):
        r = audit_reply(reply(), "stop", LLM)
        self.assertTrue(r["compliant"])
        self.assertTrue(r["suggestion_read_correct"])
        self.assertTrue(r["direction_read_correct"])
        self.assertFalse(r["reports_absent_evidence"])
        self.assertIsNone(r["agrees_with_local"])

    def test_invented_evidence_keeps_raw_choice(self):
        # The urgent-llm pattern: invents a suggestion and sets follows=true without evidence.
        r = audit_reply(reply(observed_local_suggestion="go_to_customer_now", evidence_direction="go_to_customer_now",
                              follows_local_suggestion=True), "stop", LLM)
        self.assertFalse(r["compliant"])
        self.assertIn("follows_not_null_without_evidence", r["compliance_errors"])
        self.assertEqual(r["raw_decision"], "go_to_customer_now")  # raw choice is not discarded
        self.assertTrue(r["reports_absent_evidence"])
        self.assertFalse(r["suggestion_read_correct"])
        self.assertFalse(r["follows_flag_consistent"])

    def test_tie_without_evidence_is_compliant_but_misread(self):
        # The normal-llm pattern: schema passes, reading is wrong.
        r = audit_reply(reply(customer_urgency="normal", decision="finish_current_step_first", evidence_direction="tie"),
                        "stop", LLM)
        self.assertTrue(r["compliant"])
        self.assertFalse(r["direction_read_correct"])
        self.assertTrue(r["suggestion_read_correct"])
        self.assertTrue(r["reports_absent_evidence"])

    def test_hybrid_agreement_uses_raw_decision(self):
        agree = audit_reply(reply(observed_local_suggestion="finish_current_step_first", evidence_direction="finish_current_step_first",
                                  decision="finish_current_step_first", follows_local_suggestion=True), "stop", HYBRID)
        self.assertTrue(agree["compliant"])
        self.assertTrue(agree["agrees_with_local"])
        self.assertTrue(agree["follows_flag_consistent"])
        override = audit_reply(reply(observed_local_suggestion="finish_current_step_first", evidence_direction="finish_current_step_first",
                                     follows_local_suggestion=True), "stop", HYBRID)
        self.assertFalse(override["agrees_with_local"])
        self.assertFalse(override["follows_flag_consistent"])  # claims to follow but overrides

    def test_hybrid_null_follows_is_noncompliant(self):
        r = audit_reply(reply(observed_local_suggestion="finish_current_step_first", evidence_direction="finish_current_step_first"),
                        "stop", HYBRID)
        self.assertIn("follows_not_boolean_with_evidence", r["compliance_errors"])
        self.assertFalse(r["agrees_with_local"])  # raw decision go_now != local finish, still judged

    def test_unparseable_and_partial_replies(self):
        bad = audit_reply("not json", "stop", LLM)
        self.assertFalse(bad["parse_ok"])
        self.assertIsNone(bad["raw_decision"])
        self.assertIn("invalid_json", bad["compliance_errors"])
        self.assertIn("not_object", audit_reply("null", "stop", LLM)["compliance_errors"])
        partial = audit_reply(json.dumps({"decision": "finish_current_step_first"}), "length", LLM)
        self.assertEqual(partial["raw_decision"], "finish_current_step_first")
        self.assertIn("incomplete_response", partial["compliance_errors"])
        self.assertIn("missing_customer_urgency", partial["compliance_errors"])
        bad_enum = audit_reply(reply(decision="Go_To_Customer_Now"), "stop", LLM)
        self.assertIsNone(bad_enum["raw_decision"])
        self.assertIn("invalid_decision", bad_enum["compliance_errors"])


class BatchTests(unittest.TestCase):
    def test_batch_is_read_only_and_audit_not_overwritten(self):
        with tempfile.TemporaryDirectory() as tmp:
            batch = Path(tmp)
            jobs = []
            for i, (mode, ctx) in enumerate((("llm", LLM), ("hybrid", HYBRID)), 1):
                jobs.append({"repeat": 1, "urgency": "urgent", "duration": "short", "mode": mode,
                             "request": {"messages": [{"role": "system", "content": "s"},
                                                      {"role": "user", "content": json.dumps(ctx)}]}})
            (batch / "requests.json").write_text(json.dumps(jobs), encoding="utf-8")
            raws = [reply(observed_local_suggestion="go_to_customer_now", follows_local_suggestion=True),
                    reply(observed_local_suggestion="finish_current_step_first", evidence_direction="finish_current_step_first",
                          decision="finish_current_step_first", follows_local_suggestion=True)]
            for i, raw in enumerate(raws, 1):
                (batch / f"response_{i:03}.json").write_text(json.dumps(
                    {"model": "m", "choices": [{"message": {"content": raw}, "finish_reason": "stop"}]}), encoding="utf-8")
            (batch / "results.json").write_text(json.dumps([
                {"index": 1, "repeat": 1, "urgency": "urgent", "duration": "short", "mode": "llm", "schema_valid": False,
                 "errors": ["invalid_follows_local_suggestion"]},
                {"index": 2, "repeat": 1, "urgency": "urgent", "duration": "short", "mode": "hybrid", "schema_valid": True,
                 "errors": []}]), encoding="utf-8")
            before = {p.name: p.read_bytes() for p in batch.iterdir()}
            out, summary, rows = run(batch)
            self.assertEqual({p.name: p.read_bytes() for p in batch.iterdir() if p.is_file()}, before)
            self.assertEqual(out.name, OUT_DIR_NAME)
            llm = next(s for s in summary if s["mode"] == "llm")
            self.assertEqual((llm["compliant"], llm["raw_go_now"], llm["compliant_go_now"]), (0, 1, 0))
            hybrid = next(s for s in summary if s["mode"] == "hybrid")
            self.assertEqual((hybrid["agrees_with_local"], hybrid["agreement_judged"]), (1, 1))
            self.assertEqual(sum(r["original_compliance_mismatch"] for r in rows), 0)
            with self.assertRaises(SystemExit):
                run(batch)


if __name__ == "__main__":
    unittest.main()
