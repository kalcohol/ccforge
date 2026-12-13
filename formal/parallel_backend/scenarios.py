"""Bounded scenarios, grouped by the acceptance case they serve (M-01 to M-06).

Scripted threads come first; worker threads follow, one per slot.  An operation
is a dict: kind ('ordinary', 'chunked', 'unchunked'), n, optional c (fixed chunk
length), token ('none', 'live', 'translated'), span ('fit', 'short', 'fail', 'fail_once'),
seed (cursor seed), overflow, hold ((b, signal),) (execute(b, .) is held, then runs its
on_execute submissions), poll_hold ((record, signal),) (the first poll of that record's
activation is held open), claim_hold ((record, signal),) (T10-60: that record's activation is held
before its first claim exchange), hold_terminal (signal), on_execute ((b, (ops,)),),
on_terminal (ops,), on_error (ops,).

Signals a hold or a gate can wait for: parked.<slot>, pub.<op>, in.<op>.<b>, inpoll.<op>.<record>,
nonfinal.<op> (some activation of op made a non-final decrement), term.<op>, interm.<op>,
stopped.<op>, pwait.<thread>, pwaiters.<n> (n submitters parked on the phase at once), idle.<attempt>
(that attempt stored IDLE), attempt.<n> (the n-th election was won), claimheld.<op>.<record>, retired_in_poll.<op> (a peer made a non-final
decrement while a poll of op was open).

Mode flags: stale (also SC-stale), stale_hb (also the combined stale + HB mode, for the base and for
every mutant), hb=False and heavy (SC only; see tiers.py), only_stale (stale modes only: M-08).
required_coverage_hb is asserted in the HB modes only.

CONTROL_SCENARIOS are inputs of negative controls only; no mutant runs on them.
"""


def seq(*ops):
    return tuple((v,) if isinstance(v, str) else v for v in ops)


def sub(*ops):
    return tuple(('submit', o) for o in ops)


ORD = dict(kind='ordinary')
V, S, E = ('value',), ('stopped',), ('error',)
VS = ('value', 'stopped')


def bulk(n, kind='unchunked', **kw):
    return dict(kind=kind, n=n, **kw)


SCENARIOS = {
    # ---- M-01: ordinary operation, one and two workers
    'm01_ord_w1': dict(workers=1, spurious=1, ops=(ORD,), threads=(sub(0),), expect=((0, V),),
                       required_coverage=('wake.spurious', 'terminal.value', 'final.act', 'poll.cf.none')),
    'm01_ord_w2': dict(workers=2, spurious=1, ops=(ORD,), threads=(sub(0),), expect=((0, V),),
                       required_coverage=('wake.notified', 'wake.spurious')),
    'm01_parked_w2': dict(workers=2, ops=(ORD,), expect=((0, V),),
                          threads=(seq(('await', 'parked.0'), ('await', 'parked.1'), ('submit', 0)),),
                          required_coverage=('notify.parked2',)),
    'm01_two_ord_w2': dict(workers=2, expect=((0, V), (1, V)),
                           ops=(dict(ORD, hold_terminal='go'), dict(ORD, hold_terminal='go')),
                           threads=(sub(0), sub(1), seq(('await', 'interm.0'), ('await', 'interm.1'), ('signal', 'go'))),
                           required_coverage=('two_workers_inside',)),
    'm01_spill_w1': dict(workers=1, ops=(dict(ORD, span='short'),), threads=(sub(0),), expect=((0, V),),
                         required_coverage=('spill.allocated', 'spill.freed_before_terminal')),
    # ---- M-02: bulk, two and three indices, both tags
    'm02_un2_w2': dict(stale_hb=True, workers=2, spurious=1, ops=(bulk(2),), threads=(sub(0),), expect=((0, V),),
                       required_coverage=('retire.nonfinal', 'claim.lost'),
                       required_coverage_hb=('hb.receiver.nonfinal_access_before_cleanup',)),
    'm02_un3_w2': dict(workers=2, ops=(bulk(3),), threads=(sub(0),), expect=((0, V),)),
    'm02_ch3_w2': dict(workers=2, ops=(bulk(3, 'chunked', c=2),), threads=(sub(0),), expect=((0, V),)),
    'm02_ch2_w2': dict(workers=2, ops=(bulk(2, 'chunked'),), threads=(sub(0),), expect=((0, V),)),
    'm02_un2_w1': dict(workers=1, ops=(bulk(2),), threads=(sub(0),), expect=((0, V),)),
    'm02_un2_spill_w2': dict(workers=2, ops=(bulk(2, span='short'),), threads=(sub(0),), expect=((0, V),),
                             required_coverage=('spill.freed_before_terminal',)),
    'm02_parked_un2_w2': dict(workers=2, expect=((0, V),),
                              ops=(bulk(2, hold=((0, 'in.0.1'), (1, 'in.0.0'))),),
                              threads=(seq(('await', 'parked.0'), ('await', 'parked.1'), ('submit', 0)),),
                              required_coverage=('two_workers_inside', 'notify.parked2')),
    'm02_one_worker_two_records': dict(workers=2, ops=(bulk(2),), threads=(sub(0),), expect=((0, V),),
                                       worker_pre=((1, seq(('await', 'term.0'))),),
                                       required_coverage=('one_worker_two_records',)),
    # ---- M-03: channels and the single ordering
    'm03_ord_stop_w1': dict(stale_hb=True, workers=1, ops=(dict(ORD, token='live'),), threads=(sub(0), seq(('stop', 0))), expect=((0, VS),),
                            stale=True, required_coverage=('poll.cf.stop', 'poll.cf.none', 'terminal.value', 'terminal.stopped')),
    # A claim-free operation with a live token that is never requested: value only.
    'm03_ord_never_w1': dict(workers=1, ops=(dict(ORD, token='live'),), threads=(sub(0),), expect=((0, V),),
                             required_coverage=('poll.cf.none', 'terminal.value')),
    'm03_zero_stop_w1': dict(workers=1, ops=(bulk(0, 'chunked', token='live'),), threads=(sub(0), seq(('stop', 0))),
                             expect=((0, VS),), required_coverage=('poll.cf.stop', 'poll.cf.none')),
    'm03_zero_stop_un_w1': dict(workers=1, ops=(bulk(0, token='live'),), threads=(sub(0), seq(('stop', 0))),
                                expect=((0, VS),), required_coverage=('poll.cf.stop', 'poll.cf.none')),
    'm03_ord_none_w1': dict(workers=1, ops=(ORD,), threads=(sub(0),), expect=((0, V),)),
    'm03_never_un2_w2': dict(workers=2, ops=(bulk(2, token='live'),), threads=(sub(0),), expect=((0, V),)),
    'm03_stop_un2_w1': dict(workers=1, ops=(bulk(2, token='live'),), threads=(sub(0), seq(('stop', 0))), expect=((0, VS),),
                            required_coverage=('cancel.won.from0', 'cancel.won.from1', 'final_claim.with_request_pending',
                                               'cancel.lost_to_final_claim', 'stop.queued.stopped',
                                               'stop.between_poll_and_exchange.value', 'stop.between_poll_and_exchange.stopped',
                                               'stop.after_final_claim.value', 'stop.after_all_returned.value')),
    'm03_stop_un2_w2': dict(workers=2, ops=(bulk(2, token='live'),), threads=(sub(0), seq(('stop', 0))), expect=((0, VS),),
                            stale=True,
                            required_coverage=('race.claim_first.witnessed', 'race.cancel_first.witnessed',
                                               'cancel.lost_to_final_claim', 'cancel.won.from0', 'cancel.won.from1',
                                               'terminal.value', 'terminal.stopped', 'delayed_mark_writer.stopped')),
    'm03_stop_un3_w2': dict(workers=2, hb=False, ops=(bulk(3, token='live'),), threads=(sub(0), seq(('stop', 0))), expect=((0, VS),),
                            required_coverage=('cancel.won.from2', 'cancel.retry')),
    'm03_stop_ch3_w2': dict(workers=2, heavy=True, ops=(bulk(3, 'chunked', c=2, token='live'),), threads=(sub(0), seq(('stop', 0))),
                            expect=((0, VS),)),
    'm03_prestop_un2_w2': dict(workers=2, ops=(bulk(2, token='live'),), expect=((0, S),),
                               threads=(seq(('await', 'stopped.0'), ('submit', 0)), seq(('stop', 0))),
                               required_coverage=('cancel.won.from0', 'cancel.lost', 'stop.before_publication.stopped')),
    'm03_held_poller_un2_w2': dict(workers=2, expect=((0, VS),),
                                   ops=(bulk(2, token='live', hold=((0, 'stopped.0'),)),),
                                   threads=(sub(0), seq(('await', 'in.0.0'), ('stop', 0))),
                                   required_coverage=('terminal.value', 'terminal.stopped')),
    'm03_held_item_un2_w1': dict(workers=1, expect=((0, S),),
                                 ops=(bulk(2, token='live', hold=((0, 'stopped.0'),)),),
                                 threads=(sub(0), seq(('await', 'in.0.0'), ('stop', 0))),
                                 required_coverage=('cancel.won.from1',)),
    'm03_held_item_un3_w1': dict(workers=1, expect=((0, S),),
                                 ops=(bulk(3, token='live', hold=((1, 'stopped.0'),)),),
                                 threads=(sub(0), seq(('await', 'in.0.1'), ('stop', 0))),
                                 required_coverage=('cancel.won.from2',)),
    # T10-64 (b): the first poll of record 0's activation is held open until the other activation has retired.
    # The peer (record 1's activation) cannot retire before the poll is open: its execute(0) is held until
    # then.  The poll returns only after a peer decrement made while it was open; a decrement before
    # entry opens nothing.  The request may fall before the observation or between it and the return.
    'm03_held_poll_un2_w2': dict(workers=2, expect=((0, VS),),
                                 ops=(bulk(2, token='live', hold=((0, 'inpoll.0.0'),), poll_hold=((0, 'retired_in_poll.0'),)),),
                                 threads=(sub(0), seq(('await', 'inpoll.0.0'), ('stop', 0))),
                                 required_coverage=('poll.held.peer_retired_while_open',
                                                    'poll.held.peer_retired_while_open_then_poller_retired_then_terminal',
                                                    'poll.held.request_after_sample_before_return',
                                                    'terminal.value', 'terminal.stopped')),
    # T10-18 (4), T10-60: record 1's activation polled (no stop) and read b = 0; it is held before its
    # exchange while record 0's activation claims [0, 1) and the request is made.  Its exchange fails,
    # so it must poll again, see the request and cancel from 1: stopped, exactly [0, 1).
    'm03_failed_claim_after_request_w2': dict(workers=2, expect=((0, S),),
                                              ops=(bulk(2, token='live', hold=((0, 'stopped.0'),),
                                                        poll_hold=((0, 'claimheld.0.1'),), claim_hold=((1, 'stopped.0'),)),),
                                              threads=(sub(0), seq(('await', 'in.0.0'), ('stop', 0))),
                                              required_coverage=('claim.lost', 'cancel.won.from1', 'terminal.stopped')),
    'm03_translated_un2_w2': dict(workers=2, hb=False, ops=(bulk(2, token='translated'),), expect=((0, VS),),
                                  threads=(sub(0), seq(('fwd_begin', 0), ('fwd_end', 0))),
                                  required_coverage=('dereg', 'forwarder.after_removal', 'forwarder.before_registration',
                                                     'translated.request_before_registration_reflected',
                                                     'forwarder.in_flight_at_terminal_returned_before_outward',
                                                     'translated.registered_negative_poll_value_forwarder_overlaps_removal_returns_outward_value',
                                                     'translated.registered_then_request_sampled_stopped_forwarder_overlaps_removal_returns_outward_stopped')),
    # The same with the forwarder gated behind a non-final decrement, small enough for SC-HB.
    'm03_translated_un2_w2_gated': dict(workers=2, heavy=True, ops=(bulk(2, token='translated'),), expect=((0, VS),),
                                        threads=(sub(0), seq(('await', 'nonfinal.0'), ('fwd_begin', 0), ('fwd_end', 0))),
                                        required_coverage=('dereg', 'forwarder.after_removal',
                                                           'forwarder.in_flight_at_terminal_returned_before_outward',
                                                           'translated.registered_negative_poll_value_forwarder_overlaps_removal_returns_outward_value')),
    # T10-08: a request already pending at a pre-publication failure; no poll before publication.
    'm03_start_fail_stopped': dict(workers=1, target=1, prestart=False, faults=(('*', 'launch.0'),),
                                   ops=(dict(ORD, token='live'),), expect=((0, E),),
                                   threads=(seq(('await', 'stopped.0'), ('submit', 0)), seq(('stop', 0))),
                                   required_coverage=('terminal.error.launch', 'stop.before_publication.error')),
    'm03_reenter_stopped': dict(workers=1, target=1, prestart=False, reenter=((1, 'block', 1),),
                                ops=(ORD, dict(ORD, token='live')), expect=((0, V), (1, E)),
                                threads=(seq(('await', 'stopped.1'), ('submit', 0)), seq(('stop', 1))),
                                required_coverage=('terminal.error.reentry', 'stop.before_publication.error')),
    'm03_overflow_stopped': dict(workers=1, ops=(dict(bulk(2, token='live'), overflow=True),), expect=((0, E),),
                                 threads=(seq(('await', 'stopped.0'), ('submit', 0)), seq(('stop', 0))),
                                 required_coverage=('terminal.error.size', 'stop.before_publication.error')),
    'm03_spill_fail_stopped': dict(workers=1, ops=(dict(ORD, token='live', span='fail'),), expect=((0, E),),
                                   threads=(seq(('await', 'stopped.0'), ('submit', 0)), seq(('stop', 0))),
                                   required_coverage=('terminal.error.spill', 'stop.before_publication.error')),
    'm03_bulk_spill_once': dict(workers=2, ops=(bulk(2, span='fail_once'),), expect=((0, E),),
                                threads=(sub(0),), required_coverage=('spill.failed', 'terminal.error.spill'),
                                forbidden_coverage=('link', 'poll', 'exec', 'spill.allocated')),
    # ---- M-05: saturating cursor (SIZE_MAX scaled to 7)
    'm05_saturate_w2': dict(workers=2, size_max=7, ops=(bulk(7, 'chunked', c=2, seed=4),), threads=(sub(0),), expect=((0, V),),
                            required_coverage=('cursor.exhausted_read', 'claim.lost',
                                               'saturate.paired_final_claim_then_exhausted_read')),
    'm05_saturate_w1': dict(workers=1, size_max=7, ops=(bulk(7, 'chunked', c=2, seed=4),), threads=(sub(0),), expect=((0, V),),
                            required_coverage=('cursor.exhausted_read',)),
    'm05_overflow_w1': dict(workers=1, ops=(dict(bulk(2), overflow=True),), threads=(sub(0),), expect=((0, E),),
                            required_coverage=('terminal.error.size',)),
    # ---- M-06: progress, nesting, unentered workers
    'm06_nested_exec_w1': dict(workers=1, ops=(bulk(1, on_execute=((0, (1,)),)), ORD), threads=(sub(0),),
                               expect=((0, V), (1, V))),
    'm06_nested_term_w1': dict(workers=1, ops=(dict(ORD, on_terminal=(1,)), bulk(2)), threads=(sub(0),),
                               expect=((0, V), (1, V))),
    'm06_nested_saturated_w2': dict(workers=2, expect=((0, V), (1, V)),
                                    ops=(bulk(2, hold=((0, 'in.0.1'), (1, 'pub.1')), on_execute=((0, (1,)),)), ORD),
                                    threads=(sub(0),),
                                    required_coverage=('two_workers_inside', 'nested.published_with_every_worker_inside',
                                                       'nested.saturated_child_completed')),
    'm06_nested_exec_w2': dict(workers=2, ops=(bulk(1, on_execute=((0, (1,)),)), ORD), threads=(sub(0),),
                               expect=((0, V), (1, V))),
    # Three workers: a nested publisher can have two parked peers (probe S2).
    'm06_nested_term_w3': dict(workers=3, hb=False, drain=False, ops=(dict(ORD, on_terminal=(1,)), ORD), threads=(sub(0),),
                               expect=((0, V), (1, V))),
    'm06_nested_term_w2': dict(workers=2, ops=(dict(ORD, on_terminal=(1,)), ORD), threads=(sub(0),),
                               expect=((0, V), (1, V))),
    'm06_nested_spill_fail_w1': dict(workers=1, ops=(bulk(1, on_execute=((0, (1,)),)), dict(ORD, span='fail')),
                                     threads=(sub(0),), expect=((0, V), (1, E))),
    # A nested spill allocator asks an independent thread and waits for its answer (finite, A-3).
    'm06_nested_spill_gate_w1': dict(workers=1, ops=(bulk(1, on_execute=((0, (1,)),)), dict(ORD, span='fail', spill_gate='alloc.go')),
                                     threads=(sub(0), seq(('await', 'spillcall.1'), ('signal', 'alloc.go'))),
                                     expect=((0, V), (1, E)),
                                     required_coverage=('spill.allocator_waits_for_an_independent_thread',
                                                        'terminal.error.spill', 'terminal.value')),
    # The gate is already open when the allocator is entered: op 0 published before its item ran.
    'm06_nested_spill_gate_open_w1': dict(workers=1, ops=(bulk(1, on_execute=((0, (1,)),)), dict(ORD, span='fail', spill_gate='pub.0')),
                                          threads=(sub(0),), expect=((0, V), (1, E)),
                                          required_coverage=('spill.allocator_waits_for_an_independent_thread',
                                                             'terminal.error.spill', 'terminal.value')),
    # I1a-only steps: the ordinary parent submits the child from its terminal.
    'm06_nested_term_spill_gate_w1': dict(workers=1, ops=(dict(ORD, on_terminal=(1,)), dict(ORD, span='fail', spill_gate='alloc.go')),
                                          threads=(sub(0), seq(('await', 'spillcall.1'), ('signal', 'alloc.go'))),
                                          expect=((0, V), (1, E)),
                                          required_coverage=('spill.allocator_waits_for_an_independent_thread',
                                                             'terminal.error.spill', 'terminal.value')),
    'm06_nested_spill_gate_ok_w1': dict(workers=1, ops=(bulk(1, on_execute=((0, (1,)),)), dict(ORD, span='short', spill_gate='alloc.go')),
                                        threads=(sub(0), seq(('await', 'spillcall.1'), ('signal', 'alloc.go'))),
                                        expect=((0, V), (1, V)),
                                        required_coverage=('spill.allocator_waits_for_an_independent_thread',
                                                           'spill.freed_before_terminal', 'nested.saturated_child_completed')),
    'm06_repeated_wake_w2': dict(workers=2, spurious=-1, fair=True, ops=(ORD,), threads=(sub(0),), expect=((0, V),),
                                 required_coverage=('fair.cycle.excluded_by_scheduling',
                                                    'fair.cycle.mutex_contention_never_ends',
                                                    'fair.contention.loop.pred-wait-wake')),
    'm06_fair_un2_w1': dict(workers=1, fair=True, ops=(bulk(2),), threads=(sub(0),), expect=((0, V),)),
    'm06_fair_weak_start': dict(workers=1, target=1, prestart=False, weak=True, fair=True, ops=(ORD,), threads=(sub(0),),
                                expect=((0, V),), required_coverage=('elect.spurious',)),
    # ---- M-04: start (T8); a release/acquire phase
    'm04_first_t2': dict(stale_hb=True, workers=2, prestart=False, ops=(ORD,), threads=(sub(0),), expect=((0, V),), stale=True,
                         required_coverage=('ready.W2',)),
    'm04_two_submitters_t2': dict(workers=2, prestart=False, ops=(ORD, ORD), threads=(sub(0), sub(1)), hb=False,
                                  expect=((0, V), (1, V)),
                                  required_coverage=('phase.waited', 'phase.seen.R', 'elect.failed.A', 'phase.wait.parked',
                                                     'phase.woken', 'phase.wait.no_park', 'phase.notify.waiters1')),
    'm04_two_submitters_t1': dict(stale_hb=True, workers=1, target=1, prestart=False, ops=(ORD, ORD), threads=(sub(0), sub(1)), stale=True,
                                  expect=((0, V), (1, V)),
                                  required_coverage=('phase.waited', 'phase.seen.R', 'elect.failed.A', 'phase.wait.parked',
                                                     'phase.woken', 'phase.wait.no_park', 'phase.notify.waiters1')),
    'm03_translated_ord_w1': dict(workers=1, ops=(dict(ORD, token='translated'),), expect=((0, VS),),
                                  threads=(sub(0), seq(('fwd_begin', 0), ('fwd_end', 0))),
                                  required_coverage=('dereg', 'forwarder.after_removal', 'forwarder.before_registration',
                                                     'translated.registered', 'translated.request_before_registration_reflected',
                                                     'forwarder.in_flight_at_terminal_returned_before_outward',
                                                     'translated.registered_negative_poll_value_forwarder_overlaps_removal_returns_outward_value',
                                                     'translated.registered_then_request_sampled_stopped_forwarder_overlaps_removal_returns_outward_stopped')),
    'm04_slot0_transient_same': dict(stale_hb=True, workers=2, prestart=False, faults=((1, 'launch.0'),), stale=True,
                                     ops=(dict(ORD, on_error=(1,)), ORD), threads=(sub(0),), expect=((0, E), (1, V)),
                                     required_coverage=('elect.retry', 'retained.block.reused', 'retained.core.reused', 'ready.W2')),
    'm04_slot0_transient_other': dict(workers=2, prestart=False, faults=((1, 'launch.0'),), stale=True,
                                      ops=(ORD, ORD), threads=(sub(0), sub(1)), expect=((0, ('error', 'value')), (1, ('error', 'value'))),
                                      required_coverage=('elect.retry', 'elect.delayed_contender', 'retained.block.reused',
                                                         'phase.notify.another_owner_still_owes')),
    'm04_slot0_transient_three_t1': dict(workers=1, target=1, prestart=False, faults=((1, 'launch.0'),), hb=False,
                                         ops=(ORD, ORD, ORD), threads=(sub(0), sub(1), sub(2)),
                                         required_coverage=('elect.retry', 'phase.waited')),
    # T8-19, T8-35: the launcher is held (test policy) until two identified submitters are parked on the
    # failing attempt; the release store of IDLE then finds both, one wins the retry, the other waits again.
    'm04_two_waiters_retry_t1': dict(workers=1, target=1, prestart=False, faults=((1, 'launch.0'),),
                                     attempt_wait=((1, 'launch.0', 'pwaiters.2'),),
                                     ops=(ORD, ORD, ORD), threads=(sub(0), sub(1), sub(2)),
                                     required_coverage=('elect.retry', 'idle.with_waiters2', 'phase.notify.waiters2',
                                                        'phase.woken', 'phase.wait.spanned_retry', 'ready.W1')),
    # A weak election fails spuriously on IDLE, the attempt of another thread fails with no worker,
    # and the strong retry wins across the released IDLE (T8-11, edge S-2).
    'm04_weak_retry_t1': dict(stale_hb=True, workers=1, target=1, prestart=False, weak=True, faults=((1, 'launch.0'),), stale=True,
                              ops=(ORD, ORD), threads=(sub(0), sub(1)),
                              required_coverage=('elect.spurious', 'elect.strong_retry_after_spurious_on_initial_idle_across_failed_release')),
    'm04_slot0_persistent': dict(workers=2, prestart=False, faults=(('*', 'launch.0'),),
                                 ops=(dict(ORD, on_error=(1,)), ORD), threads=(sub(0),), expect=((0, E), (1, E)),
                                 required_coverage=('elect.retry',)),
    'm04_block_transient': dict(workers=2, prestart=False, faults=((1, 'block'),),
                                ops=(dict(ORD, on_error=(1,)), ORD), threads=(sub(0),), expect=((0, E), (1, V))),
    'm04_core_transient': dict(workers=2, prestart=False, faults=((1, 'core'),),
                               ops=(dict(ORD, on_error=(1,)), ORD), threads=(sub(0),), expect=((0, E), (1, V)),
                               required_coverage=('core.unwound', 'retained.block.reused')),
    'm04_middle_t3': dict(workers=3, prestart=False, faults=((1, 'launch.1'),), ops=(ORD, ORD),
                          threads=(seq(('submit', 0), ('submit', 1)),), expect=((0, E), (1, V)),
                          required_coverage=('ready.W1', 'launch.fail.1')),
    'm04_last_t3': dict(workers=3, prestart=False, faults=((1, 'launch.2'),), ops=(ORD, ORD),
                        threads=(seq(('submit', 0), ('submit', 1)),), expect=((0, E), (1, V)),
                        required_coverage=('ready.W2', 'launch.fail.2')),
    'm04_last_t2_waiter': dict(stale_hb=True, workers=2, prestart=False, faults=((1, 'launch.1'),), ops=(ORD, ORD), stale=True,
                               threads=(sub(0), sub(1)), required_coverage=('ready.W1',)),
    'm04_detach_fails': dict(workers=2, prestart=False, faults=((1, 'detach.0'),), ops=(ORD,), threads=(sub(0),),
                             expect=((0, V),), required_coverage=('detach.swallowed', 'ready.W2')),
    # T8-12/14/17: a swallowed detach failure at slot 0 and a launcher throw at slot 1 on the same
    # attempt: partial READY with W = 1 is right only because the launcher did throw at slot 1.
    'm04_detach_then_launch_t2': dict(workers=2, prestart=False, faults=((1, 'detach.0'), (1, 'launch.1')), ops=(ORD, ORD),
                                      threads=(seq(('submit', 0), ('submit', 1)),), expect=((0, E), (1, V)),
                                      required_coverage=('detach.swallowed', 'launch.fail.1', 'ready.W1')),
    # T8-13/14/41 with one submission and nobody after it: a launcher throw at slot 1 of 2 stores READY(1).
    'm04_slot1_throw_single_t2': dict(workers=2, prestart=False, faults=((1, 'launch.1'),), ops=(ORD,), threads=(sub(0),),
                                      expect=((0, E),), required_coverage=('ready.W1', 'launch.fail.1', 'terminal.error.launch')),
    'm04_detach_fails_last': dict(workers=2, prestart=False, faults=((1, 'detach.1'),), ops=(ORD,), threads=(sub(0),),
                                  expect=((0, V),), required_coverage=('detach.swallowed', 'ready.W2')),
    'm04_reenter_block': dict(workers=2, prestart=False, reenter=((1, 'block', 1),), ops=(ORD, ORD), threads=(sub(0),),
                              expect=((0, V), (1, E)), required_coverage=('reentry.inner_error', 'terminal.error.reentry')),
    # T8-47: a synchronous resubmission from the inner error terminal gets the same error again.
    'm04_reenter_resubmit': dict(workers=2, prestart=False, reenter=((1, 'block', 1),),
                                 ops=(ORD, dict(ORD, on_error=(2,)), ORD), threads=(sub(0),),
                                 expect=((0, V), (1, E), (2, E))),
    'm04_reenter_launch_waiter': dict(workers=2, prestart=False, reenter=((1, 'launch.1', 1),), ops=(ORD, ORD, ORD), hb=False,
                                      threads=(sub(0), sub(2)), expect=((0, V), (1, E), (2, V)),
                                      required_coverage=('reentry.inner_error',)),
    # The same with the launcher held until the foreign submitter is parked: one launched worker, a
    # parked waiter and the re-entrant inner error on one history, small enough for SC-HB.
    'm04_reenter_launch_waiter_gated': dict(workers=2, heavy=True, prestart=False, reenter=((1, 'launch.1', 1),),
                                            attempt_wait=((1, 'launch.1', 'pwaiters.1'),), ops=(ORD, ORD, ORD),
                                            threads=(sub(0), sub(2)), expect=((1, E),),
                                            required_coverage=('reentry.inner_error', 'phase.woken')),
    'm04_handoff_reenter': dict(stale_hb=True, workers=2, prestart=False, faults=((1, 'launch.0'),), reenter=((2, 'launch.0', 2),),
                                ops=(ORD, ORD, ORD), threads=(sub(0), sub(1)), expect=((2, E),),
                                required_coverage=('mark.installed_before_previous_clear', 'mark.clear_noop',
                                                   'reentry.inner_error', 'handoff.B_installs_A_clears_B_reenters')),
    # T8-26/43/55: the failed owner resubmits from its error terminal while another thread's retry is
    # in progress; it must wait and then run on READY (the mark it left must not read as re-entry).
    'm04_stale_mark_resubmit_t1': dict(stale_hb=True, workers=1, target=1, prestart=False, faults=((1, 'launch.0'),),
                                       ops=(dict(ORD, on_error=(2,)), ORD, ORD),
                                       threads=(sub(0), seq(('await', 'term.0'), ('submit', 1))),
                                       expect=((0, E), (1, V), (2, V)),
                                       required_coverage=('elect.retry', 'elect.failed.A', 'phase.wait.parked',
                                                          'resubmit.failed_owner_waits_on_other_winner_then_value')),
    # T8-18/41: READY is published with two submitters parked; both are woken.  The launcher hold is
    # T8-35 choreography: the owner waits for the others to park, not for a completion.
    'm04_two_waiters_ready_t1': dict(workers=1, target=1, prestart=False, hb=False,
                                     attempt_wait=((1, 'launch.0', 'pwaiters.2'),),
                                     ops=(ORD, ORD, ORD), threads=(sub(0), sub(1), sub(2)),
                                     expect=((0, V), (1, V), (2, V)),
                                     required_coverage=('phase.notify.waiters2', 'ready.W1')),
    # ---- M-08: identity reuse ([thread.thread.id]/1) under the platform reliance
    # Thread 0 (identity X) owns attempt 1, fails with no worker and terminates.  Thread 1 wins the
    # retry; it may install its mark before thread 0's compare-and-clear, which then leaves it.  Thread
    # 2 is created independently with identity X once thread 0 has terminated; its first step takes the
    # reliance edge (thread 0's completion happens before it).  The retry's launcher is held until
    # thread 2 is parked on the phase: with the edge the foreign caller always waits (T8-55).  Thread 2 is
    # gated behind the retry's election so that it is the foreign caller on every history.
    'm08_identity_reuse_t1': dict(workers=1, target=1, prestart=False, only_stale=True, ident=(0, 1, 0),
                                  faults=((1, 'launch.0'),), attempt_wait=((2, 'launch.0', 'pwait.2'),),
                                  ops=(ORD, ORD, ORD), expect=((0, E), (1, V), (2, V)),
                                  threads=(seq(('submit', 0), 'exit'), seq(('await', 'idle.1'), ('submit', 1)),
                                           seq(('await', 'attempt.2'), ('reuse', 0), ('submit', 2))),
                                  required_coverage=('identity.reused', 'identity.reused.caller_waits',
                                                     'identity.reused.old_install_below_the_read',
                                                     'mark.installed_before_previous_clear', 'mark.clear_noop',
                                                     'phase.wait.parked', 'elect.retry')),
    'm04_weak_two_t2': dict(workers=2, prestart=False, weak=True, ops=(ORD, ORD), threads=(sub(0), sub(1)), hb=False,
                            expect=((0, V), (1, V)), required_coverage=('elect.spurious',)),
}

# The drain analysis (M-06) runs in the sc configuration of every scenario except these, the largest graphs
# (more than 20 000 states in sc); their smaller siblings carry it.
for _name in ('m06_nested_saturated_w2', 'm02_ch2_w2', 'm02_ch3_w2', 'm03_never_un2_w2',
              'm05_saturate_w2', 'm02_un2_spill_w2', 'm04_slot0_transient_other', 'm01_two_ord_w2',
              'm03_held_poller_un2_w2', 'm04_handoff_reenter', 'm02_un2_w2', 'm02_un3_w2',
              'm04_two_waiters_retry_t1', 'm04_reenter_launch_waiter_gated', 'm04_two_waiters_ready_t1', 'm04_two_submitters_t2',
              'm04_reenter_launch_waiter', 'm03_stop_ch3_w2', 'm03_stop_un2_w2', 'm03_translated_un2_w2_gated',
              'm04_weak_two_t2', 'm04_slot0_transient_three_t1', 'm03_stop_un3_w2', 'm03_translated_un2_w2'):
    SCENARIOS[_name]['drain'] = False

CONTROL_SCENARIOS = {
    'x_reverse_batch': dict(SCENARIOS['m02_one_worker_two_records'],
                            required_coverage=('queue.reverse_batch', 'one_worker_two_records', 'retire.nonfinal')),
    # Deliberately wrong contracts: the delivery is the base model's, the declared expectation is narrower.
    'x_stop_un2_w1_value_only': dict(SCENARIOS['m03_stop_un2_w1'], expect=((0, V),), required_coverage=()),
    'x_stop_un2_w1_stopped_only': dict(SCENARIOS['m03_stop_un2_w1'], expect=((0, S),), required_coverage=()),
    # T8-56: the owner waits, inside its attempt, for the terminal of the other thread's submission.
    'x_cx1_two_submitters_t2': dict(SCENARIOS['m04_two_submitters_t2'], attempt_wait=((1, 'block', 'term.other'),),
                                    required_coverage=()),
    # Classifier control: one worker spins on a weak cursor exchange beside an idle, unnotified sleeper.
    'x_fair_spin_idle_sleeper': dict(workers=2, fair=True, ops=(bulk(1),), threads=(sub(0),), expect=((0, V),)),
    'x_fair_spin_through_poll': dict(workers=2, fair=True, ops=(bulk(1),), threads=(sub(0),), expect=((0, V),),
                                      required_coverage=('fair.scope.cycle_with_recurring_foreign_call_outside_T10-65',),
                                      forbidden_coverage=('fair.cycle.FAIR',)),
    # M-08 without the reliance edge: the same input, the caller's first step acquires nothing.
    'x_identity_reuse_no_edge_t1': dict(SCENARIOS['m08_identity_reuse_t1'], required_coverage=()),
    # Classifier control: a correct worker loop that releases and re-takes the mutex once more over the
    # empty queue.  The same contention as the base loop, so the same exception and no L1.
    'x_fair_longer_empty_queue_loop': dict(SCENARIOS['m06_repeated_wake_w2'],
                                           required_coverage=('fair.cycle.excluded_by_scheduling',
                                                              'fair.cycle.mutex_contention_never_ends',
                                                              'fair.contention.loop.pop-pred-w_unlock-wait-wake')),
    # Classifier control (round 2, finding C): the same input; the control adds a predicate re-test under the mutex.
    'x_fair_predicate_respin': dict(SCENARIOS['m06_repeated_wake_w2'], required_coverage=()),
    # Negative witness (review round 1, finding 4): the attempt of the first owner is held until the
    # other submitter is parked, so a strong continuation of a weak failure on the initial IDLE can only
    # lose; the later win is a fresh election and must not earn the strong-retry witness.
    'x_weak_retry_losing_then_fresh_t1': dict(SCENARIOS['m04_weak_retry_t1'], stale_hb=False, stale=False,
                                              attempt_wait=((1, 'launch.0', 'pwaiters.1'),),
                                              required_coverage=('elect.spurious',
                                                                 'elect.fresh_weak_and_strong_retry_after_losing_strong_continuation'),
                                              forbidden_coverage=('elect.strong_retry_after_spurious_on_initial_idle_across_failed_release',)),
    # Negative witness (finding 8): the callers reversed.  The other thread is gated behind the second
    # election, so the failed owner wins the retry itself and the other thread parks.
    'x_stale_mark_resubmit_reversed_t1': dict(SCENARIOS['m04_stale_mark_resubmit_t1'], stale_hb=False,
                                              threads=(sub(0), seq(('await', 'attempt.2'), ('submit', 1))),
                                              required_coverage=('elect.retry', 'phase.wait.parked'),
                                              forbidden_coverage=('resubmit.failed_owner_waits_on_other_winner_then_value',)),
    # Negative witness (finding 9): with the registration and the first sample in one step the ordinary
    # operation cannot commit stopped while a forwarder that started after the registration still runs.
    'x_translated_ord_indivisible_w1': dict(SCENARIOS['m03_translated_ord_w1'],
                                            required_coverage=('translated.registered', 'forwarder.in_flight_at_terminal_returned_before_outward',
                                                               'translated.request_before_registration_reflected',
                                                               'translated.indivisible.reflected_request_is_sampled'),
                                            forbidden_coverage=('translated.registered_then_request_sampled_stopped_forwarder_overlaps_removal_returns_outward_stopped',)),
}
