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
    # ---- I1a model update: the 24 mutants of the round-2 re-probe (MUTATION-ADEQUACY-R2.md)
    # start lens
    'idle_path_keeps_mark': ('__publish_idle omits __clear_owner(): a failed owner leaves its identity in the mark', 'm04_stale_mark_resubmit_t1'),
    'inner_error_clears_mark': ('The re-entry branch calls __clear_owner() before throw __reentry{}', 'm04_reenter_resubmit'),
    'ready_notify_one': ('__publish_ready wakes the phase waiters with notify_one instead of notify_all', 'm04_two_waiters_ready_t1'),
    'detach_failure_ends_launch': ('The detacher handler counts the started worker and breaks out of the launch loop', 'm04_detach_fails'),
    'election_failure_relaxed': ('Election compare-exchange with failure order relaxed instead of acquire', 'm04_two_submitters_t1'),
    'core_pointer_before_construction': ('__core_ is assigned the storage address before the core construction call that may throw', 'm04_core_transient'),
    # queue lens
    'spin_before_wait': ('Back-off between the emptiness test and the wait: unlock, spin, re-lock, wait without re-testing', 'm01_ord_w1'),
    'pop_outside_lock': ('Unlink the head record after releasing the queue mutex (worker unlock moved one line up)', 'm01_ord_w2'),
    'credits_init_one': ('Initialize the credit count to 1 (the claim-free constant) instead of k', 'm02_un2_w2'),
    'retire_load_store': ('Credit decrement as (__credits_ = __credits_ - 1) == 0: a load and a separate store', 'm02_un2_w2'),
    'final_by_last_claim': ('The activation that executed the chunk ending at n leaves and finishes, whatever its decrement returns', 'm02_un2_w2'),
    'nested_publisher_helps': ('A publishing invocation on a pool worker runs one queued record after its notify, before returning', 'm06_nested_exec_w1'),
    # bulk lens
    'failed_claim_skips_poll': ('A failed claim exchange re-reads the cursor and retries without polling', 'm03_failed_claim_after_request_w2'),
    'first_poll_after_claim': ('The loop polls at the bottom: the first claim attempt precedes the first poll', 'm03_prestop_un2_w2'),
    'execute_unclamped_end': ('The claim uses e = b + min(c, n - b) but execute receives (b, b + c)', 'm02_ch3_w2'),
    'clamp_after_add': ('Claim end e = min(b + c, n), which wraps near SIZE_MAX', 'm05_saturate_w2'),
    'cancel_by_store': ('The cancel decides on its read (b < n) and commits by a plain store of n', 'm03_stop_un2_w2'),
    'cleanup_polls': ('The final activation completes stopped if the mark is set or a fresh poll sees stop', 'm03_ord_stop_w1'),
    # lifetime lens
    'dereg_after_wait': ('The proxy terminal waits for a running forwarder, then commits the removal', 'm03_translated_ord_w1'),
    'dereg_wait_relaxed': ("The removal's wait observes the forwarder's return without acquiring", 'm03_translated_ord_w1'),
    'final_repolls_in_cleanup': ('The final activation computes the channel as __stopped_ || __poll()', 'm03_stop_un2_w1'),
    'detach_failure_relaunches_slot': ('++__private inside the detacher try: a throwing detach relaunches the same slot', 'm04_detach_fails'),
    'core_rebuilt_on_retry': ('No "if (__core_ == nullptr)": every attempt constructs a core in __core_storage_', 'm04_slot0_transient_same'),
    'waiter_shares_failure': ("A waiter that sees IDLE after its wait rethrows the failed attempt's exception", 'm04_slot0_transient_other'),
    # ---- I1a model update: carried obligations (cleanup accounting, D2 for the slot block)
    'spill_flag_read_after_destroy': ('__finish reads __spilled_ from the header after std::destroy_at(this)', 'm01_ord_w1'),
    'slot_block_reallocated_on_retry': ('No "if (__slots_ == nullptr)": every attempt allocates a slot block', 'm04_slot0_transient_same'),
    # ---- I1a-M2: the round-2 counterexamples of the poll-accounting and phase-selection families
    'discarded_second_query': ('A claim-free activation makes a query, discards its result, and then makes the dequeue query', 'm01_ord_w1'),
    'skip_poll_after_park': ('A worker that has parked before retires a claim-free activation without any query', 'm01_ord_w1'),
    'ready_zero_after_slot0_throw': ('The launch handler publishes READY also when no worker was launched: READY(0)', 'm03_start_fail_stopped'),
    'idle_after_positive_slot_throw': ('The launch handler publishes IDLE also when workers are already running', 'm04_slot1_throw_single_t2'),
    # ---- I1a-M2, probe survivors (poll family): the activation's own duties around its own release
    'cf_mark_after_own_retire': ('Claim-free: the stopped mark is written after the activation\'s own decrement', 'm03_ord_stop_w1'),
    'cf_decision_in_local': ('Claim-free: no mark is written; the poll result travels to the cleanup in a local', 'm03_ord_stop_w1'),
    'final_count_recheck': ('After fetch_sub returned 1 the count is loaded again as a second finality condition', 'm01_ord_w1'),
    'cf_release_by_store': ('Claim-free: the credit is released by a relaxed store of 0, with no read-modify-write', 'm01_ord_w1'),
    'cf_token_kept_past_decrement': ('The token of the dequeue poll is kept and sampled again after the decrement', 'm03_ord_stop_w1'),
    'translated_sample_under_queue_mutex': ('The sample of the split first translated query runs under the queue mutex', 'm03_translated_ord_w1'),
    'final_cursor_read': ('The cleanup reads the cursor after the final activation\'s own decrement', 'm01_ord_w1'),
    # ---- I1a-M2, probe survivors (start family): the start duties, judged at the calls of the attempt
    'launcher_retried_once': ('The launch handler calls the launcher for the same slot once more', 'm04_middle_t3'),
    'target_resampled_every_attempt': ('Every attempt samples hc and stores T again', 'm04_slot0_transient_other'),
    'slot_block_allocated_before_T': ('The slot block is allocated before T is sampled', 'm04_first_t2'),
    'unallocated_slot_block_retained': ('The block pointer is set before the allocation that throws and is reused', 'm04_block_transient'),
    'phase_wake_after_owner_publication': ('The wake and the compare-and-clear run after the owner\'s own publication', 'm04_first_t2'),
    'election_success_acquire_only': ('The election succeeds with memory_order_acquire: no release half', 'm04_first_t2'),
    'attempting_mark_after_hc_sample': ('The attempting mark is installed after the hc sample', 'm04_first_t2'),
    # ---- I1a-M2, probe survivors (fair family)
    'weak_cancel_cas': ('The cancel exchange is weak: it can fail on an unchanged cursor and retry forever', 'm03_stop_un2_w1'),
    'nested_notify_one': ('A publishing invocation on a pool worker calls notify_one', 'm06_nested_term_w3'),
    'nested_handoff_wait': ('A publishing invocation on a pool worker waits until an idle worker took its records', 'm06_nested_term_w2'),
    # ---- I1a-M2, probe survivors (other rows)
    'batch_linked_at_head': ('The batch is linked in front of the head of the queue', 'm01_two_ord_w2'),
    'take_from_tail': ('The worker unlinks the most recently linked record', 'm02_one_worker_two_records'),
    'init_under_queue_mutex': ('The header is initialized inside the queue critical section', 'm01_ord_w1'),
    'fast_path_takes_queue_lock': ('A submission that reads READY locks and unlocks the queue mutex', 'm01_ord_w1'),
    'spill_although_fit': ('The fit test never succeeds: every operation allocates a spill', 'm01_ord_w1'),
    'spill_allocated_twice': ('The spill path allocates twice and frees once', 'm01_spill_w1'),
    'worker_entry_reads_core_pointer': ('Worker entry reads the engine\'s unpublished core pointer', 'm04_first_t2'),
    'worker_waits_ready_at_entry': ('Worker entry waits on the phase until it is READY', 'm04_first_t2'),
    # ---- I1a-L Part B′
    'retained_block_recheck': ('H2: the retained-block branch may read `__slots_` again, without an allocator call', 'm04_core_transient'),
    'retained_target_recheck': ('H2: the retained-target branch may test `__target_` again, without sampling', 'm04_core_transient'),
    'retained_core_recheck': ('H2: the retained-core branch may read `__core_` again, without a constructor call', 'm04_slot0_transient_same'),
    'publisher_polls_until_taken': ('V10: the publisher polls the queue until its record is taken', 'm01_ord_w1'),
    'publisher_polls_until_deadline': ('V10b: the publisher polls the queue until its record is taken or the deadline passes', 'm01_ord_w1'),
    'publisher_polls_before_notify': ('V18: after unlocking an initially empty queue, the publisher polls for removal before notifying, at most twice', 'm06_nested_term_w1'),
    'publisher_waits_terminal_or_deadline': ('V10b: the publisher waits for the operation terminal or a deadline', 'm01_ord_w1'),
    'nested_wait_child_terminal': ('v5: a publisher on a worker with a parked peer waits for the child terminal', 'm06_nested_term_w2'),
    'nested_wait_child_terminal_queued': ('v5b: a publisher on a worker with a parked peer waits for the child terminal if still queued', 'm06_nested_term_w2'),
    'nested_wait_child_terminal_ret_kept': ('v5c: the nested publisher waits for the child terminal before its existing return', 'm06_nested_term_w2'),
    'idle_store_relaxed': ('H11/V09: the failed attempt stores IDLE with memory_order_relaxed', 'm04_weak_retry_t1'),
    # ---- I1b: construction, queue ownership, publication and allocation
    'detach_before_launch': ('Invoke the detacher before slot zero has been constructed', 'm04_detach_fails'),
    'detach_failed_slot': ('Detach the very slot whose launcher just threw', 'm04_slot1_throw_single_t2'),
    'h6_peek_after_unlock': ('Read the queue predicate again after unlocking, before activation', 'm01_ord_w1'),
    'duplicate_batch_record': ('Link one record twice and omit the last record of the batch', 'm02_one_worker_two_records'),
    'h9_spill_retry_once': ('Retry a failed spill allocation once before delivering an error', 'm03_bulk_spill_once'),
    # ---- I1b: bulk sizing, query results, loop successors and frontend timing
    'truncate_record_count': ('Drop a partial final chunk from the record quota', 'm02_ch3_w2'),
    'short_chunk': ('Claim only one index even with a larger chunk and enough work', 'm02_ch3_w2'),
    'nullopt_reads_stop': ('Return stop when the query produced no token', 'm04_last_t2_waiter'),
    'repoll_exhausted': ('Re-enter the loop on an exhausted cursor read', 'm02_un2_w1'),
    'repoll_won_cancel': ('Re-enter the loop after a successful cancel and mark', 'm03_held_item_un2_w1'),
    'repoll_lost_cancel': ('Re-enter the loop after the cancel read found n', 'm03_stop_un2_w1'),
    'repoll_failed_cancel_cas': ('Poll again instead of acting on the failed cancel exchange observation', 'm03_prestop_un2_w2'),
    'dereg_at_poll_return': ('Remove the translated registration at poll return before proxy terminal entry', 'm03_translated_ord_w1'),
    'discard_retire_result': ('V04: discard the decrement result and always enter cleanup', 'm02_one_worker_two_records'),
}
CATALOG = {k: dict(description=v[0], killer=v[1], outcome='killed') for k, v in ENTRIES.items()}

# Negative controls.  Each names its input scenario; none overrides the scenario's contract
# (expect, ops, threads): a wrong contract is a scenario of its own in CONTROL_SCENARIOS.
CONTROLS = {
    'reverse_fresh_batch': dict(scen='x_reverse_batch', fail=False,
                                reason='The complete new batch is appended in descending storage order, then dequeued FIFO'),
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
    'fair_spin_through_poll': dict(scen='x_fair_spin_through_poll', fail=False,
                                   reason='Passing scope control: a claim loop that repeats through the proxy poll makes a foreign call on every round'),
    'no_identity_reuse_edge': dict(scen='x_identity_reuse_no_edge_t1', fail=True, mode='sc_stale',
                                   reason='M-08 without the platform reliance: a caller with a recycled identity reads the '
                                          'terminated owner\'s install and gets a false re-entry error (S5)'),
    'receiver_only_credit_chain': dict(scen='m02_un2_w2', fail=True, mode='sc_hb',
                                       reason='HB2: a release-only decrement with the block and mark accesses withheld: only the '
                                              'receiver witness can fail'),
    'delayed_first_activation_access': dict(scen='m02_one_worker_two_records', fail=True,
                                            reason='H1: a delayed access of a worker\'s first activation while it holds another record'),
    # ---- review round 1 of the I1a update
    'extra_poll_under_final_right': dict(scen='m01_ord_w1', fail=True,
                                         reason='H3: the final activation makes a second, always-negative query after releasing '
                                                'its record credit; the final right does not authorize it'),
    'partial_ready_without_launcher_throw': dict(scen='m04_detach_then_launch_t2', fail=True,
                                                 reason='W4: the detach failure ends the launch loop, so READY(1) is stored although '
                                                        'the launcher fault configured at slot 1 was never executed'),
    'wrong_outward_channel': dict(scen='m03_translated_ord_w1', fail=True,
                                  reason='CH: after a correctly waited-for forwarder the frontend delivers stopped outward '
                                         'although the backend committed value'),
    'fair_longer_empty_queue_loop': dict(scen='x_fair_longer_empty_queue_loop', fail=False,
                                         reason='Passing classifier control: a longer loop over the empty queue is the same '
                                                'contention exception, not a fair drain failure'),
    'weak_retry_losing_then_fresh': dict(scen='x_weak_retry_losing_then_fresh_t1', fail=False, mode='sc',
                                         reason='Negative witness: a losing strong continuation followed by a fresh election does '
                                                'not earn the strong-retry coverage'),
    'resubmit_winner_reversed': dict(scen='x_stale_mark_resubmit_reversed_t1', fail=False, mode='sc',
                                     reason='Negative witness: with the callers reversed the resubmission history is not earned'),
    'indivisible_first_registration': dict(scen='x_translated_ord_indivisible_w1', fail=False,
                                           reason='Negative witness: an indivisible first registration and sample cannot reach '
                                                  'stopped with the forwarder still running at the removal'),
    # ---- I1a-M2
    'predicate_respin_holding_mutex': dict(scen='x_fair_predicate_respin', fail=True,
                                           reason='L1: inside a component that also holds the excused contention loop, a worker '
                                                  're-tests the empty predicate forever while holding the mutex (finding C)'),
    'indivisible_first_registration_stale': dict(scen='x_translated_ord_indivisible_w1', fail=False, mode='sc_stale_hb',
                                                 reason='O-M-E: the indivisible control with stale loads; the registering thread '
                                                        'samples the request it has just reflected'),
    'late_free_on_fit': dict(scen='m01_ord_w1', fail=False,
                             reason='Passing fit control: with no spill, "free after the terminal" is the base order (nothing is freed)'),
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
