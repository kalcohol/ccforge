"""Bounded scenarios, grouped by the acceptance case they serve (M-01 to M-06).

Scripted threads come first; worker threads follow, one per slot.  An operation
is a dict: kind ('ordinary', 'chunked', 'unchunked'), n, optional c (fixed chunk
length), token ('none', 'live', 'translated'), span ('fit', 'short', 'fail'),
seed (cursor seed), overflow, hold ((b, signal),) (execute(b, .) is held, then runs its
on_execute submissions), poll_hold ((record, signal),) (the first poll of that record's
activation is held open), hold_terminal (signal), on_execute ((b, (ops,)),),
on_terminal (ops,), on_error (ops,).

Signals a hold or a gate can wait for: parked.<slot>, pub.<op>, in.<op>.<b>, inpoll.<op>.<record>,
nonfinal.<op> (some activation of op made a non-final decrement), term.<op>, interm.<op>,
stopped.<op>, pwait.<thread>, pwaiters.<n> (n submitters parked on the phase at once).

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
                       required_coverage=('wake.spurious', 'terminal.value', 'final.act')),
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
    'm02_un2_w2': dict(workers=2, spurious=1, ops=(bulk(2),), threads=(sub(0),), expect=((0, V),),
                       required_coverage=('retire.nonfinal', 'claim.lost')),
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
    'm03_ord_stop_w1': dict(workers=1, ops=(dict(ORD, token='live'),), threads=(sub(0), seq(('stop', 0))), expect=((0, VS),),
                            stale=True, required_coverage=('poll.cf.stop', 'poll.cf.none', 'terminal.value', 'terminal.stopped')),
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
    'm03_held_poll_un2_w2': dict(workers=2, expect=((0, VS),),
                                 ops=(bulk(2, token='live', poll_hold=((0, 'nonfinal.0'),)),),
                                 threads=(sub(0), seq(('await', 'inpoll.0.0'), ('stop', 0))),
                                 required_coverage=('poll.held.peer_retired_meanwhile', 'poll.held.terminal_after_poller_retired',
                                                    'terminal.value', 'terminal.stopped')),
    'm03_translated_un2_w2': dict(workers=2, hb=False, ops=(bulk(2, token='translated'),), expect=((0, VS),),
                                  threads=(sub(0), seq(('fwd_begin', 0), ('fwd_end', 0))),
                                  required_coverage=('dereg', 'forwarder.after_removal',
                                                     'forwarder.in_flight_at_terminal_returned_before_outward')),
    # The same with the forwarder gated behind a non-final decrement, small enough for SC-HB.
    'm03_translated_un2_w2_gated': dict(workers=2, heavy=True, ops=(bulk(2, token='translated'),), expect=((0, VS),),
                                        threads=(sub(0), seq(('await', 'nonfinal.0'), ('fwd_begin', 0), ('fwd_end', 0))),
                                        required_coverage=('dereg', 'forwarder.after_removal',
                                                           'forwarder.in_flight_at_terminal_returned_before_outward')),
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
    'm06_nested_term_w2': dict(workers=2, ops=(dict(ORD, on_terminal=(1,)), ORD), threads=(sub(0),),
                               expect=((0, V), (1, V))),
    'm06_nested_spill_fail_w1': dict(workers=1, ops=(bulk(1, on_execute=((0, (1,)),)), dict(ORD, span='fail')),
                                     threads=(sub(0),), expect=((0, V), (1, E))),
    'm06_repeated_wake_w2': dict(workers=2, spurious=-1, fair=True, ops=(ORD,), threads=(sub(0),), expect=((0, V),),
                                 required_coverage=('fair.cycle.excluded_by_scheduling',
                                                    'fair.cycle.mutex_contention_never_ends')),
    'm06_fair_un2_w1': dict(workers=1, fair=True, ops=(bulk(2),), threads=(sub(0),), expect=((0, V),)),
    'm06_fair_weak_start': dict(workers=1, target=1, prestart=False, weak=True, fair=True, ops=(ORD,), threads=(sub(0),),
                                expect=((0, V),), required_coverage=('elect.spurious',)),
    # ---- M-04: start (T8); a release/acquire phase
    'm04_first_t2': dict(workers=2, prestart=False, ops=(ORD,), threads=(sub(0),), expect=((0, V),), stale=True,
                         required_coverage=('ready.W2',)),
    'm04_two_submitters_t2': dict(workers=2, prestart=False, ops=(ORD, ORD), threads=(sub(0), sub(1)), hb=False,
                                  expect=((0, V), (1, V)),
                                  required_coverage=('phase.waited', 'phase.seen.R', 'elect.failed.A', 'phase.wait.parked',
                                                     'phase.woken', 'phase.wait.no_park', 'phase.notify.waiters1')),
    'm04_two_submitters_t1': dict(workers=1, target=1, prestart=False, ops=(ORD, ORD), threads=(sub(0), sub(1)), stale=True,
                                  expect=((0, V), (1, V)),
                                  required_coverage=('phase.waited', 'phase.seen.R', 'elect.failed.A', 'phase.wait.parked',
                                                     'phase.woken', 'phase.wait.no_park', 'phase.notify.waiters1')),
    'm03_translated_ord_w1': dict(workers=1, ops=(dict(ORD, token='translated'),), expect=((0, VS),),
                                  threads=(sub(0), seq(('fwd_begin', 0), ('fwd_end', 0))),
                                  required_coverage=('dereg', 'forwarder.after_removal',
                                                     'forwarder.in_flight_at_terminal_returned_before_outward')),
    'm04_slot0_transient_same': dict(workers=2, prestart=False, faults=((1, 'launch.0'),), stale=True,
                                     ops=(dict(ORD, on_error=(1,)), ORD), threads=(sub(0),), expect=((0, E), (1, V)),
                                     required_coverage=('elect.retry', 'retained.block.reused', 'retained.core.reused', 'ready.W2')),
    'm04_slot0_transient_other': dict(workers=2, prestart=False, faults=((1, 'launch.0'),), stale=True,
                                      ops=(ORD, ORD), threads=(sub(0), sub(1)), expect=((0, ('error', 'value')), (1, ('error', 'value'))),
                                      required_coverage=('elect.retry', 'elect.delayed_contender', 'retained.block.reused')),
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
    'm04_weak_retry_t1': dict(workers=1, target=1, prestart=False, weak=True, faults=((1, 'launch.0'),), stale=True,
                              ops=(ORD, ORD), threads=(sub(0), sub(1)),
                              required_coverage=('elect.spurious', 'elect.strong_retry_after_spurious_across_released_idle')),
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
    'm04_last_t2_waiter': dict(workers=2, prestart=False, faults=((1, 'launch.1'),), ops=(ORD, ORD), stale=True,
                               threads=(sub(0), sub(1)), required_coverage=('ready.W1',)),
    'm04_detach_fails': dict(workers=2, prestart=False, faults=((1, 'detach.0'),), ops=(ORD,), threads=(sub(0),),
                             expect=((0, V),), required_coverage=('detach.swallowed', 'ready.W2')),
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
    'm04_handoff_reenter': dict(workers=2, prestart=False, faults=((1, 'launch.0'),), reenter=((2, 'launch.0', 2),),
                                ops=(ORD, ORD, ORD), threads=(sub(0), sub(1)), expect=((2, E),),
                                required_coverage=('mark.installed_before_previous_clear', 'mark.clear_noop',
                                                   'reentry.inner_error', 'handoff.B_installs_A_clears_B_reenters')),
    'm04_weak_two_t2': dict(workers=2, prestart=False, weak=True, ops=(ORD, ORD), threads=(sub(0), sub(1)), hb=False,
                            expect=((0, V), (1, V)), required_coverage=('elect.spurious',)),
}

CONTROL_SCENARIOS = {
    # Deliberately wrong contracts: the delivery is the base model's, the declared expectation is narrower.
    'x_stop_un2_w1_value_only': dict(SCENARIOS['m03_stop_un2_w1'], expect=((0, V),), required_coverage=()),
    'x_stop_un2_w1_stopped_only': dict(SCENARIOS['m03_stop_un2_w1'], expect=((0, S),), required_coverage=()),
    # T8-56: the owner waits, inside its attempt, for the terminal of the other thread's submission.
    'x_cx1_two_submitters_t2': dict(SCENARIOS['m04_two_submitters_t2'], attempt_wait=((1, 'block', 'term.other'),),
                                    required_coverage=()),
    # Classifier control: one worker spins on a weak cursor exchange beside an idle, unnotified sleeper.
    'x_fair_spin_idle_sleeper': dict(workers=2, fair=True, ops=(bulk(1),), threads=(sub(0),), expect=((0, V),)),
}
