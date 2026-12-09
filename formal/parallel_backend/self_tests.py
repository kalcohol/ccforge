"""Direct checks that do not depend on exploration."""
import ast
from pathlib import Path
from engine.oracle import check, fixtures
from . import model as m


def under_variant(tree):
    """Yield every node that lies in the body or the else part of an if that tests C.mut or C.control."""
    for node in ast.walk(tree):
        if isinstance(node, ast.If) and any(isinstance(x, ast.Attribute) and isinstance(x.value, ast.Name)
                                            and x.value.id == 'C' and x.attr in ('mut', 'control')
                                            for x in ast.walk(node.test)):
            for child in node.body + node.orelse:
                yield from ast.walk(child)


def run():
    tree = ast.parse(Path(m.__file__).read_text())
    # 1. Oracle state is never assigned under a mutant or control branch (the engine's check) ...
    check(tree, m.PROTECTED)
    fixtures(m.PROTECTED)
    # ... and never written there through its helpers, nor through change()/setattr on a protected field.
    # This is a syntactic guard for direct writes.  It does not prove semantic independence; that
    # rests on the oracle state being derived from events (who dequeued, which exchange won,
    # which fault fired) and never from the implementation's own counters.
    for x in under_variant(tree):
        if isinstance(x, ast.Call) and isinstance(x.func, ast.Name):
            assert x.func.id not in m.ORACLE_HELPERS, (x.func.id, x.lineno)
            if x.func.id == 'change' and len(x.args) > 1 and isinstance(x.args[1], ast.Constant):
                assert x.args[1].value not in m.PROTECTED, (x.args[1].value, x.lineno)
    # The helpers are the only writers of the protected fields outside initial().
    for node in ast.walk(tree):
        if isinstance(node, ast.FunctionDef) and node.name not in m.ORACLE_HELPERS + ('initial',):
            for x in ast.walk(node):
                if isinstance(x, ast.Call) and isinstance(x.func, ast.Name) and x.func.id == 'change' \
                        and len(x.args) > 1 and isinstance(x.args[1], ast.Constant):
                    # cred is sized once, at sizing, to "k unlinked records"
                    assert x.args[1].value not in m.PROTECTED - {'cred'} or node.name == 'cl_step', (node.name, x.lineno)
    from . import tiers
    from .mutants import CATALOG, CONTROLS, failure_manifest
    from .scenarios import SCENARIOS, CONTROL_SCENARIOS
    tasks = tiers.full()
    names = {t['name'] for t in tasks}
    assert len(names) == len(tasks)
    stray = failure_manifest() - names
    assert not stray, sorted(stray)[:5]
    for mid, entry in CATALOG.items():
        assert entry['killer'] in SCENARIOS, mid
    assert {t['mut'] for t in tiers.select('quick') if t['mut']} == set(CATALOG)
    assert {t['control'] for t in tiers.select('quick') if t['control']} == set(CONTROLS)
    assert not set(SCENARIOS) & set(CONTROL_SCENARIOS)
    # 2. A mutant or a control never changes the contract of its input: the same operations,
    # threads, faults and expectation as the scenario it runs on.
    contract = ('ops', 'threads', 'expect', 'workers', 'target', 'prestart', 'faults', 'reenter', 'attempt_wait')
    for t in tasks:
        cfg, base = tiers.configuration(t), m.Cfg(**{k: v for k, v in tiers.ALL[t['scen']].items()
                                                     if k not in ('stale', 'hb', 'heavy')})
        for name in contract:
            assert getattr(cfg, name) == getattr(base, name), (t['name'], name)
        assert cfg.assert_coverage == (not t['mut'] and not (t['control'] and CONTROLS[t['control']]['fail'])), t['name']
    # Every step has a planned fragment or is declared model-only.
    assert set(m.STEPS) == set(m.PLANNED)
    # The same references are seen by the tier runner and the lock checker.
    assert {action for action, step in m.STEPS.items() if ' | ' in step.lines} == m.I1A_SOURCE_STEPS
    assert {action for _, action, ref, _, _ in m.step_table() if ' | ' in ref} == m.I1A_SOURCE_STEPS
    assert all(' | ' in m.PLANNED[action][0] for action in m.I1B_SOURCE_STEPS)
    assert sum(m.STEPS[action].lines.count(' | ') for action in m.I1A_SOURCE_STEPS) == 51
    # 3. The lost-wake invariant fires on the state it names, with no exploration.
    m.configure(m.Cfg(threads=((),), ops=(dict(kind='ordinary'),), workers=2))
    w = m.initial()
    w.queue = ((0, 0),)
    w.parked = (1, 2)
    w.notified = (1,)
    assert any(v.startswith('W1') for v in m.state_violations(w))
    w.notified = (1, 2)
    assert not m.state_violations(w)
    w.notified = ()
    w.owe = (0,)
    assert not m.state_violations(w)
    # The same for a submitter parked on a phase value that has changed.
    w = m.initial()
    w.pwait = ((0, 'A'),)
    assert any(v.startswith('W3') for v in m.state_violations(w))
    w.powe = (1,)
    assert not m.state_violations(w)
    # A terminal without its obligation is rejected.
    m.configure(m.Cfg(threads=((),), ops=(dict(kind='ordinary'),), workers=1))
    w = m.initial()
    w.threads = ((), ())
    assert any(v.startswith('T0') for v in m.terminal_violations(w))
    assert m.tiles([(0, 1), (1, 3)], 0, 3) and not m.tiles([(1, 3)], 0, 3) and not m.tiles([(0, 1), (2, 3)], 0, 3)
    assert m.tiles([], 0, 0) and not m.tiles([], 0, 1)
    classifier()


def classifier():
    """The fair-cycle classifier on hand-built components (review finding 2)."""
    def st(status, free=True, needs=None, pending=True):
        return dict(status=tuple(status), free=free, needs=tuple(needs or (False,) * len(status)), pending=pending)

    # (a) An unnotified sleeper beside an activation that spins: nothing excuses the cycle.
    tag, _, _ = m.classify([st(('run', 'sleep')), st(('run', 'sleep'))], [(0, 'claim'), (0, 'poll')])
    assert tag == 'FAIR', tag
    # (b) A pending acquisition while the mutex is free throughout and nobody else acquires:
    #     A-5 admits it, so the cycle is excluded and is not the contention exception.
    tag, who, _ = m.classify([st(('run', 'acq'), needs=(False, True))] * 2, [(0, 'claim'), (0, 'poll')])
    assert (tag, who) == ('excluded_by_admission', 1), tag
    # (c) A publisher at q_lock while workers keep taking the mutex on an empty queue: the exception.
    cyc = [st(('acq', 'acq'), needs=(True, False)), st(('acq', 'run'), free=False, needs=(True, False)),
           st(('acq', 'run'), free=False, needs=(True, False))]
    tag, who, comp = m.classify(cyc, [(1, 'wake'), (1, 'pred'), (1, 'wait')])
    assert (tag, who, comp) == ('mutex_contention_never_ends', 0, (1,)), (tag, who, comp)
    # (d) The same contention, but the drain does not depend on the starved acquisition: not excused.
    cyc = [dict(s, needs=(False, False)) for s in cyc]
    assert m.classify(cyc, [(1, 'wake'), (1, 'pred'), (1, 'wait')])[0] == 'FAIR'
    # (e) Contention plus a spinning activation in the same component: not excused.
    cyc = [st(('acq', 'acq', 'run'), needs=(True, False, False)), st(('acq', 'run', 'run'), free=False, needs=(True, False, False))]
    assert m.classify(cyc, [(1, 'wake'), (1, 'wait'), (2, 'claim')])[0] == 'FAIR'
    # (f) A runnable thread that never steps (A-1/A-4) and a call that never returns (A-3) exclude.
    assert m.classify([st(('run', 'run'))] * 2, [(0, 'claim')])[0] == 'excluded_by_scheduling'
    assert m.classify([st(('run', 'held'))] * 2, [(0, 'claim')])[0] == 'excluded_by_returns'
    # (g) A mutex held throughout by the spinner: the waiting acquirer is not admitted, nothing excludes.
    assert m.classify([st(('run', 'acq'), free=False, needs=(False, True))] * 2, [(0, 'claim')])[0] == 'FAIR'
