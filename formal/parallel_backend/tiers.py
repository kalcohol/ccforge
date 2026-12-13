"""Full cross product of mutants and scenarios in SC and SC-HB; stale and stale + HB where flagged."""
from .scenarios import SCENARIOS, CONTROL_SCENARIOS
from .mutants import CATALOG, CONTROLS

ALL = dict(SCENARIOS, **CONTROL_SCENARIOS)
QUICK_BASE = ('m01_ord_w1', 'm01_parked_w2', 'm02_un2_w2', 'm02_ch3_w2', 'm03_ord_stop_w1', 'm03_stop_un2_w2',
              'm03_held_poll_un2_w2', 'm03_translated_ord_w1', 'm05_saturate_w2', 'm06_nested_exec_w1',
              'm06_nested_saturated_w2', 'm06_repeated_wake_w2', 'm04_first_t2', 'm04_slot0_transient_other',
              'm04_two_waiters_retry_t1', 'm04_weak_retry_t1', 'm04_middle_t3', 'm04_reenter_block',
              'm04_handoff_reenter', 'm03_bulk_spill_once')


FLAGS = ('stale', 'hb', 'heavy', 'stale_hb', 'only_stale', 'required_coverage_hb', 'drain')
# The drain analysis (fair cycles, M-06) runs in the sc configuration of every scenario, base, mutants and
# controls, except the largest graphs, which are flagged drain=False (scenarios.py).



def modes(s, mutant=False):
    # M-08 needs stale reads of the owner mark: stale modes only.
    if ALL[s].get('only_stale'):
        return ('sc_stale',) if mutant else ('sc_stale', 'sc_stale_hb')
    # Small cases also run with stale reads and race checks together, base and mutants.
    if ALL[s].get('stale_hb'):
        return ('sc', 'sc_hb', 'sc_stale_hb') if mutant else ('sc', 'sc_hb', 'sc_stale', 'sc_stale_hb')
    # Fair-cycle scenarios have no clocks; the largest graphs run SC only and have gated HB siblings.
    if ALL[s].get('fair') or ALL[s].get('hb') is False:
        return ('sc',)
    # Mutants run SC only on the scenarios whose SC-HB graph is largest; each has a small HB sibling.
    if mutant and ALL[s].get('heavy'):
        return ('sc',)
    if mutant or not ALL[s].get('stale'):
        return ('sc', 'sc_hb')
    return ('sc', 'sc_hb', 'sc_stale')


def task(s, m='sc', mut='', control=''):
    return dict(name='.'.join((mut or control or 'base', s, m)), scen=s, model=m, mut=mut, control=control,
                stop=bool(mut or control), max=3000000)


def full():
    rows = [task(s, m) for s in SCENARIOS for m in modes(s)]
    rows += [task(s, m, k) for k in CATALOG for s in SCENARIOS for m in modes(s, True)]
    rows += [task(v['scen'], v.get('mode') or modes(v['scen'], True)[1 if len(modes(v['scen'], True)) > 1 else 0], control=k)
             for k, v in CONTROLS.items()]
    return rows


def select(tier):
    rows = full()
    if tier == 'full':
        return rows
    return [t for t in rows if t['control']
            or (t['mut'] and t['scen'] == CATALOG[t['mut']]['killer'])
            or (not t['mut'] and t['scen'] in QUICK_BASE and t['model'] != 'sc_stale')]


def configuration(t):
    from .model import Cfg
    kw = {k: v for k, v in ALL[t['scen']].items() if k not in FLAGS}
    passing = not t['mut'] and (not t['control'] or not CONTROLS[t['control']]['fail'])
    hb = t['model'] in ('sc_hb', 'sc_stale_hb')
    if hb:
        kw['required_coverage'] = tuple(kw.get('required_coverage', ())) + tuple(ALL[t['scen']].get('required_coverage_hb', ()))
    kw['fair'] = bool(kw.get('fair')) or (t['model'] == 'sc' and ALL[t['scen']].get('drain', True))
    kw.update(name=t['name'], hb=hb, stale=t['model'] in ('sc_stale', 'sc_stale_hb'), mut=t['mut'], control=t['control'],
              assert_coverage=passing)
    return Cfg(**kw)


def identity(t):
    cfg = dict(configuration(t).__dict__)
    cfg.pop('name')
    return dict(cfg=cfg, stop=t['stop'], max_states=t['max'])
