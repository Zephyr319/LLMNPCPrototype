import json
import unittest

from analyze_plan_arbitration import analyze


def event(seq, kind, **payload):
    return {"seq": seq, "event_type": kind, "payload": {"scenario_id": "fixture", **payload}}


class ExecuteTraceTest(unittest.TestCase):
    def test_exports_model_urgency_without_inventing_it_for_fallback_or_v3(self):
        cases = [
            ({"customer_urgency": "urgent"}, "urgent"),
            ({"customer_urgency": "normal"}, "normal"),
            ({"customer_urgency": "relaxed"}, "relaxed"),
            ({"fallback": True, "customer_urgency": "",
              "fallback_reason": "invalid_response:customer_urgency_invalid_enum",
              "model_raw": '{"customer_urgency":"critical"}'}, ""),
            ({"prompt_version": "arb_prompt_v3"}, ""),
        ]
        for values, expected in cases:
            with self.subTest(values=values):
                row, = list(analyze([
                    event(1, "plan_pool_experiment_loaded"),
                    event(2, "plan_pool_arbitration_resolved", execution="execute", mode="llm", **values),
                ], "fixture.jsonl"))
                self.assertEqual(row["customer_urgency"], expected)
                if "model_raw" in values:
                    self.assertEqual(row["raw_reply"], values["model_raw"])

    def test_keeps_formal_replicate_separate_from_actual_order(self):
        row, = list(analyze([
            event(1, "plan_pool_experiment_loaded", formal_replicate=2, candidate_order=[9001, 9002]),
            event(2, "plan_pool_arbitration_requested", execution="execute", request_id=1,
                  context_revision="formal_task_facts_v1", formal_replicate=2),
            event(3, "plan_pool_arbitration_resolved", execution="execute", mode="hybrid",
                  request_id=1, candidate_order=[9002, 9001]),
        ], "fixture.jsonl"))
        self.assertEqual(row["formal_replicate"], 2)
        self.assertEqual(row["context_revision"], "formal_task_facts_v1")
        self.assertEqual(json.loads(row["candidate_order"]), [9002, 9001])

    def test_exports_completed_world_goals_without_ids(self):
        rows = list(analyze([
            event(1, "plan_pool_experiment_loaded"),
            event(2, "plan_pool_arbitration_requested", execution="execute", request_id=1,
                  context_revision="completed_goals_v1",
                  context_json=json.dumps({"world": {"completed_goals": ["counter"], "player_pose": "standing"}})),
            event(3, "plan_pool_arbitration_resolved", execution="execute", mode="hybrid", request_id=1),
        ], "fixture.jsonl"))
        row, = rows
        self.assertEqual(row["completed_plans_in_request"], "counter")
        self.assertEqual(row["context_revision"], "completed_goals_v1")
        self.assertEqual(json.loads(row["decision_state"]), {"player_pose": "standing"})

    def test_records_raw_rejected_reply_and_local_fallback_lifecycle(self):
        rows = list(analyze([
            event(1, "plan_pool_experiment_loaded"),
            event(2, "plan_pool_arbitration_requested", execution="execute", request_id=1,
                  context_json=json.dumps({"completed_plans": [{"plan_id": 9002, "goal": "counter"}]})),
            event(3, "plan_resumed", plan_id=9001),
            event(4, "plan_pool_arbitration_resolved", mode="llm", dry_run=False, request_id=1,
                  fallback=True, fallback_reason="invalid_response:unknown_plan_id:9002",
                  model_raw=json.dumps({"decisions": [
                      {"plan_id": 9002, "outcome": "resume"}, {"plan_id": 9001, "outcome": "abandon"}
                  ]}), execution_applied=True, applied_resume_plan_id=9001, resume_started=True,
                  plans=[{"plan_id": 9001, "local": "resume", "final": "resume", "source": "local_fallback"}]),
            event(5, "plan_cleared", plan_id=9001, reason="interrupted:end_play"),
        ], "fixture.jsonl"))
        row, = rows
        self.assertEqual(row["raw_outcomes"], "9002:resume;9001:abandon")
        self.assertEqual(row["completed_plans_in_request"], "9002:counter")
        self.assertEqual(row["final_outcomes"], "9001:resume")
        self.assertTrue(row["fallback_applied"])
        self.assertEqual(row["started_plan_id"], 9001)
        self.assertEqual(row["started_by"], "local_fallback")
        self.assertEqual(row["completion_status"], "not_completed")

    def test_reset_and_reused_ids_do_not_create_false_completion(self):
        rows = list(analyze([
            event(1, "plan_pool_experiment_loaded"),
            event(2, "plan_resumed", plan_id=9001),
            event(3, "plan_pool_experiment_resolved", mode="execute", selected_plan_id=9001),
            event(4, "plan_pool_experiment_reset"),
            event(5, "plan_pool_experiment_loaded"),
            event(6, "plan_pool_experiment_resolved", mode="dryrun", selected_plan_id=9001),
            event(7, "plan_resumed", plan_id=9001),
            event(8, "plan_pool_experiment_resolved", mode="execute", selected_plan_id=9001),
            event(9, "plan_completed", plan_id=9001),
        ], "fixture.jsonl"))
        self.assertEqual([row["completion_status"] for row in rows], ["not_observed", "completed"])
        self.assertEqual([row["stage"] for row in rows], [1, 1])
        self.assertEqual([row["completion_seq"] for row in rows], ["", 9])

    def test_neither_valid_keep_nor_stale_recommendation_starts_action(self):
        rows = list(analyze([
            event(1, "plan_pool_experiment_loaded"),
            event(2, "plan_pool_arbitration_resolved", execution="execute", mode="hybrid",
                  fallback=False, execution_applied=True, resume_started=False, applied_resume_plan_id=0),
            event(3, "plan_pool_arbitration_resolved", execution="execute", mode="hybrid",
                  fallback=True, fallback_reason="stale_response:pool_changed", execution_applied=False,
                  final_resume_plan_id=9001, plans=[{"plan_id": 9001, "source": "local_fallback"}]),
        ], "fixture.jsonl"))
        self.assertEqual([row["reply_status"] for row in rows], ["accepted", "stale"])
        self.assertFalse(any(row["fallback_applied"] for row in rows))
        self.assertTrue(all(row["start_status"] == "not_started" for row in rows))
        self.assertEqual(rows[1]["final_resume_id"], 9001)


if __name__ == "__main__":
    unittest.main()
