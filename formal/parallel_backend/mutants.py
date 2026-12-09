"""Single-change mutants (M-07), negative controls and the reviewed failure manifest."""
from pathlib import Path

ENTRIES = {
    # ---- protocol: the signed T10-62 list
    'drop_wake': ('Omit the notify after publication', 'm01_parked_w2'),
    'single_wake': ('One notify_one per batch instead of notify_all', 'm02_parked_un2_w2'),
    'wait_without_recheck': ('Dequeue after a wake without re-checking the predicate', 'm01_ord_w1'),
    'double_claim': ('Claim by a store instead of a compare-exchange', 'm02_un2_w2'),
    'wrapping_cursor': ('Advance the cursor by b + c modulo SIZE_MAX + 1', 'm05_saturate_w2'),
    'non_atomic_publication': ('Link each record in its own critical section, counting credits as it goes', 'm02_un2_w2'),
    'publisher_held_credit': ('The publishing invocation holds a credit and releases it after notifying', 'm01_ord_w1'),
    'terminal_before_last_exit': ('Release the credit before the last execute returns', 'm02_un2_w1'),
    'record_read_after_terminal': ('Read the record after the terminal returned', 'm01_ord_w1'),
    'poll_after_terminal': ('A non-final activation polls again after its decrement', 'm02_un2_w2'),
    'read_terminal_data_after_destroy': ('Destroy the block before copying the terminal data', 'm01_ord_w1'),
    'claim_after_cancel': ('A winning cancel only sets the mark and leaves the cursor', 'm03_stop_un2_w2'),
    'cancel_after_final_claim': ('A cancel that reads b = n still sets the mark', 'm03_stop_un2_w1'),
    'credit_leak_on_stop': ('A winning canceller leaves without its decrement', 'm03_stop_un2_w1'),
    'drop_dequeue_decision': ('A claim-free poll that saw stop does not write the mark', 'm03_ord_stop_w1'),
    'second_count_load': ('Decide finality by loading the count after the decrement', 'm02_un2_w2'),
    're_entry_under_lock': ('Allocate the spill while holding the queue mutex', 'm01_spill_w1'),
    'weak_cursor_cas': ('Weak cursor compare-exchange with unbounded spurious failure', 'm02_un2_w1'),
    # ---- start (T8): round-1 additions
    'launch_retry_after_success': ('Launch the remaining slots after a partial start', 'm04_middle_t3'),
    'fast_path_mid_attempt': ('An arrival during an attempt proceeds on the workers launched so far', 'm04_two_submitters_t2'),
    'election_without_acquire': ('The election exchange releases but does not acquire', 'm04_slot0_transient_other'),
    'election_failure_parks': ('A failed election waits for the observed phase to change', 'm04_two_submitters_t2'),
    'weak_election_stutter': ('A weak election retries weakly without bound', 'm06_fair_weak_start'),
    'inner_error_resets_phase': ('The re-entrant inner error stores IDLE, wakes and clears the mark', 'm04_reenter_block'),
    'unconditional_mark_clear': ('The owner clears the mark without comparing', 'm04_handoff_reenter'),
    # ---- round 2, from the fidelity review
    'no_notify_after_ready': ('No notify_all on the phase after the release store of READY', 'm04_two_submitters_t1'),
    'no_notify_after_idle': ('No notify_all on the phase after the release store of IDLE', 'm04_two_waiters_retry_t1'),
    'entry_written_after_construction': ('The worker entry data is written after std::thread construction', 'm04_first_t2'),
    'split_publication_preaccounted': ('One record per critical section with the credit count k from the start', 'm02_un2_w2'),
    'prepublication_poll': ('The publishing invocation polls before publication and completes with stopped', 'm03_prestop_un2_w2'),
    # ---- round 2, from the mutation-adequacy probe: queue and lifetime
    'link_outside_lock': ('Append the batch after releasing the queue mutex (unlock moved one line up)', 'm01_ord_w1'),
    'notify_via_block': ('Reach the condition variable through the header after the unlock', 'm01_ord_w1'),
    'skip_notify_on_worker': ('Skip the notify when the publishing invocation runs on a pool worker', 'm06_nested_exec_w2'),
    'activate_under_lock': ('Run the record activation before releasing the queue mutex', 'm01_ord_w1'),
    'retire_without_acquire': ('Credit decrement fetch_sub(1, release): the final activation does not acquire', 'm02_un2_w2'),
    'free_after_terminal': ('Free the spill after the terminal returns, from the copied locals', 'm01_spill_w1'),
    # ---- start
    'wake_assumes_ready': ('After the phase wait returns, proceed as READY without re-reading the phase', 'm04_slot0_transient_other'),
    'ready_before_count': ('Release-store READY before the plain write of W', 'm04_two_submitters_t1'),
    'partial_publishes_target': ('Publish W = T instead of the launched count w', 'm04_middle_t3'),
    'reentry_by_any_mark': ('Treat any installed attempting mark as re-entry, not only the own identity', 'm04_two_submitters_t2'),
    'error_before_phase_store': ("The observer's set_error runs before the owner's phase store, wake and mark clear", 'm04_slot0_transient_same'),
    'detach_in_launch_try': ('A throwing detacher reaches the launch handler: slot uncounted, launching stops, set_error', 'm04_detach_fails'),
    # ---- bulk
    'poll_hoisted_out_of_loop': ('Poll once per activation; the claim loop retries and continues without polling', 'm03_held_item_un2_w1'),
    'skip_execute_on_late_stop': ('Poll again after a won claim and, on stop, cancel and leave without the execute', 'm03_stop_un2_w1'),
    'cancel_cas_stale_expected': ('The cancel exchange takes a copy of b, so a failure never refreshes b', 'm03_prestop_un2_w2'),
    'mark_after_own_retire': ('The winning canceller writes the stopped mark after its own decrement', 'm03_stop_un2_w2'),
    'zero_count_runs_claim_loop': ('Dispatch on the bulk virtual instead of n >= 1, so n = 0 runs the claim loop', 'm03_zero_stop_w1'),
    'ceil_div_overflow': ('Record count q = (n + c - 1) / c, which wraps near SIZE_MAX', 'm05_saturate_w2'),
}
CATALOG = {k: dict(description=v[0], killer=v[1], outcome='killed') for k, v in ENTRIES.items()}

# Negative controls.  Each names its input scenario; none overrides the scenario's contract
# (expect, ops, threads): a wrong contract is a scenario of its own in CONTROL_SCENARIOS.
CONTROLS = {
    'no_first_step': dict(scen='m01_ord_w1', fail=True,
                          reason='A-1 withheld: the launched worker never takes its first step'),
    'no_construction_handoff': dict(scen='m04_first_t2', fail=True,
                                    reason='S-3 withheld: the worker reads its entry data without the construction edge (sc_hb)'),
    'destroy_retained_on_failure': dict(scen='m04_core_transient', fail=True,
                                        reason='D1: a failed core construction destroys the retained slot block'),
    'destroy_slots_on_partial_failure': dict(scen='m04_middle_t3', fail=True,
                                             reason='D1: a partial start destroys the thread objects already constructed'),
    'destroy_joinable_on_detach_failure': dict(scen='m04_detach_fails', fail=True,
                                               reason='D1: the joinable handle left by a throwing detach is destroyed'),
    'destroy_identity_on_failure': dict(scen='m04_slot0_persistent', fail=True,
                                        reason='D1: the identity object is destroyed after a failed attempt'),
    'outside_contract_cx1': dict(scen='x_cx1_two_submitters_t2', fail=True,
                                 reason='T8-56: code inside the attempt waits for the other thread, which is submitting'),
    'expect_value_only': dict(scen='x_stop_un2_w1_value_only', fail=True,
                              reason='The channel oracle rejects a reachable stopped terminal under a value-only contract'),
    'expect_stopped_only': dict(scen='x_stop_un2_w1_stopped_only', fail=True,
                                reason='The channel oracle rejects a reachable value terminal under a stopped-only contract'),
    'outward_without_wait': dict(scen='m03_translated_ord_w1', fail=True,
                                 reason='F1: the outward completion does not wait for a running forwarder'),
    'fair_spin_idle_sleeper': dict(scen='x_fair_spin_idle_sleeper', fail=True,
                                   reason='L1: a spinning activation beside an unnotified sleeper is a fair cycle, not contention'),
    'unbounded_spurious_unfair': dict(scen='m06_repeated_wake_w2', fail=False,
                                      reason='Reported, not failed: the witnessed mutex-contention walk is outside T10-65'),
}


def failure_manifest():
    rows = [s for s in Path(__file__).with_name('sensitivity.txt').read_text().splitlines() if s and not s.startswith('#')]
    if rows != sorted(set(rows)):
        raise ValueError('unsorted sensitivity')
    return frozenset(rows)


def declared(t):
    fail = t['name'] in failure_manifest()
    if t['control'] and fail != CONTROLS[t['control']]['fail']:
        raise ValueError('control declaration mismatch')
    return fail
