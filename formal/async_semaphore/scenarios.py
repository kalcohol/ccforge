"""A prefix finishes before the other actors start. Bodies execute inside delivery."""
from dataclasses import dataclass


@dataclass(frozen=True)
class Script:
    limit: int
    weights: tuple  # A, B, C, ...
    prefix: str
    required: tuple
    actors: tuple = ()
    on_value: tuple = ()  # (receiver, commands)
    on_stop: tuple = ()
    fail: str = ""


# A permit can be retained, explicitly returned or returned by scope exit.
# For the auto-returning callbacks in the races, model that final release.
BC = (("B", "-B"), ("C", "-C"))
REENTRY = "+D +A +B +C -D"
SCENARIOS = {
    "weighted": Script(3, (2, 3, 1), "+A +B +C -A -B -C", ("head_blocks_smaller",)),
    "middle": Script(1, (1, 1, 1, 1), "+A +B +C +D !C -A -B -D", ("cancel_middle", "reset_self")),
    "tail": Script(2, (2, 2, 1, 1), "+A +B +C !C +D -A -B -D", ("cancel_tail",)),
    "cancel_head": Script(3, (2, 3, 1), "+A +B +C !B -C -A", ("cancel_head", "priority")),
    "pre": Script(1, (1, 1), "!A +A +B -B", ("pre_requested", "cancel_initial")),
    "closed": Script(2, (1, 2, 1), "+A +B close +C close -A", ()),
    "return_first": Script(3, (2, 3, 1, 3), REENTRY + " -B -C", ("reentrant",), on_value=(("A", "-A"),)),
    "return_cancel": Script(3, (2, 3, 1, 3), REENTRY + " -C", ("reentrant", "priority"),
                            on_value=(("A", "-A !B"),)),
    "cancel_return": Script(3, (2, 3, 1, 3), REENTRY + " -C", ("reentrant", "priority"),
                            on_value=(("A", "!B -A"),)),
    "nested_stops": Script(1, (1, 1, 1, 1), "+A +B +C +D !B -A", ("reentrant", "priority"),
                           on_stop=(("B", "!D close"),)),
    "nested_submit": Script(3, (1, 3, 1), "+A -A", ("reentrant", "head_blocks_smaller"),
                            on_value=(("A", "+B +C"),) + BC),
    "stop_order": Script(1, (1, 1, 1, 1), "+A", ("reentrant", "queued_stops", "priority"),
                         on_value=(("A", "+B +C +D !C !B -A"), ("D", "-D"))),
    "move": Script(3, (1, 2, 2), "+A +B +C A>A A>B -A -B -B -C",
                   ("overwrite", "self_move", "empty_release")),
    "handoff": Script(2, (2, 1), "+A +B A>X -A -X -B", ("empty_release",)),
    "arm": Script(1, (1,), "", ("signal_during_start", "cancel_initial", "cancel_after_claim",
                                 "wait_foreign", "signal_after_reset"),
                  ("+A", "!A"), (("A", "-A"),)),
    "race": Script(3, (2, 3, 1), "+A +B +C", ("cancel_after_claim", "wait_foreign", "reset_self"),
                   ("-A", "!B"), BC),
    "from_start": Script(3, (2, 3, 1), "+A", ("cancel_initial", "wait_foreign"),
                         ("+B +C", "-A", "!B"), BC),
    "race_close": Script(3, (2, 3, 1), "+A +B +C", ("concurrent", "close_after_grant"),
                         ("-A", "!B", "close"), BC),
    "start_close": Script(3, (2, 3, 1), "+A", ("pre_requested", "wait_foreign", "head_blocks_smaller"),
                          ("+B +C", "-A", "!B", "close"), BC),
    "two_stops": Script(1, (1, 1, 1, 1), "+A +B +C +D", ("two_callbacks", "cancel_middle"),
                        ("!B", "!C", "-A"), BC + (("D", "-D"),)),
    "two_returns": Script(3, (1, 2, 3, 1), "+A +B +C +D", ("head_blocks_smaller", "concurrent"),
                          ("-A", "-B", "!D"), (("C", "-C"), ("D", "-D"))),
    "move_close": Script(3, (1, 2, 3, 1), "+A +B +C +D", ("overwrite", "close_after_grant"),
                         ("A>B -A -B", "close", "!C"), (("C", "-C"), ("D", "-D"))),
    "two_starts": Script(2, (1, 2), "", ("concurrent", "pre_requested", "two_callbacks"),
                         ("+A", "+B", "!A", "!B"), (("A", "-A"), ("B", "-B"))),
    "stop_error": Script(1, (1, 1), "close", ("error_overlap",), ("+A", "+B"), fail="B"),
    "start_error": Script(1, (1, 1), "", ("error_overlap",), ("+A", "+B"), (("A", "-A"),), fail="B"),
}

QUICK = ("weighted", "middle", "pre", "return_cancel", "move", "arm", "race_close", "start_error")

# These are receiver-entry sequences, fixed independently of the generated TSV.
# The three reentrant returns start from a full permit D with A, B, C queued.
ORDERS = {
    "weighted": {"A+B+C+"},
    "middle": {"A+C-B+D+"},
    "tail": {"A+C-B+D+"},
    "cancel_head": {"A+B-C+"},
    "pre": {"A-B+"},
    "closed": {"A+B-C-"},
    "return_first": {"D+A+B+C+"},
    "return_cancel": {"D+A+B-C+"},
    "cancel_return": {"D+A+B-C+"},
    "nested_stops": {"A+B-D-C-"},
    "nested_submit": {"A+B+C+"},
    "stop_order": {"A+C-B-D+"},
    "move": {"A+B+C+"},
    "handoff": {"A+B+"},
    "arm": {"A+", "A-"},
    "race": {"A+B+C+", "A+B-C+"},
    "from_start": {"A+B+C+", "A+B-C+"},
    "race_close": {"A+B+C+", "A+B-C+", "A+B+C-", "A+B-C-"},
    "start_close": {"A+B+C+", "A+B-C+", "A+B+C-", "A+B-C-"},
    # C can precede B only by cancellation. D cannot pass either.
    "two_stops": {"A+B+C+D+", "A+B+C-D+", "A+B-C+D+", "A+B-C-D+", "A+C-B+D+", "A+C-B-D+"},
    "two_returns": {"A+B+C+D+", "A+B+C+D-", "A+B+D-C+"},
    "move_close": {"A+B+C+D+", "A+B+C+D-", "A+B+C-D+", "A+B+C-D-"},
    "two_starts": {"A+B+", "A+B-", "A-B+", "A-B-", "B+A+", "B+A-", "B-A+", "B-A-"},
    "stop_error": {"A-B!", "B!A-"},
    "start_error": {"A+B!", "B!A+"},
}
