import unittest

from run_formal_batch import command_for, completed_trials


def event(kind, **payload):
    return {"event_type": kind, "payload": payload}


def trial(runtime="Map_RestaurantDemo", source="llm_api", outcome="no_completed_action_to_advance"):
    return [
        event("session_started", map=runtime),
        event("plan_pool_experiment_loaded", formal_replicate=3, scenario_id="supplies_conflict_compare",
              context_note="player: \u8fd9\u6b21\u4e0d\u7528"),
        event("plan_pool_arbitration_requested", execution="execute", mode="hybrid",
              formal_replicate=3, source=source, context_revision="formal_task_facts_v1"),
        event("plan_pool_comparison_finished", scenario_id="supplies_conflict_compare", mode="hybrid",
              result=outcome + "; completed=0; still_suspended=2"),
    ]


class FormalBatchTest(unittest.TestCase):
    def test_command_flags_preserve_existing_console_order(self):
        self.assertEqual(command_for("supplies-cancel", "hybrid", 2, True),
                         "Cafe.PlanPool.Continuity.Compare hybrid supplies cancel formal 2 valid")
        self.assertEqual(command_for("water-defer", "llm", 3, False),
                         "Cafe.PlanPool.Continuity.Compare llm formal 3")

    def test_finished_but_unsuccessful_trial_is_not_retried(self):
        (key, outcome, requests), = completed_trials(trial(), offline=False)
        self.assertEqual(key, ("supplies-cancel", "hybrid", 3))
        self.assertTrue(outcome.startswith("no_completed_action_to_advance"))
        self.assertEqual(requests, 1)

    def test_pie_injected_and_timeout_are_not_live_standalone_results(self):
        for events in (trial(runtime="UEDPIE_0_Map_RestaurantDemo"), trial(source="injected:valid"),
                       trial(outcome="checkpoint_timeout"), trial()[:-1]):
            self.assertEqual(list(completed_trials(events, offline=False)), [])
        self.assertEqual(len(list(completed_trials(trial(source="injected:valid"), offline=True))), 1)
