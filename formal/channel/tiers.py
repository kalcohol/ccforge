"""Bound the positive and negative searches before running the oracle."""
from types import SimpleNamespace

from .scenarios import QUICK, SCENARIOS


def case(scenario, mut="", control=""):
    return dict(name=(mut or control or "base") + "." + scenario, scenario=scenario,
                mut=mut, control=control, model="sc", stop=bool(mut or control), max=50000)


def negatives():
    return [
        case("unlink_tail", mut="stale_tail"),
        case("unlink_middle", mut="lose_suffix"),
        case("writers", mut="last_writer"),
        case("readers", mut="last_reader"),
        case("buffered", mut="omit_promotion"),
        case("close_resident", mut="prepend_promotion"),
        case("buffered", mut="reverse_pair"),
        case("drain", mut="discard_on_close"),
        case("discard", mut="keep_on_stop"),
        case("race_read", mut="ignore_ready"),
        case("try_pair", mut="early_return"),
        case("cancel_recv", mut="stop_after_claim"),
        case("cancel_send", mut="ignore_removal"),
        case("cancel_send", mut="skip_recheck"),
        case("stop_nested", mut="dispatch_locked"),
        case("promote_error", mut="swallow_error"),
        case("gap", mut="bypass"),
        case("try_buffer", mut="consume_rejected"),
        case("close_nested", control="drop_completion"),
        case("rendezvous", control="duplicate"),
        case("writers", control="change_value"),
        case("rendezvous", control="stall"),
    ]


def select(tier):
    return [case(name) for name in (QUICK if tier == "quick" else SCENARIOS)] + negatives()


def identity(task):
    return dict(scenario=task["scenario"], script=vars(SCENARIOS[task["scenario"]]),
                mut=task["mut"], control=task["control"], model=task["model"])


def configuration(task):
    script = SCENARIOS[task["scenario"]]
    return SimpleNamespace(**task, **vars(script), programs=tuple(tuple(row.split()) for row in script.actors))
