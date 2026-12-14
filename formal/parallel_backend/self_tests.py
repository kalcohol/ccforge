"""Direct checks that do not depend on exploration."""
import ast
from pathlib import Path
from types import SimpleNamespace as S
from engine.oracle import check, fixtures
from . import model as m
from . import source_pins


def under_variant(tree):
    """Yield every node that lies in the body or the else part of an if that tests C.mut or C.control."""
    for node in ast.walk(tree):
        if isinstance(node, ast.If) and any(isinstance(x, ast.Attribute) and isinstance(x.value, ast.Name)
                                            and x.value.id == 'C' and x.attr in ('mut', 'control')
                                            for x in ast.walk(node.test)):
            for child in node.body + node.orelse:
                yield from ast.walk(child)


def reached_call_edges(tiers):
    def start(scen):
        cfg = tiers.configuration(tiers.task(scen))
        cfg.fair = False
        m.configure(cfg)
        return m.initial()

    def take(w, action):
        assert not w.errors, w.errors
        (t, op), after = m.moves(w)[0]
        assert t == 0 and op[0] == action, (action, t, op)
        return after

    w = start('m04_reenter_block')
    for action in ('submit', 'ph_load', 'elect', 'mark_set', 'sample_T'):
        w = take(w, action)
    entered = take(w, 'alloc_block')
    assert entered.inv[0][-1][1] == 'block' and entered.pol == ('T', 'block')
    assert m.call_executed('alloc_block', w, entered)
    w = entered
    while w.threads[0][0][0] != 'alloc_block':
        w = take(w, w.threads[0][0][0])
    resumed = take(w, 'alloc_block')
    assert resumed.inv[0][-1][1] == '' and resumed.pol == entered.pol
    assert not m.call_executed('alloc_block', w, resumed)
    assert 'block' in resumed.boot and not resumed.errors

    w = start('m04_slot0_transient_same')
    retained = []
    while len(retained) < len(m.RETAINED_CALLS):
        action = w.threads[0][0][0]
        after = take(w, action)
        if action in m.RETAINED_CALLS:
            if w.attempts == 1:
                assert m.call_executed(action, w, after), action
            else:
                assert not m.call_executed(action, w, after), action
                retained.append(action)
        w = after
    assert tuple(retained) == m.RETAINED_CALLS


def run():
    source_pins.self_test()
    tree = ast.parse(Path(m.__file__).read_text())
    functions = {n.name: n for n in tree.body if isinstance(n, ast.FunctionDef)}
    unchanged = S(pol=('T',))
    empty = S(pol=())
    grown = S(pol=('x',))
    for action in m.RETAINED_CALLS:
        assert action in m.FOREIGN
        assert not m.call_executed(action, unchanged, unchanged)
        assert m.call_executed(action, empty, grown)
        branch, = (n for n in ast.walk(functions['step_start']) if isinstance(n, ast.If)
                   and ast.dump(n.test) == ast.dump(ast.parse('a == %r' % action, mode='eval').body))
        assert any(isinstance(x, ast.Call) and isinstance(x.func, ast.Name) and x.func.id == 'policy_call'
                   for n in branch.body for x in ast.walk(n)), action
    assert m.call_executed('poll', unchanged, unchanged)
    assert not m.call_executed('pred', empty, grown)

    # Any new enabledness test on an action must classify its wait object.
    for node in ast.walk(functions['enabled']):
        if not isinstance(node, ast.Compare):
            continue
        operands = (node.left, *node.comparators)
        if any(isinstance(x, ast.Name) and x.id == 'a' for x in operands):
            actions = {x.value for op in operands for x in ast.walk(op)
                       if isinstance(x, ast.Constant) and isinstance(x.value, str)}
            assert actions <= m.WAIT_OBJECT.keys(), actions - m.WAIT_OBJECT.keys()
    for name in ('state_violations', 'invocation_wait', 'step_worker', 'terminal_violations', 'execute'):
        assert not any(isinstance(x, ast.Constant) and x.value == 'ret'
                       for x in ast.walk(functions[name])), name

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
                if (isinstance(x, ast.Call) and isinstance(x.func, ast.Attribute) and x.func.attr == 'access'
                        and len(x.args) > 2 and isinstance(x.args[2], ast.Constant) and x.args[2].value == 'queue'):
                    assert node.name == 'queue_access', (node.name, x.lineno)
                if isinstance(x, ast.Call) and isinstance(x.func, ast.Name) and x.func.id == 'change' \
                        and len(x.args) > 1 and isinstance(x.args[1], ast.Constant):
                    # cred is sized once, at sizing, to "k unlinked records"
                    assert x.args[1].value not in m.PROTECTED - {'cred'} or node.name == 'cl_step', (node.name, x.lineno)
    # The worker's steps reach the cursor, the credit count, the stop state and the stopped mark only
    # through the helpers that judge the activation's own duties (I1a-M2): no direct name, no direct
    # race record.  A mutant that adds such an access has to use the helper and is judged by it.
    worker = next(n for n in tree.body if isinstance(n, ast.FunctionDef) and n.name == 'step_worker')
    for x in ast.walk(worker):
        assert not (isinstance(x, ast.Name) and x.id in ('o_cursor', 'o_credit', 'o_stop', 'PHASE', 'MARK')), (x.id, x.lineno)
        assert not (isinstance(x, ast.Attribute) and x.attr in ('W', 'wpriv', 'slots')), (x.attr, x.lineno)
        assert not (isinstance(x, ast.Constant) and isinstance(x.value, str) and x.value.startswith('mark.')), x.lineno
        assert not (isinstance(x, ast.Attribute) and x.attr == 'hist'), ('step_worker reads an atomic history directly', x.lineno)
    from . import tiers
    reached_call_edges(tiers)
    drain_checks(tiers)
    historical_patches()
    from .mutants import CATALOG, CONTROLS, failure_manifest
    from .scenarios import SCENARIOS, CONTROL_SCENARIOS
    tasks = tiers.full()
    base_sc = [t for t in tasks if not t['mut'] and not t['control'] and t['model'] == 'sc']
    assert len(base_sc) == 80
    assert sum(tiers.configuration(t).fair for t in base_sc) == 55
    assert sum(s.get('drain') is False for s in SCENARIOS.values()) == 25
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
    contract = ('ops', 'threads', 'expect', 'workers', 'target', 'prestart', 'faults', 'reenter', 'attempt_wait', 'ident')
    for t in tasks:
        cfg, base = tiers.configuration(t), m.Cfg(**{k: v for k, v in tiers.ALL[t['scen']].items()
                                                     if k not in tiers.FLAGS})
        for name in contract:
            assert getattr(cfg, name) == getattr(base, name), (t['name'], name)
        assert cfg.assert_coverage == (not t['mut'] and not (t['control'] and CONTROLS[t['control']]['fail'])), t['name']
    # Every step has a planned fragment or is declared model-only.
    assert set(m.STEPS) == set(m.PLANNED)
    assert not m.I1A_SOURCE_STEPS & m.I1B_SOURCE_STEPS
    assert m.I1B_SOURCE_STEPS == {'rdcur', 'claim', 'exec', 'cancel', 'cancel_cas'}
    assert len(m.SOURCE_STEPS) == 47
    assert sum(m.PLANNED[action][0].count(' | ') for action in m.SOURCE_STEPS) == 63
    if m.SOURCE_LOCKED:
        assert {action for action, step in m.STEPS.items() if ' | ' in step.lines} == m.SOURCE_STEPS
        assert {action for _, action, ref, _, _ in m.step_table() if ' | ' in ref} == m.SOURCE_STEPS
        assert sum(m.STEPS[action].lines.count(' | ') for action in m.SOURCE_STEPS) == 63
    else:
        assert not any(' | ' in step.lines for step in m.STEPS.values())
    # M1 and N3 fire on the end state they name, with no exploration.
    m.configure(m.Cfg(threads=((),), ops=(dict(kind='ordinary'),), workers=1))
    w = m.initial()
    w.threads = ((), ())
    w.terminals = ((0, 'value', 1),)
    m.att_new(w, 0, 0)
    m.att_stage(w, 0, 0, 1, 'phase store', 'I')
    m.att_stage(w, 0, 1, 2, 'notify')
    assert any(v.startswith('N3') for v in m.terminal_violations(w))
    m.mem.publish(w, 0, m.MARK(), 0, 'relaxed')
    assert any(v.startswith('M1') for v in m.terminal_violations(w))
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
    # Rights are keyed by the activation, not by the thread: a thread that holds record 1 has no
    # right through record 0, and the final right ends at terminal entry.
    m.configure(m.Cfg(threads=((),), ops=(dict(kind='unchunked', n=2),), workers=2))
    w = m.initial()
    w.cred = ((m.RELEASED, 1),)
    assert m.block_right(w, 1, 0, 1) and not m.block_right(w, 1, 0, 0) and not m.block_right(w, 2, 0, 1)
    w.cred = ((m.RELEASED, m.RELEASED),)
    w.fin = ((1, 1),)
    assert m.block_right(w, 1, 0, 1) and not m.block_right(w, 1, 0, 0)
    w.fin = (m.NOBODY,)
    assert not m.block_right(w, 1, 0, 1)
    # The per-owner order: a compare-and-clear before the notify is rejected even with no waiter.
    w = m.initial()
    m.att_new(w, 0, 0)
    m.att_stage(w, 0, 0, 1, 'phase store', 'I')
    m.att_stage(w, 0, 2, 3, 'compare-and-clear')
    assert any(v.startswith('N1') for v in w.errors)
    round2()
    classifier()


def historical_patches():
    """O-M2-PATCHES. Run this function alone from the repository root with
    PYTHONPATH=formal python3 -B -c 'from parallel_backend.self_tests import historical_patches; historical_patches()'
    The ports match the two original edits, including item 19's exception continuation.
    """
    from engine.runner import worker
    from . import tiers

    def killed(scenario, mutant, category):
        task = tiers.task(scenario, mut=mutant)
        row = worker((task, None, m.__package__))
        assert row['complete'] and any(v['category'].startswith(category + ':') for v in row['violations'])

    # Item 19 moves the allocation before the target sample. If allocation throws, the
    # sample and every remaining construction step are abandoned before reporting error.
    killed('m04_block_transient', 'slot_block_allocated_before_T', 'S7')
    assert m.attempt_plan(0) == (('mark_set', 0), ('alloc_block', 0), ('sample_T', 0),
                                 ('make_core', 0), ('launch', 0, 0))
    w = m.initial()
    for name in ('submit', 'ph_load', 'elect', 'mark_set', 'alloc_block'):
        ((_, action), w), = m.moves(w)
        assert action[0] == name
    assert [op[0] for op in w.threads[0]] == ['pub_idle', 'ph_notify', 'mark_clear', 'terminal']

    # Item 24 defers the claim-free stop mark to the cleanup branch of the decrement.
    killed('m03_ord_stop_w1', 'cf_mark_after_own_retire', 'PQ4')
    w = m.initial()
    m.polled(w, 0, ('poll', 0, 0, 'cf'), True)
    assert w.threads[0][0] == ('retire', 0, 0, 'act', 'mark')


def drain_checks(tiers):
    """High 14: the two weak callers can stutter fairly only by taking turns."""
    from engine.runner import worker
    from .drain_inventory import inventory
    task = tiers.task('m04_weak_two_t2', mut='weak_election_stutter')
    row = worker((task, None, m.__package__))
    assert inventory([row], [task])['mutant', 'sc']['stutter_fair'] == 1
    saved, = [tag.split('; replay=', 1)[1] for tag in row['coverage'] if tag.startswith('fair.witness.FAIR:')]
    assert m.replay_saved(saved)
    _, walk = ast.literal_eval(saved)
    assert len(walk) == 2 and {t for t, _, _, _ in walk} == {0, 1}
    passed = dict(row, violations=[], acyclic=True)
    assert inventory([passed], [task])['mutant', 'sc']['acyclic_pass'] == 1
    for rows in ([], [passed, passed], [dict(row, coverage=[])], [dict(passed, acyclic=False)],
                 [dict(passed, acyclic=None)], [dict(passed, complete=False)]):
        try:
            inventory(rows, [task])
        except ValueError:
            pass
        else:
            raise AssertionError('invalid drain inventory accepted')


def round2():
    """Direct checks for the fixes of review round 1 of the I1a update."""
    assert {'owe', 'powe'} <= m.PROTECTED
    # Finding 1: the final right authorizes the cleanup, not a query.
    m.configure(m.Cfg(threads=((),), ops=(dict(kind='ordinary'),), workers=1))
    w = m.initial()
    w.cred = ((1,),)
    m.poll_credit(w, 1, 0, 0)
    assert not w.errors
    w.cred = ((m.RELEASED,),)
    w.fin = ((1, 0),)
    assert m.block_right(w, 1, 0, 0)
    m.poll_credit(w, 1, 0, 0)
    assert [e[:2] for e in w.errors] == ['H3']
    # Finding 3: W4 reads the fault executed on the attempt that stored READY, not the fault table.
    m.configure(m.Cfg(threads=((),), ops=(dict(kind='ordinary'),), workers=2, prestart=False,
                      faults=((1, 'detach.0'), (1, 'launch.1'))))
    w = m.initial()
    m.att_new(w, 0, 0)
    w.attempts = 1
    w.slots = (0,)
    w.W = 1
    m.att_stage(w, 0, 0, 1, 'phase store', 'R')
    m.mem.publish(w, 0, m.PHASE, 'R', 'release')
    assert m.fault(w, 'launch.1') and any(v.startswith('W4') for v in m.state_violations(w))
    w = m.initial()
    m.att_new(w, 0, 0)
    m.att_fault(w, 0, 'launch.1')
    w.slots = (0,)
    w.W = 1
    w.pol = ('launch.0', 'launch.1')
    m.att_stage(w, 0, 0, 1, 'phase store', 'R')
    m.mem.publish(w, 0, m.PHASE, 'R', 'release')
    assert not any(v.startswith('W4') for v in m.state_violations(w))
    # I1a-M2, phase selection as a total function of the executed fault and the constructed slots.
    def selected(fault, phase, W, slots, calls=None):
        w = m.initial()
        m.att_new(w, 0, 0)
        if fault:
            m.att_fault(w, 0, fault)
        made = {'': 2, 'launch.0': 1, 'launch.1': 2}.get(fault, 0) if calls is None else calls
        w.pol = tuple('launch.%d' % x for x in range(made))
        m.att_stage(w, 0, 0, 1, 'phase store', phase)
        w.W, w.slots = W, slots
        m.mem.publish(w, 0, m.PHASE, phase, 'release')
        return not any(v.startswith('W4') for v in m.state_violations(w))
    assert selected('', 'R', 2, (0, 1)) and selected('launch.1', 'R', 1, (0,)) and selected('launch.0', 'I', 0, ())
    assert selected('block', 'I', 0, ()) and selected('core', 'I', 0, ())
    assert not selected('launch.0', 'R', 0, ())          # READY(0) after a slot-0 throw
    assert not selected('launch.1', 'I', 0, (0,))        # IDLE after a positive-slot throw
    assert not selected('', 'I', 0, ()) and not selected('', 'R', 1, (0,)) and not selected('launch.1', 'R', 2, (0, 1))
    assert not selected('block', 'R', 2, (0, 1)) and not selected('launch.1', 'R', 1, (1,))
    # T8-58: launcher calls made = i + 1 for a failure at slot i, T on success, none after a block or core failure
    assert not selected('launch.1', 'R', 1, (0,), 3) and not selected('launch.0', 'I', 0, (), 2)
    assert not selected('', 'R', 2, (0, 1), 3) and not selected('block', 'I', 0, (), 1)
    # The start duties at the calls of the attempt.
    def calls(script, mark=True, fault=''):
        w = m.initial()
        m.att_new(w, 0, 0)
        if mark:
            m.mem.publish(w, 0, m.MARK(), m.ident(0), 'relaxed')
        for name in script:
            if name.startswith('+'):
                w.boot += (name[1:],)
            elif name.startswith('!'):
                m.att_fault(w, 0, name[1:])
            elif name.startswith('='):
                w.slots += (int(name[1:]),)
            else:
                m.policy_call(w, 0, name)
        return sorted({e.split(':')[0] for e in w.errors}), len(w.errors)
    good = ('T', 'block', '+block', 'core', '+core', 'launch.0', '=0', 'detach.0', 'launch.1')
    assert calls(good) == ([], 0)
    assert calls(good[:5] + ('detach.0',))[0] == ['S10']
    assert calls(good[:6] + ('!launch.0', 'detach.0'))[0] == ['S10']
    assert calls(good[:7] + ('detach.1',))[0] == ['S10']
    assert calls(good[:7] + ('launch.1',))[0] == ['S10']
    assert calls(good[:8] + ('detach.0',))[0] == ['S10', 'S7']
    assert calls(good, mark=False)[0] == ['S7']                                     # no attempting mark
    assert calls(('T',), mark=False) == (['S7'], 1)                                 # the hc sample is a step of the attempt
    assert calls(('block',)) == (['S7'], 1) and calls(('T', 'T')) == (['S7'], 2)    # before T; T again
    assert calls(('T', 'core')) == (['S7'], 1)                                      # core before the block
    assert calls(('T', 'block', '+block', 'core', '+core', 'launch.0', 'launch.0')) == (['S7'], 1)   # retried
    assert calls(('T', 'block', '+block', 'core', '+core', 'launch.0', '!launch.0', 'launch.1'))[0] == ['S7']
    assert calls(('T', 'block', '+block', 'core', '+core', 'launch.1')) == (['S7'], 1)               # slot order
    # I1a-M2 (probe, other rows): first in first out, spill counts, the lock state of every step, worker entry.
    m.configure(m.Cfg(threads=((),), ops=(dict(kind='ordinary'), dict(kind='ordinary', span='short')), workers=1))
    cats = lambda w: sorted({e.split(':')[0] for e in w.errors})
    w = m.initial()
    w.queue = ((0, 0),)
    m.fifo_link(w, 0, 0, 1)
    w.queue = ((1, 0), (0, 0))                       # linked at the head
    m.fifo_link(w, 1, 0, 1)
    assert cats(w) == ['Q2']
    w = m.initial()
    w.queue = ((0, 0),)
    m.fifo_link(w, 0, 0, 1)
    w.queue = ((0, 0), (1, 0))
    m.fifo_link(w, 1, 0, 1)
    m.fifo_take(w, 1, 0)                             # taken from the tail
    assert cats(w) == ['Q2'] and w.fifo == ((0, 0),)
    w = m.initial()
    w.queue = ((0, 0),)
    m.fifo_link(w, 0, 0, 1)
    w.queue = ((0, 0), (1, 0))
    m.fifo_link(w, 1, 0, 1)
    m.fifo_take(w, 0, 0)
    m.fifo_take(w, 1, 0)
    assert cats(w) == [] and w.fifo == ()
    # The order within the batch is the actual appended order. Neither the existing
    # prefix nor the membership of the new batch may change.
    w = m.initial()
    w.queue = ((0, 0),)
    m.fifo_link(w, 0, 0, 1)
    w.queue += ((1, 1), (1, 0))
    m.fifo_link(w, 1, 0, 2)
    assert not w.errors and w.fifo == w.queue
    m.fifo_take(w, 0, 0)
    m.fifo_take(w, 1, 1)
    m.fifo_take(w, 1, 0)
    assert not w.errors and not w.fifo
    for batch in (((0, 0),), ((0, 0), (0, 0)), ((1, 0), (0, 0))):
        w = m.initial()
        w.queue = batch
        m.fifo_link(w, 0, 0, 2)
        assert cats(w) == ['Q2']
    w = m.initial()
    m.spill_enter(w, 1)
    m.spill_return(w, 1, True)
    assert not w.errors and w.allocation[1] == 'threw' and w.spl[1] == (0, 0)
    m.spill_enter(w, 1)
    assert cats(w) == ['R7']
    w = m.initial()
    m.spill_return(w, 1, False)
    assert cats(w) == ['R7']
    w = m.initial()
    m.queue_test(w, 1)
    assert cats(w) == ['L4']
    w = m.initial()
    m.lock(w, 1)
    m.queue_test(w, 1)
    assert not w.errors and w.predicate
    m.unlock(w, 1)
    m.lock(w, 1)
    m.execute(w, 1, ('wait',))
    assert cats(w) == ['L4']
    w = m.initial()
    m.spill_alloc(w, 0)                              # an allocation on a fit
    assert cats(w) == ['R6']
    w = m.initial()
    m.spill_alloc(w, 1)
    m.spill_free(w, 1)
    assert cats(w) == [] and w.spl[1] == (1, 1)
    m.spill_free(w, 1)
    assert cats(w) == ['R6']
    w = m.initial()
    m.spill_alloc(w, 1)
    m.spill_alloc(w, 1)                              # twice
    assert cats(w) == ['R6']
    w = m.initial()
    m.spill_free(w, 1)                               # nothing allocated
    assert cats(w) == ['R6']
    # every step outside the whitelist is rejected under the queue mutex, whatever it is
    for action in sorted(set(m.STEPS) - set(m.UNDER_MUTEX)):
        w = m.initial()
        w.owner = 0
        try:
            m.execute(w, 0, (action, 0, 0, 0, 0, 0), 0)
        except Exception:
            pass
        assert any(e.startswith('L2') for e in w.errors), action
    assert set(m.UNDER_MUTEX) <= set(m.STEPS)
    # the queue mutex is taken by a publishing invocation only to link its own records
    w = m.initial()
    m.change(w, 'threads', 0, (('q_unlock', 0),))
    m.execute(w, 0, ('q_lock', 0), 0)
    assert cats(w) == ['L3']
    w = m.initial()
    m.change(w, 'threads', 0, (('link', 0, 0, 1),))
    m.execute(w, 0, ('q_lock', 0), 0)
    assert cats(w) == []
    # worker entry and the queue loop: no start state, no phase
    m.STEPPER = 'step_worker'
    w = m.initial()
    m.boot(w, 0, 'entry.0')
    assert cats(w) == []
    m.boot(w, 0, 'core')
    m.phase_read(w, 0, None)
    assert [e[:2] for e in w.errors] == ['S9', 'S9']
    m.STEPPER = ''
    w = m.initial()
    m.boot(w, 0, 'core')
    m.phase_read(w, 0, None)
    assert cats(w) == []
    # I1a-M2, poll accounting: the count itself is judged.
    def queries(kind, script):
        m.configure(m.Cfg(threads=((),), ops=(dict(kind=kind, n=2, token='live'),), workers=1))
        w = m.initial()
        m.pq_open(w, 0, 1)
        def answer(seen):
            m.sampled(w, 0, 0, seen)
            m.query_done(w, 0, 0, 0, seen)
        for step in script:
            {'e': lambda: m.query_enter(w, 0, 0), 'd': lambda: answer(False),
             'D': lambda: answer(True), 's': lambda: m.query_settled(w, 0, 0),
             'r': lambda: m.query_act(w, 0, 0, False, 'a cursor read', True),
             'c': lambda: m.query_act(w, 0, 0, True, 'a cancel', True),
             'b': lambda: m.query_act(w, 0, 0, False, 'a cursor read', False),
             'C': lambda: m.query_act(w, 0, 0, True, 'a cancel', False),
             'l': lambda: m.loop_step(w, 0, 0, 'claim', 'poll'),
             'w': lambda: m.loop_step(w, 0, 0, 'claim', 'exec'),
             'x': lambda: m.loop_step(w, 0, 0, 'exec', 'exec_ret'),
             'X': lambda: m.loop_step(w, 0, 0, 'exec_ret', 'poll'),
             'f': lambda: m.loop_step(w, 0, 0, 'cancel_cas', 'cancel_cas'),
             'n': lambda: m.loop_step(w, 0, 0, 'cancel_cas', 'retire'),
             'm': lambda: m.loop_step(w, 0, 0, 'cancel_cas', 'mark'),
             'M': lambda: m.loop_step(w, 0, 0, 'mark', 'retire')}[step]()
        return [e[:3] for e in w.errors]
    assert queries('ordinary', 'eds') == []
    for kind in ('chunked', 'unchunked'):
        for steps in ('edbledrs', 'edbwxXeDcs', 'eDCfns', 'eDCfmMs'):
            assert queries(kind, steps) == [], steps
        for steps in ('edre', 'eDce', 'eDCne', 'eDCfe', 'eDCme', 'eDCmMe', 'edbs', 'edbls',
                      'edbwe', 'edbwxe', 'edbwxXs', 'eDCs', 'eDCfs', 'eDCms'):
            assert queries(kind, steps) == ['PQ7'], steps
    assert queries('ordinary', 'eded') == ['PQ1'] and queries('ordinary', 's') == ['PQ2'] and queries('unchunked', 's') == ['PQ2']
    assert queries('ordinary', 'es') == ['PQ3', 'PQ2'] and queries('unchunked', 'ee') == ['PQ3', 'PQ1']
    # bulk: a discarded query, a cursor read with no fresh query, a cancel on "no stop", a read on
    # "stop", and a retirement that ignores its last result
    assert queries('unchunked', 'eded') == ['PQ1'] and queries('unchunked', 'edrr') == ['PQ5'] and queries('unchunked', 'r') == ['PQ5']
    # I1a-M2, the activation's own duties, each judged where it is done and without the rights.
    def duty(kind, script, token='none'):
        m.configure(m.Cfg(threads=((),), ops=(dict(kind=kind, n=2, token=token),), workers=1))
        w = m.initial()
        m.pq_open(w, 0, 1)
        m.change(w, 'cred', 0, (0,))                 # thread 0 holds the live credit of record 0
        m.opset(w, 0, m.K_, 1)
        m.opset(w, 0, m.LK_, 1)
        for step in script:
            step(w)
        return sorted({e.split(':')[0] for e in w.errors})
    rel = lambda rmw, order, old: (lambda w: (m.release_form(w, 0, 0, 0, rmw, order, old), m.cred_put(w, 0, 0, m.RELEASED)))
    fin = lambda w: m.final_by_return(w, 0, 0, 'the cleanup')
    assert duty('ordinary', [rel(True, 'acq_rel', 1), fin]) == []
    assert duty('ordinary', [rel(False, 'relaxed', 1), fin]) == ['OD3', 'OD4']       # a store, no returned value
    assert duty('ordinary', [rel(True, 'release', 1)]) == ['OD3'] and duty('ordinary', [rel(True, 'relaxed', 1)]) == ['OD3']
    assert duty('unchunked', [rel(True, 'acq_rel', 2), fin]) == ['OD4'] and duty('ordinary', [fin]) == ['OD4']
    mark = lambda w: m.touch_mark(w, 0, 0, True)
    assert duty('ordinary', [mark]) == [] and duty('ordinary', [rel(True, 'acq_rel', 1), mark]) == ['OD1']
    for access in (lambda w: m.cursor_load(w, 0, 0, 0), lambda w: m.cursor_store(w, 0, 0, 2), lambda w: m.cursor_expected(w, 0, 0, -1)):
        assert duty('unchunked', [access]) == [] and duty('unchunked', [rel(True, 'acq_rel', 1), access]) == ['OD1']
    assert duty('ordinary', [lambda w: m.count_load(w, 0, 0, 0)]) == ['OD2']
    enter, done = (lambda w: m.query_enter(w, 0, 0)), (lambda w: m.query_done(w, 0, 0, 0, False))
    load = lambda w: m.stop_load(w, 0, 0, 0)
    assert duty('ordinary', [enter, load, done], 'live') == []
    assert duty('ordinary', [enter, load, load, done], 'live') == ['PQ6']
    assert duty('ordinary', [enter, load, done]) == ['PQ6']
    assert duty('ordinary', [enter, lambda w: m.query_done(w, 0, 0, 0, True)]) == ['PQ6']
    assert duty('unchunked', [enter, lambda w: m.query_done(w, 0, 0, 0, True)]) == ['PQ6']
    assert duty('ordinary', [lambda w: m.count_write(w, 0, 0, m.count_now(w, 0), 'acq_rel', True)]) == ['OD3']
    assert duty('ordinary', [load], 'live') == ['TK1'] and duty('ordinary', [enter, load, done, load], 'live') == ['TK1']
    assert duty('ordinary', [enter, load, done, rel(True, 'acq_rel', 1), load], 'live') == ['TK1']
    assert duty('ordinary', [enter, done], 'live') == ['PQ6']                        # returned without sampling
    assert duty('ordinary', [enter, load, lambda w: m.query_done(w, 0, 0, 0, True)], 'live') == ['PQ6']
    # a stop decision reaches the decrement only with the mark written
    saw = lambda w: m.query_done(w, 0, 0, 0, True)
    def stopped(w):
        m.mem.publish(w, 0, m.o_stop(0), True, 'release')
    settle = lambda w: m.query_settled(w, 0, 0)
    assert duty('ordinary', [stopped, enter, load, saw, settle], 'live') == ['PQ4']
    assert duty('ordinary', [stopped, enter, load, saw, lambda w: m.opset(w, 0, m.MK_, True), settle], 'live') == []
    assert duty('unchunked', [enter, done, lambda w: m.query_act(w, 0, 0, False, 'a cursor read', True),
                              lambda w: m.cancel_winner(w, 0, 0), settle]) == ['PQ4']
    assert queries('unchunked', 'edc') == ['PQ5'] and queries('unchunked', 'eDr') == ['PQ5'] and queries('unchunked', 'eds') == ['PQ2']
    m.configure(m.Cfg(threads=((),), ops=(dict(kind='ordinary', token='translated'),), workers=1))
    for action in ('dereg', 'dereg_wait', 'outward'):
        for terminals in ((), ((0, 'value', 1),)):
            w = m.initial()
            w.terminals = terminals
            m.execute(w, 0, (action, 0, 'value'))
            assert cats(w) == ['F2']
    w = m.initial()
    w.terminals = ((0, 'value', 1),)
    for op in (('dereg', 0), ('dereg_wait', 0), ('outward', 0, 'value')):
        m.execute(w, 1, op)
    assert not w.errors
    m.execute(w, 1, ('dereg', 0))
    assert cats(w) == ['F2']
    m.configure(m.Cfg(threads=((),), ops=(dict(kind='ordinary'),), workers=2, prestart=False,
                      faults=((1, 'detach.0'), (1, 'launch.1'))))
    # Finding 7: a notify discharges the debt of the owner that called it, and only that one.  The
    # overlapping case: thread 0 stored IDLE and has not notified; thread 1 stored READY and notifies.
    m.configure(m.Cfg(threads=((), ()), ops=(dict(kind='ordinary'),) * 2, workers=1, prestart=False))
    w = m.initial()
    m.att_new(w, 0, 0)
    m.att_stage(w, 0, 0, 1, 'phase store', 'I')
    m.att_new(w, 1, 1)
    m.att_stage(w, 1, 0, 1, 'phase store', 'R')
    w.powe = (0, 1)
    w.pwait = ((0, 'A'),)
    m.execute(w, 1, ('ph_notify', 1))
    assert w.powe == (0,) and w.pwait == () and w.pnote == (0,) and not w.errors
    m.execute(w, 0, ('ph_notify', 0))
    assert w.powe == ()
    # Finding 6: the saved witness is replayed from its own text; a changed choice is rejected.
    from . import tiers
    task = [t for t in tiers.full() if t['name'] == 'weak_election_stutter.m06_fair_weak_start.sc'][0]
    m.configure(tiers.configuration(task))
    saved = [x.split('; replay=', 1)[1] for x in m.FAIR_TAGS if x.startswith('fair.witness.FAIR')]
    assert len(saved) == 1 and m.replay_saved(saved[0])
    prefix, walk = m.ast.literal_eval(saved[0])
    broken = repr((prefix, walk[:-1]))
    # O-M-D: one field changed.  A negative ordinal would index from the end; a wrong position or a
    # Boolean in place of an ordinal is not the saved move either.
    t, op, alt, pos = walk[-1]
    assert alt >= 1
    fields = [repr((prefix, walk[:-1] + (step,))) for step in ((t, op, -1, pos), (t, op, alt, pos - 1), (t, op, True, pos))]
    for text in [broken, repr((prefix[:-1], walk))] + fields:
        try:
            m.replay_saved(text)
        except AssertionError:
            pass
        else:
            raise AssertionError('a damaged witness replayed')


def classifier():
    """The fair-cycle judgment and the Emerson-Lei refinement on hand-built graphs (I1a-M2)."""
    def st(status, owner=-1, pending=True):
        return dict(status=tuple(status), owner=owner, pending=pending)

    def run(views, steps):
        # views: the states 0..n-1; steps: (src, thread, action, dst)
        edges = [(a, t, x, b, 0) for a, t, x, b in steps]
        seen = []
        fair = m.fair_sets(range(len(views)), edges, lambda v: views[v], lambda *r: seen.append(r[0]))
        return [vs for vs, _ in fair], seen

    spin = lambda views: [(i, 0, 'rdcur' if i % 2 == 0 else 'claim', (i + 1) % len(views)) for i in range(len(views))]
    # (a) An unnotified sleeper beside a thread that spins: every constraint holds, a fair cycle.
    v = [st(('run', 'sleep'))] * 2
    assert run(v, spin(v)) == ([[0, 1]], ['FAIR'])
    v = [st(('run', 'sleep'), pending=False)] * 2
    assert run(v, spin(v)) == ([], ['after_all_work_completed'])
    # (b) A pending acquisition, the mutex free throughout, nobody acquires: A-5 itself excludes it.
    v = [st(('run', 'acq'))] * 2
    assert run(v, spin(v)) == ([], ['excluded_by_admission'])
    # (c) A publisher at its acquisition (thread 0) while a worker (thread 1) keeps taking the mutex over
    #     the empty queue: the contention exception; nothing is left once the enabled state is removed.
    ring = [st(('acq', 'acq')), st(('acq', 'run'), owner=1), st(('acq', 'run'), owner=1)]
    loop = [(0, 1, 'wake', 1), (1, 1, 'pred', 2), (2, 1, 'wait', 0)]
    assert run(ring, loop) == ([], ['mutex_contention_never_ends'])
    assert m.judge(dict(enumerate(ring)), [(a, t, x, b, 0) for a, t, x, b in loop]) == ('mutex_contention_never_ends', 0, (0,))
    # (d) Round 2, finding C.  The same component with one more edge: the holder re-tests the predicate
    #     and stays in the same state.  The component as a whole still shows the contention walk; the
    #     refinement removes the state in which the starved acquisition is enabled and finds the holder's
    #     self-loop, on which the mutex is never free: a fair cycle.
    assert run(ring, loop + [(1, 1, 'pred', 1)]) == ([[1]], ['mutex_contention_never_ends', 'FAIR'])
    # (e) The longer empty-queue loop (test, unlock, re-lock, test, wait) is the same contention.
    ring5 = [st(('acq', 'acq')), st(('acq', 'run'), owner=1), st(('acq', 'acq')), st(('acq', 'run'), owner=1),
             st(('acq', 'run'), owner=1)]
    loop5 = [(0, 1, 'wake', 1), (1, 1, 'w_unlock', 2), (2, 1, 'pop', 3), (3, 1, 'pred', 4), (4, 1, 'wait', 0)]
    assert run(ring5, loop5) == ([], ['mutex_contention_never_ends'])
    # (f) Justice: a runnable thread that never steps (A-1/A-4), a call that never returns (A-3).
    v = [st(('run', 'run'))] * 2
    assert run(v, spin(v)) == ([], ['excluded_by_scheduling'])
    v = [st(('run', 'held'))] * 2
    assert run(v, spin(v)) == ([], ['excluded_by_returns'])
    # (g) The mutex held throughout by the spinner: the waiting acquisition is never enabled, so no
    #     constraint is violated and the cycle is fair.  No competing acquisition is needed.
    v = [st(('run', 'acq'), owner=0)] * 2
    assert run(v, spin(v)) == ([[0, 1]], ['FAIR'])
    # (h) A closed scenario gate excludes nothing: no premise opens a gate.
    v = [st(('run', 'gate'))] * 2
    assert run(v, spin(v)) == ([[0, 1]], ['FAIR'])
    # (i) A spinner (thread 2) next to the contention loop.  While the publisher is starved the run is
    #     outside the drain claim; inside the mutex-held remainder the worker is runnable and does not
    #     step, so that remainder is excluded by scheduling.  The same spinner is a fair cycle as soon as
    #     nobody is starved (case a): it is reported from the states in which the publisher got through.
    ring3 = [dict(x, status=x['status'] + ('run',)) for x in ring]
    both = loop + [(i, 2, 'claim', i) for i in range(3)]
    assert run(ring3, both) == ([], ['mutex_contention_never_ends', 'excluded_by_scheduling', 'excluded_by_scheduling'])
    # (j) Two workers taking turns satisfy the acquisition constraint (A-5 with T10-65's scope).
    turn = [st(('acq', 'acq')), st(('run', 'acq'), owner=0), st(('acq', 'acq')), st(('acq', 'run'), owner=1)]
    turns = [(0, 0, 'wake', 1), (1, 0, 'wait', 2), (2, 1, 'wake', 3), (3, 1, 'wait', 0)]
    assert run(turn, turns) == ([[0, 1, 2, 3]], ['FAIR'])
    # The walk builder: the closed walk covers every state and every (thread, action) pair of its set
    # and is judged again from its own states and edges only.
    for views, steps, want in ((ring, loop, 'mutex_contention_never_ends'), (ring5, loop5, 'mutex_contention_never_ends'),
                               ([st(('run', 'sleep'))] * 2, spin([0, 0]), 'FAIR')):
        edges = [(a, t, x, b, 0) for a, t, x, b in steps]
        verdict, who, walk = m.judged_walk(list(range(len(views))), edges, lambda q: views[q])
        assert verdict == want and {e[0] for e in walk} == set(range(len(views)))
        assert {(e[1], e[2]) for e in walk} == {(t, x) for _, t, x, _ in steps}
    # Foreign calls are not backend steps: a suffix that repeats one is outside T10-65.
    assert {'poll', 'exec', 'terminal', 'submit', 'launch'} <= set(m.FOREIGN)
    assert not set(m.FOREIGN) & {'rdcur', 'claim', 'elect', 'wake', 'pred', 'wait', 'pop', 'q_lock', 'retire', 'ph_wait'}
