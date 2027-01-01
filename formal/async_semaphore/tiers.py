"""Explicit bounded scripts and sensitivity controls."""
from types import SimpleNamespace

from .scenarios import SCENARIOS, QUICK


def case(scenario, mut="", control=""):
    return dict(name=(mut or control or "base") + "." + scenario, scenario=scenario,
                mut=mut, control=control, model="sc", stop=bool(mut or control), max=50000)


def negatives():
    return [
        case("weighted", mut="lose_waiter"),
        case("middle", mut="stale_prev"),
        case("tail", mut="stale_tail"),
        case("weighted", mut="bypass"),
        case("closed", mut="grant_closed"),
        case("pre", mut="forget_pre"),
        case("cancel_head", mut="lose_stop"),
        case("nested_stops", mut="pending_first"),
        case("arm", mut="revoke"),
        case("weighted", mut="free_grant"),
        case("weighted", mut="double_credit"),
        case("move", mut="copy_owner"),
        case("return_first", mut="clear_guard"),
        case("return_first", mut="stop_early"),
        case("weighted", mut="keep_lock"),
        case("arm", mut="ignore_wait"),
        case("weighted", control="omit"),
        case("weighted", control="repeat"),
        case("weighted", control="substitute"),
        case("weighted", control="stall"),
        case("start_error", control="repeat_error"),
    ]


def select(tier):
    return [case(name) for name in (QUICK if tier == "quick" else SCENARIOS)] + negatives()


def identity(task):
    return dict(scenario=task["scenario"], script=vars(SCENARIOS[task["scenario"]]),
                mut=task["mut"], control=task["control"], model=task["model"])


def configuration(task):
    script = SCENARIOS[task["scenario"]]
    weight = {chr(65+i): w for i, w in enumerate(script.weights)}
    programs = tuple(tuple(row.split()) for row in (script.prefix,) + script.actors)
    bodies = {(name, status): tuple(actions.split())
              for status, rows in (("value", script.on_value), ("stop", script.on_stop))
              for name, actions in rows}
    return SimpleNamespace(**task, **vars(script), programs=programs, weight=weight, bodies=bodies)
