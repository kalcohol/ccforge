"""Queue/join protocol of the default parallel scheduler backend (signed T8, T10).

Explicit-state model for the pilot archive (I1-M, updated for the I1a lock).  Threads run scripts
of small steps; every step is one shared access or one indivisible library
operation.  Start (T8) uses a release/acquire phase with registered waiters and
an explicit notification; the queue is a mutex and a condition variable; an
operation block carries an atomic cursor, an atomic credit count and a plain
stopped mark.

Oracle state is kept apart from the implementation state it judges: record
credits (cred, fin), claimed intervals (claims), the cleanup order (cl), the
per-attempt event record (att), the last receiver access of every activation
(rclk), facts (what a poll saw, which cursor transition won, which fault a
submission observed) and history witnesses (wit).  Rights are keyed by the
activation (operation, record), never by the thread that runs it.  They are written through helpers on the
common path only; self_tests.py rejects a helper call under a mutant or control
branch.
"""
import ast
import copy
from types import SimpleNamespace
from engine.memory import Memory, put, change, synchronization

C = None
mem = None
COV = set()
STEPPER = ''              # the stepper that is executing the current step (set by execute)
BAD = frozenset()
# Calls out of the backend (T10-65 counts them): a submission, the proxy (poll, items, terminals),
# the policy (target, allocation, core, launcher, detacher), replaceable allocation, and everything
# a script does.  Mutex, condition variable and atomic operations are the backend's own steps.
FOREIGN = ('submit', 'poll', 'poll_obs', 'poll_ret', 'exec', 'exec_ret', 'terminal', 'sample_T', 'alloc_block',
           'make_core', 'launch', 'detach', 'spill', 'cl_free', 'stop', 'fwd_begin', 'fwd_end', 'dereg', 'dereg_wait',
           'outward', 'signal', 'await', 'exit', 'reuse')

# Source anchors shared by the runner and --check-source. A step can span
# several expressions, joined by " || ". The five bulk actions are now live.
PLANNED = {
    'submit': ('__engine::__enqueue | const std::size_t __workers = __admit();', 'T8-10/11/43: a publishing invocation begins'),
    'ph_load': ('__engine::__admit | __phase_t __seen = __phase_.load(std::memory_order_acquire);', 'T8-10/11/43: dispatch on the observed phase'),
    'elect': ('__engine::__admit | __phase_.compare_exchange_strong(__seen, __phase_t::__attempting, std::memory_order_acq_rel, std::memory_order_acquire)', 'T8-11, S-2: the election RMW'),
    'own_load': ('__engine::__admit | if (__owner_.load(std::memory_order_relaxed) == __self)', 'T8-38, T8-47: read the owner mark'),
    'inner_error': ('__engine::__admit | throw __reentry{};', 'T8-47, S-4: re-entry, no phase store, no wake'),
    'ph_wait': ('__engine::__admit | __phase_.wait(__phase_t::__attempting, std::memory_order_acquire);', 'T8-43, S-5: compare and park while ATTEMPTING'),
    'ph_wake': ('__engine::__admit | __phase_.wait(__phase_t::__attempting, std::memory_order_acquire);', 'T8-43: a notified waiter compares again'),
    'mark_set': ('__engine::__attempt | __owner_.store(__self, std::memory_order_relaxed);', 'T8-38: install the owner identity'),
    'sample_T': ('__engine::__attempt | __target_ = __sample_target(__policy_);', 'J-T8-1: sample T once'),
    'alloc_block': ('__engine::__attempt | __slots_ = __allocate_slots(__target_);', 'J-T8-2: slot block, retained once allocated'),
    'make_core': ('__engine::__attempt | __core_ = __policy_.__make_core(__core_storage_);', 'J-T8-2: core, retained once constructed'),
    'launch': ('__engine::__attempt | __policy_.__launch(__slots_[__private], *__core_, __private, __worker_main);', 'T8-11, S-3: std::thread constructed in its slot'),
    'detach': ('__engine::__attempt | __policy_.__detach(__slots_[__private]);', 'T8-17: a throwing detach is swallowed'),
    'w_write': ('__engine::__publish_ready | __workers_ = __private;', 'T8-41: the plain write of W'),
    'pub_ready': ('__engine::__publish_ready | __phase_.store(__phase_t::__ready, std::memory_order_release);', 'T8-41, S-1: one release store of READY'),
    'pub_idle': ('__engine::__publish_idle | __phase_.store(__phase_t::__idle, std::memory_order_release);', 'T8-13, S-2: release store of IDLE'),
    'ph_notify': ('__engine::__publish_ready | __phase_.notify_all(); || __engine::__publish_idle | __phase_.notify_all();', 'T8-13/41, S-5: wake every phase waiter'),
    'mark_clear': ('__engine::__clear_owner | __owner_.compare_exchange_strong(__mine, __no_owner, std::memory_order_relaxed);', 'T8-38: compare-and-clear'),
    'size': ('__engine::__prepare | const std::size_t __chunk = __chunked ? (std::max)(std::size_t{1}, (__n / __workers) / 4) : 1; || __engine::__prepare | const std::size_t __quota = __n == 0 ? 1 : __n / __chunk + (__n % __chunk != 0); || __op_block::__size | if (__k > (__limit - sizeof(__header)) / sizeof(__record)) || __engine::__prepare | const std::size_t __k = __quota < __workers ? __quota : __workers;', 'T10-02/03/07: checked sizing'),
    'spill': ('__engine::__prepare | __base = ::operator new(__bytes, std::align_val_t{alignof(__op_block)});', 'T10-05: one spill allocation, no lock held'),
    'init': ('__engine::__prepare | __header* const __hdr = __construct_block(__base, __k); || __engine::__prepare | __hdr->__credits_.store(__k, std::memory_order_relaxed); || __engine::__prepare | __rec[__i].__hdr_ = __hdr;', 'T10-09: header and every record before publication'),
    'q_lock': ('__engine::__publish | std::unique_lock __lk{__core.__mtx_};', 'T10-09: queue mutex for the batch'),
    'link': ('__engine::__publish | __core.__queue_.__append(__first, __last);', 'T10-09: all k records as one batch'),
    'q_unlock': ('__engine::__publish | __lk.unlock();', 'T10-09: the unlock ends the publishing access'),
    'notify': ('__engine::__publish | __core.__cv_.notify_all();', 'T10-11: mandatory wake on immortal state'),
    'ret': ('model-only: the backend virtual returns', 'T10-11: the publishing invocation returns'),
    'enter': ('__engine::__worker_main | __core.__run(__slot);', 'S-3, A-1: first step of a launched worker reads its entry arguments'),
    'pop': ('__core::__run | std::unique_lock __lk{__mtx_};', 'T10-12/14: lock the queue'),
    'pred': ('__core::__run | while (__queue_.__empty())', 'T10-12: predicate under the mutex'),
    'wait': ('__core::__run | __cv_.wait(__lk);', 'T10-12: atomic unlock-and-wait'),
    'wake': ('__core::__run | __cv_.wait(__lk);', 'T10-12: re-acquire and re-check'),
    'take': ('__core::__run | __record* const __rec = __queue_.__pop_front();', 'T10-14: unlink the head record'),
    'w_unlock': ('__core::__run | __lk.unlock();', 'T10-14: release before touching the operation'),
    'act': ('__core::__run | __rec->__hdr_->template __activate<_Policy>();', 'J-T10-6: a record activation begins'),
    'poll': ('__header::__poll | const auto __tok = __r_->template try_query<std::inplace_stop_token>(std::get_stop_token); || __header::__poll | return __tok && __tok->stop_requested();', 'T10-15: one fresh poll'),
    'poll_obs': ('__header::__poll | const auto __tok = __r_->template try_query<std::inplace_stop_token>(std::get_stop_token); || __header::__poll | return __tok && __tok->stop_requested();', 'T10-15, T10-64 (b): inside an open poll: the first registration of a translated token, then the sample'),
    'poll_ret': ('__header::__poll | return __tok && __tok->stop_requested();', 'T10-64 (b): an open poll returns'),
    'rdcur': ('__header::__run_bulk | std::size_t __b = __cursor_.load(std::memory_order_acquire);', 'T10-18 (3): read the cursor'),
    'claim': ('__header::__run_bulk | __cursor_.compare_exchange_strong(__b, __e, std::memory_order_acq_rel, std::memory_order_acquire)', 'T10-18 (4): the claim'),
    'exec': ('__header::__run_bulk | __items_->execute(__b, __e);', 'T10-18 (4): execute outside every lock'),
    'exec_ret': ('model-only: execute returns', 'A-3: the item returns'),
    'cancel': ('__header::__cancel | std::size_t __b = __cursor_.load(std::memory_order_acquire);', 'T10-21: read for the cancel'),
    'cancel_cas': ('__header::__cancel | __cursor_.compare_exchange_strong(__b, __n_, std::memory_order_acq_rel, std::memory_order_acquire)', 'T10-21: the cancel; a failure is the re-read'),
    'mark': ('__header::__set_stopped | __stopped_ = true;', 'J-T10-2: mark written before the own decrement'),
    'retire': ('__header::__retire | const auto __old = __credits_.fetch_sub(1, std::memory_order_acq_rel); || __header::__retire | return __old == 1;', 'T10-29: the only finality test'),
    'recount': ('model-only: mutant second load of the credit count', 'mutant only'),
    'cl_read': ('__header::__finish | const bool __stopped = __stopped_; || __header::__finish | __proxy* const __r = __r_; || __header::__finish | const bool __spilled = __spilled_; || __header::__finish | void* const __base = __base_; || __header::__finish | const std::size_t __k = __k_; || __header::__finish | __record* const __rec = __records_;', 'T10-31 (1)(2): copy channel, r, spill flag, base, record count, record pointer'),
    'cl_destroy': ('__header::__finish | std::destroy_n(__rec, __k); || __header::__finish | std::destroy_at(this);', 'T10-31 (3): end of the record and header lifetimes'),
    'cl_free': ('__header::__finish | ::operator delete(__base, std::align_val_t{alignof(__op_block)});', 'T10-31 (4): free the spill'),
    'terminal': ('__header::__finish | __stopped ? __r->set_stopped() : __r->set_value(); || __engine::__enqueue | __r.set_error(std::current_exception());', 'T10-31 (5), T10-36: the backend terminal (worker) or the caller-side error'),
    'cl_flag': ('model-only: mutant read of the spill flag after the destruction', 'mutant only'),
    'rec_read': ('model-only: mutant read of the record after the terminal', 'mutant only'),
    'stop': ('model-only: request_stop on the source behind the proxy', 'script: a stop request'),
    'fwd_begin': ('model-only: the frontend forwarder starts (locked adapter)', 'script: translated request'),
    'fwd_end': ('model-only: the frontend forwarder returns', 'script: translated request'),
    'dereg': ('model-only: the frontend proxy terminal commits the removal of its registration', 'T10-35/51: no new callback afterwards'),
    'dereg_wait': ('model-only: the removal waits for a running forwarder', 'T10-35/51: the locked adapter wait'),
    'outward': ('model-only: the frontend completes outward; the receiver may destroy itself', 'T10-51: after the removal, on the committed channel'),
    'exit': ('model-only: a scripted thread terminates', 'script: M-08, [thread.thread.id]/1'),
    'reuse': ('model-only: first step of a thread created with a terminated thread\'s identity', 'script: M-08, the platform reliance'),
    'signal': ('model-only: scenario choreography', 'script'),
    'await': ('model-only: scenario choreography or a held callback', 'script'),
}
# The per-landing step set (the plan's lock map: "source.lock restricted to the steps whose
# fragments exist").  The landing set changes source qualification only, not the model
# catalogue, the step identities or the transitions.  Add these five references in I1b.
I1B_SOURCE_STEPS = frozenset(('rdcur', 'claim', 'exec', 'cancel', 'cancel_cas'))
I1A_SOURCE_STEPS = frozenset(a for a, (ref, _) in PLANNED.items() if ' | ' in ref) - I1B_SOURCE_STEPS
SOURCE_STEPS = I1A_SOURCE_STEPS | I1B_SOURCE_STEPS
SOURCE_LOCKED = True


def step_lines(action, ref):
    if SOURCE_LOCKED or ' | ' not in ref:
        return ref
    return 'planned ' + ref.replace(' || ', ' ;; ').replace(' | ', ' :: ')


STEPS = {a: SimpleNamespace(lines=step_lines(a, ref), desc=desc) for a, (ref, desc) in PLANNED.items()}

FIELDS = ('threads errors gone att pol tsamp fifo spl allocation predicate rclk pq relv cwin samp boot attempts attempting wpriv W slots joinable entered owner mutex_pub queue '
          'parked notified owe spur pwait pnote powe ops pubacc claims cred fin cl subm polling curobs terminals '
          'inside facts wit signals spawn fwd fsync dereg destroyed vc views hist accesses obligations inv').split()
# Oracle state; see the module docstring and self_tests.py.
PROTECTED = {'obligations', 'facts', 'wit', 'claims', 'cred', 'fin', 'cl', 'att', 'rclk', 'owe', 'powe', 'pq',
             'relv', 'cwin', 'samp', 'pol', 'tsamp', 'fifo', 'spl', 'inv', 'allocation', 'predicate'}
ORACLE_HELPERS = ('fact', 'witness', 'witness_move', 'claim_put', 'cred_put', 'fin_put', 'cl_step', 'att_new', 'att_stage',
                  'att_fault', 'att_report', 'rclk_put', 'pq_open', 'query_enter', 'query_done', 'query_act', 'loop_step',
                  'release_form', 'cancel_winner', 'sampled', 'policy_call',
                  'fifo_link', 'fifo_take', 'spill_alloc', 'spill_free', 'spill_enter', 'spill_return',
                  'queue_test', 'end_test',
                  'inv_open', 'inv_close', 'inv_call', 'inv_back', 'inv_notified')


class Cfg:
    def __init__(self, **kw):
        self.name = 'cfg'
        self.threads = ()          # scripts of the non-worker threads, in thread order
        self.ops = ()              # tuple of dicts, see scenarios.py
        self.workers = 1           # worker threads (slots); they follow the scripted threads
        self.prestart = True       # phase READY with every worker launched but not entered
        self.target = None         # T for a cold start (defaults to workers)
        self.faults = ()           # (attempt or '*', point)
        self.reenter = ()          # (attempt, point, op) : T8-47 re-entry from the owner
        self.ident = ()            # identity of scripted thread i (default: its own number); M-08 reuses one
        self.attempt_wait = ()     # (attempt, point, signal): the owner waits inside the attempt.  Choreography
                                   # when the signal cannot depend on the attempt; T8-56 (outside the contract) when it can
        self.worker_pre = ()       # (slot, ops) run by a worker before its first step
        self.spurious = 0          # spurious wake budget; -1 = unbounded until quiescence
        self.weak = False          # weak election compare-exchange (allowed alternative)
        self.fair = False          # run the fair-cycle analysis (sc only)
        self.size_max = 0          # nonzero: a small SIZE_MAX for the saturation scenario
        self.expect = ()           # (op, allowed channels)
        self.hb = False
        self.stale = False
        self.mut = ''
        self.control = ''
        self.required_coverage = ()
        self.forbidden_coverage = ()   # negative witnesses: tags that no history of this input may earn
        self.assert_coverage = True
        self.__dict__.update(kw)


class World:
    pass


def key(w):
    return tuple(getattr(w, f) for f in FIELDS)


def state(k):
    w = World()
    for f, v in zip(FIELDS, k):
        setattr(w, f, v)
    return w


def error(w, e):
    if e not in w.errors:
        w.errors += (e,)


def prepend(w, t, *ops):
    change(w, 'threads', t, tuple(ops) + w.threads[t])


# ---- layout helpers -------------------------------------------------------
def nscript():
    return len(C.threads)


def wthread(slot):
    return nscript() + slot


def is_worker(t):
    return t >= nscript()


PHASE = 0


def MARK():
    """The owner mark: an atomic thread identity, the last atomic object (T8-38)."""
    return 1 + 3 * len(C.ops)


def ident(t):
    """The std::thread::id of a thread.  Distinct for threads alive together; M-08 reuses a terminated one."""
    return C.ident[t] if t < len(C.ident) else t


def o_cursor(o):
    return 1 + 3 * o


def o_credit(o):
    return 2 + 3 * o


def o_stop(o):
    return 3 + 3 * o


def latest(w, obj):
    return w.hist[obj][-1][0]


def last(w, obj):
    return len(w.hist[obj]) - 1


# op state tuple: (block, r, k, c, spill, mark, linked, out)
#   block: 0 none, 1 alive, 2 destroyed;  spill: 0 none, 1 allocated, 2 freed;  linked: records linked so far
B_, R_, K_, C_, SP_, MK_, LK_, OUT_ = range(8)
# record credit holders (cred): a thread number, or one of
UNLINKED, QUEUED, RELEASED = -2, -1, -3


def opset(w, o, i, v):
    change(w, 'ops', o, put(w.ops[o], i, v))


def is_bulk(o):
    return C.ops[o]['kind'] != 'ordinary' and C.ops[o].get('n', 0) > 0


def published(w, o):
    return w.ops[o][K_] > 0 and w.ops[o][LK_] == w.ops[o][K_]


# ---- oracle helpers (common path only) --------------------------------------
def inv_open(w, t, o):        # the backend virtual is entered
    change(w, 'inv', t, w.inv[t] + ((o, '', 0),))


def inv_close(w, t, o):       # the invocation's last backend step
    if not w.inv[t] or w.inv[t][-1][0] != o:
        error(w, 'N8: a publishing invocation ends that is not the innermost open one of its thread (T10-11)')
        return
    change(w, 'inv', t, w.inv[t][:-1])


def inv_call(w, t, name):     # a foreign call entered and not returned (A-3)
    if w.inv[t]:
        change(w, 'inv', t, w.inv[t][:-1] + ((w.inv[t][-1][0], name, w.inv[t][-1][2]),))


def inv_back(w, t):           # that call returned or threw
    if w.inv[t] and w.inv[t][-1][1]:
        change(w, 'inv', t, w.inv[t][:-1] + ((w.inv[t][-1][0], '', w.inv[t][-1][2]),))


def inv_notified(w, t, o):    # the invocation made its queue notify call (T10-11)
    if w.inv[t] and w.inv[t][-1][0] == o:
        change(w, 'inv', t, w.inv[t][:-1] + ((o, w.inv[t][-1][1], 1),))


def fact(w, name):
    if name not in w.facts:
        w.facts = tuple(sorted(w.facts + (name,)))


def witness(w, name):
    if name not in w.wit:
        w.wit = tuple(sorted(w.wit + (name,)))


def claim_put(w, o, value):
    change(w, 'claims', o, value)


def cred_put(w, o, j, holder):
    change(w, 'cred', o, put(w.cred[o], j, holder))


def witness_move(w, old, new):
    """Replace a pending witness by what became of it on this history."""
    w.wit = tuple(sorted((set(w.wit) - {old}) | ({new} if new else set())))


def fin_put(w, o, holder):
    """The final right: (thread, record) of the final activation; NOBODY before it and after terminal entry."""
    change(w, 'fin', o, holder)


def att_open(w, t):
    """Index of the attempt of thread t that has not finished its compare-and-clear, or -1."""
    for i in range(len(w.att) - 1, -1, -1):
        if w.att[i][0] == t and w.att[i][2] < 3:
            return i
    return -1


def att_new(w, t, o):
    """An election won: (owner thread, submission, stage, stored phase, executed fault).  The fault
    is '' or the policy call that threw on this attempt: 'block', 'core' or 'launch.<slot>'."""
    w.att += ((t, o, 0, '', ''),)
    w.pol = ()


def policy_call(w, t, name):
    """The start duties, judged at each call of the attempt itself (T8-11, T8-14, T8-58, J-T8-1, J-T8-6):
    'T' (the hc sample), 'block', 'core', 'launch.<i>', 'detach.<i>'.  pol is the list of the calls
    this attempt has made; tsamp counts the hc samples of the whole run."""
    i = att_open(w, t)
    if i < 0 or w.att[i][2] != 0:
        error(w, 'S7: a policy call outside the caller\'s own attempt in progress (T8-11)')
        return
    if latest(w, MARK()) != ident(t):
        error(w, 'S7: a step of the attempt without the owner\'s attempting mark installed (T8-11, J-T8-6)')
    if name in w.pol:
        error(w, 'S7: %s called twice in one attempt (T8-11, T8-14, T8-58)' % name)
    if name == 'T':
        if w.tsamp:
            error(w, 'S7: T computed again (J-T8-1, T8-52)')
        w.tsamp = 1
    elif not w.tsamp:
        error(w, 'S7: %s, a step that can fail, before T was computed (T8-11, J-T8-1)' % name)
    if name == 'core' and 'block' not in w.boot:
        error(w, 'S7: the core constructed before the slot block exists (T8-11)')
    if name.startswith('launch.'):
        slot = int(name.split('.')[1])
        if w.att[i][4]:
            error(w, 'S7: the launcher called after a policy call of this attempt threw: launching stops (T8-13, T8-14)')
        if slot != len(w.slots) or 'core' not in w.boot:
            error(w, 'S7: the launcher called out of the order core, slot 0, 1, ... (T8-11)')
        elif slot and w.pol[-1:] != ('detach.%d' % (slot - 1),):
            error(w, 'S10: next launch before the previous slot had its detach attempt (T8-17)')
    if name.startswith('detach.'):
        slot = int(name.split('.')[1])
        # A successful launcher constructs one joinable handle. Exactly its first detach
        # attempt consumes that eligibility, even if the handle then stays joinable.
        if (w.att[i][4] or w.slots[-1:] != (slot,) or w.pol[-1:] != ('launch.%d' % slot,)
                or slot in w.joinable or name in w.pol):
            error(w, 'S10: detach without a freshly constructed joinable slot of this attempt (T8-17/45/49)')
    w.pol += (name,)


def att_stage(w, t, need, then, what, kind=''):
    """T8-13/T8-41: every owner does store (1), notify (2), compare-and-clear (3), in that order, once each."""
    i = att_open(w, t)
    if i < 0 or w.att[i][2] != need:
        error(w, 'N1: %s outside the owner order store, notify, compare-and-clear of its own attempt (T8-13, T8-41)' % what)
        return
    rec = w.att[i]
    if need == 0 and tuple(p for p in w.pol if p.startswith('detach.')) != tuple('detach.%d' % s for s in w.slots):
        error(w, 'S10: phase store without one detach attempt per constructed slot (T8-17/45/49)')
    change(w, 'att', i, (rec[0], rec[1], then, kind or rec[3], rec[4]))


def att_fault(w, t, call):
    """A policy call of the attempt of thread t threw: recorded at the call, on the elected attempt."""
    i = att_open(w, t)
    if i >= 0:
        rec = w.att[i]
        change(w, 'att', i, rec[:4] + (call,))


def att_report(w, i):
    """The observer error of a failed attempt was delivered, after the owner's three events (stage 4)."""
    rec = w.att[i]
    change(w, 'att', i, (rec[0], rec[1], 4, rec[3], rec[4]))


def rclk_put(w, o, j, clock):
    change(w, 'rclk', o, tuple(sorted([x for x in w.rclk[o] if x[0] != j] + [(j, clock)])))


def cl_step(w, o, need, then, what):
    """T10-31: copy (1), destroy (2), optional free (3), terminal (4), in that order, once each."""
    if w.cl[o] != need:
        error(w, 'T6: cleanup order violated, %s at stage %d (T10-31)' % (what, w.cl[o]))
    change(w, 'cl', o, then)


def signal(w, name):
    if name not in w.signals:
        w.signals = tuple(sorted(w.signals + (name,)))


PUB = -1                 # "who" of the publishing invocation; an activation is named by its record index
NOBODY = (-1, -1)


def block_right(w, t, o, who):
    """The holder table, keyed by invocation or activation, never by thread alone: the publishing
    access of this submission's invocation, the live credit of this record's activation, or the
    final right of this activation (until terminal entry)."""
    if who == PUB:
        return w.subm[o] == t and o in w.pubacc
    return 0 <= who < len(w.cred[o]) and (w.cred[o][who] == t or w.fin[o] == (t, who))


def touch_block(w, t, o, who, write=False):
    if w.ops[o][B_] != 1:
        error(w, 'R1: operation block accessed outside its lifetime')
    if not block_right(w, t, o, who):
        error(w, 'H1: block accessed with no record credit, publishing access or final right of this activation (T10-09/11/29/30)')
    if C.control != 'receiver_only_credit_chain':
        mem.access(w, t, 'block.%d' % o, write)


def touch_r(w, t, o, who, end=False):
    """An access to r (and s); end=True is terminal entry, after which the receiver may destroy both."""
    if not w.ops[o][R_]:
        error(w, 'R2: r or s accessed after terminal entry')
    if not (block_right(w, t, o, who) or (who == PUB and w.subm[o] == t and w.ops[o][LK_] == 0)):
        error(w, 'H1: r accessed with no record credit, publishing access or final right of this activation (T10-29/30/33)')
    mem.access(w, t, 'r.%d' % o, end)
    if C.hb and who != PUB and not end:
        rclk_put(w, o, who, w.vc[t])


def poll_credit(w, t, o, j):
    """T10-16/17: a query is made under the live record credit of the polling activation itself.
    The final right is for the cleanup and the terminal; it authorizes no query."""
    if not (0 <= j < len(w.cred[o]) and w.cred[o][j] == t):
        error(w, 'H3: poll without the live record credit of this activation (T10-16/17, T10-29)')


# ---- poll accounting (T10-15/16/17/18/29): the oracle counts logical queries, it does not sample tags ----
# pq[o][j] = (entered, completed, result of the last completed query, due) for the activation of
# record j. After a bulk query is acted on, due names the required next event of that activation.
# A claim-free activation's counts are exact.  A bulk activation makes an unbounded number of queries
# (T10-18), so its counts saturate at one: what is judged for it is that every query is entered with
# the previous one completed and acted on, that every cursor read and cancel acts on its own fresh
# query, and that it retires having acted on its last one.  The result is dropped once acted on.
# One logical query is one call of the proxy: its entry, and for an open call (a held poll, the
# first query of a translated token) its registration, sample and return, are parts of that one query.
def pq_open(w, o, k):
    change(w, 'pq', o, ((0, 0, None, False),) * k)
    change(w, 'relv', o, (0,) * k)


def query_enter(w, o, j):
    """Entry of a query by the activation of record j.  The publishing invocation has no record:
    a poll before publication is P2's."""
    if not 0 <= j < len(w.pq[o]):
        return
    n, d, r, used = w.pq[o][j]
    if n != d:
        error(w, 'PQ3: a query entered while the previous query of the same activation is open (T10-15)')
    if n >= 1 and (not is_bulk(o) or not used):
        error(w, 'PQ1: a second query by a claim-free activation, or a query although the result of the previous '
                 'one was not acted on (T10-16, T10-18)')
    if used and used != 'poll':
        error(w, 'PQ7: loop poll while the activation owes %s (T10-18/21)' % used)
    change(w, 'pq', o, put(w.pq[o], j, (1, 0, None, False) if is_bulk(o) else (n + 1, d, r, used)))


def query_done(w, t, o, j, seen):
    sample = w.samp[t]
    change(w, 'samp', t, None)
    if not 0 <= j < len(w.pq[o]):
        return
    if C.ops[o].get('token', 'none') == 'none':
        if sample is not None or seen:
            error(w, 'PQ6: a nullopt query sampled a token or reported stop (T10-15)')
    elif sample != (o, bool(seen)):
        error(w, 'PQ6: a query returned something other than the report its own sample of the token gave, or '
                 'returned without sampling (T10-15)')
    n, d, r, used = w.pq[o][j]
    if n != d + 1:
        error(w, 'PQ3: a query completed that is not the open query of this activation (T10-15)')
    change(w, 'pq', o, put(w.pq[o], j, (1, 1, bool(seen), False) if is_bulk(o) else (n, d + 1, bool(seen), False)))


def query_act(w, o, j, stop, what, exhausted):
    """The activation does what a result decides: the cursor read of T10-18 (3) after "no stop", the
    cancel of T10-18 (2) after "stop".  Each needs its own fresh completed query with that result."""
    if not 0 <= j < len(w.pq[o]):
        return
    n, d, r, used = w.pq[o][j]
    if not is_bulk(o):
        # A claim-free activation has no loop (T10-16, T10-17): its single result stays as the decision.
        error(w, 'PQ5: %s by a claim-free activation (T10-16, T10-17)' % what)
        return
    if n != d or d < 1 or used or r != stop:
        error(w, 'PQ5: %s that is not the action on a fresh completed query returning %s (T10-18)' % (
            what, 'stop' if stop else 'no stop'))
    due = 'retire' if exhausted else 'cancel_cas' if stop else 'claim'
    change(w, 'pq', o, put(w.pq[o], j, (n, d, None, due)))


def loop_step(w, o, j, action, successor):
    """Check an event against this record's previous observation, including a losing CAS.
    A held call can be interleaved with other records. Only its own next event pays its debt."""
    if not is_bulk(o) or not 0 <= j < len(w.pq[o]):
        return
    n, d, r, due = w.pq[o][j]
    if due != action:
        error(w, 'PQ7: %s while the activation owes %s (T10-18/21)' % (action, due))
    change(w, 'pq', o, put(w.pq[o], j, (n, d, r, successor)))


def query_settled(w, o, j):
    """At the decrement of record j's activation: no query is open, at least one query completed,
    a claim-free activation completed exactly one, and a bulk activation acted on its last result
    (T10-15/16/17/18/29).  Judged on the count itself."""
    if not 0 <= j < len(w.pq[o]):
        return
    n, d, r, used = w.pq[o][j]
    if n != d:
        error(w, 'PQ3: retirement while a query of the same activation is open (T10-15, T10-29)')
    if d < 1 or (d != 1 and not is_bulk(o)) or (is_bulk(o) and not used):
        error(w, 'PQ2: retirement without a completed query, a claim-free retirement without exactly one, or a bulk '
                 'retirement that did not act on its last query (T10-15/16/18/29)')
    if used and used != 'retire':
        error(w, 'PQ7: retirement while the activation owes %s (T10-18/21)' % used)
    if not w.ops[o][MK_] and ((not is_bulk(o) and r is True) or w.cwin[o] == j):
        error(w, 'PQ4: decrement by an activation that decided stop (its claim-free query returned stop, or it won '
                 'the cancel) and has not written the stopped mark (T10-16, T10-21, T10-29)')


# ---- the activation's own duties around its own release (T10-15, T10-16, T10-29, T10-35) ----
# Judged on what the thread itself does before and after its own decrement.  They do not go through
# the rights (H1: a final activation keeps a right after its decrement) nor through happens-before
# (vacuous on one thread).  Every access of a worker to the cursor, the credit count, the stopped
# mark and the stop state goes through the helpers below; self_tests enforces that step_worker
# names none of these objects directly.
def own_live(w, t, o, what):
    """T10-29: every cursor access, mark write and execute of an activation precedes its own decrement."""
    if not any(h == t for h in w.cred[o]):
        error(w, 'OD1: %s by a thread that holds no live record credit of the operation, so not before its own '
                 'decrement (T10-16, T10-29)' % what)


def count_load(w, t, o, alt):
    """T10-29: the count is never loaded by anyone; the decrement's returned value is the only test."""
    error(w, 'OD2: the credit count was loaded (T10-29)')
    return mem.load(w, t, o_credit(o), alt)


def count_now(w, o):
    """The value the read-modify-write operates on, and the oracle's view of the count.  Not a load."""
    return latest(w, o_credit(o))


def count_last(w, o):
    return last(w, o_credit(o))


def count_write(w, t, o, value, order, rmw):
    if value != count_now(w, o) - 1:
        error(w, 'OD3: credit modification other than a decrement by one (T10-29)')
    mem.publish(w, t, o_credit(o), value, order, rmw=rmw)


def release_form(w, t, o, j, rmw, order, returned):
    """T10-29: the release is one fetch_sub(1, acq_rel).  Records whether it returned 1."""
    if not rmw:
        error(w, 'OD3: a credit released by something other than one atomic read-modify-write (T10-29)')
    elif order != 'acq_rel' and C.control != 'receiver_only_credit_chain':
        # (the control withholds the direct checks to show the receiver witness alone)
        error(w, 'OD3: a credit released with a memory order other than acq_rel (T10-29)')
    if 0 <= j < len(w.relv[o]):
        change(w, 'relv', o, put(w.relv[o], j, 2 if rmw and returned == 1 else 1))
    if w.cwin[o] == j:
        change(w, 'cwin', o, -1)


def final_by_return(w, o, j, what):
    """T10-29: the activation is final iff its read-modify-write returned 1; nothing else decides it."""
    if not (0 <= j < len(w.relv[o]) and w.relv[o][j] == 2):
        error(w, 'OD4: %s by an activation whose own decrement did not return 1 (T10-29)' % what)


def cancel_winner(w, o, j):
    change(w, 'cwin', o, j)


def stop_load(w, t, o, alt):
    """T10-15, T10-35: the stop state is read only inside a poll expression: by a thread with an open
    query of its own live activation.  A token, copy or reference kept past the expression and used
    later is a read outside one.  (A poll before publication has no record: that is P2.)"""
    if published(w, o) and not any(h == t and w.pq[o][j][0] == w.pq[o][j][1] + 1 for j, h in enumerate(w.cred[o])):
        error(w, 'TK1: the stop state read outside an open query of the reading activation: a token kept past '
                 'the poll expression (T10-15, T10-35)')
    v = bool(mem.load(w, t, o_stop(o), alt))
    sampled(w, t, o, v)
    return v


def sampled(w, t, o, v):
    if w.samp[t] is not None:
        error(w, 'PQ6: token sampled twice within one query (T10-15)')
    change(w, 'samp', t, (o, v))


def stop_now(w, o):
    return latest(w, o_stop(o))


def stop_last(w, o):
    return last(w, o_stop(o))


def stop_choices(w, t, o):
    return mem.load_choices(w, t, o_stop(o))


def cursor_now(w, o):
    return latest(w, o_cursor(o))


def cursor_last(w, o):
    return last(w, o_cursor(o))


def dequeue_saw_stop(w, o):
    """What the single dequeue query of a claim-free operation returned (None: no completed query)."""
    done = [r for n, d, r, used in w.pq[o] if d]
    return done[-1] if done else None


def touch_mark(w, t, o, write=False):
    """The plain stopped mark, ordered by the credit chain (E-3)."""
    if write:
        own_live(w, t, o, 'the stopped mark written')
    if C.control != 'receiver_only_credit_chain':
        mem.access(w, t, 'mark.%d' % o, write)


def boot(w, t, name, write=False):
    if STEPPER == 'step_worker' and not name.startswith('entry.'):
        error(w, 'S9: worker entry or the queue loop touched start state other than its entry arguments: %s '
                 '(T8-59, T8-39)' % name)
    mem.access(w, t, 'boot.' + name, write)


def phase_read(w, t, alt, order='acquire'):
    """Every load of the phase.  T8-59: worker entry and the queue loop never read it."""
    if STEPPER == 'step_worker':
        error(w, 'S9: worker entry or the queue loop read the phase (T8-59)')
    return mem.load(w, t, PHASE, last(w, PHASE) if alt is None else alt, order)


# ---- the queue is first in, first out (T10-09, T10-12, T10-14) ----
def queue_access(w, t, write=False):
    if w.owner != t:
        error(w, 'L4: queue access without ownership of the queue mutex (T10-09/12/14)')
    mem.access(w, t, 'queue', write)


def queue_test(w, t):
    queue_access(w, t)
    w.predicate = not w.queue


def end_test(w):
    # A new lock hold, including re-acquisition on wake, cannot use a previous test.
    w.predicate = None


def fifo_link(w, o, lo, hi):
    """Keep the previous prefix. The fresh batch may use any permutation of its records."""
    cut = len(w.fifo)
    batch = w.queue[cut:]
    if w.queue[:cut] != w.fifo or sorted(batch) != [(o, j) for j in range(lo, hi)]:
        error(w, 'Q2: a batch was not appended intact at the tail of the queue (T10-09)')
    w.fifo += batch


def fifo_take(w, o, j):
    """T10-14: the worker removes the record at the head."""
    if not w.fifo or w.fifo[0] != (o, j):
        error(w, 'Q2: a record other than the oldest linked one was dequeued (T10-14)')
    if (o, j) in w.fifo:
        i = w.fifo.index((o, j))
        w.fifo = w.fifo[:i] + w.fifo[i + 1:]


# ---- spill accounting (T10-04/05/06/31): call entry, outcome, block and free ----
def spill_enter(w, o):
    if w.allocation[o]:
        error(w, 'R7: a second spill attempt, including retry after a throw (T10-05/06)')
    if C.ops[o].get('span', 'fit') == 'fit':
        error(w, 'R6: an allocation for an operation whose block fits s (T10-04)')
    change(w, 'allocation', o, 'entered')


def spill_return(w, o, threw):
    if w.allocation[o] != 'entered':
        error(w, 'R7: spill returned or threw without an open allocation call (T10-05/06)')
    change(w, 'allocation', o, 'threw' if threw else 'returned')


def spill_alloc(w, o):
    a, f = w.spl[o]
    if C.ops[o].get('span', 'fit') == 'fit':
        error(w, 'R6: an allocation for an operation whose block fits s (T10-04)')
    if a >= 1:
        error(w, 'R6: a second allocation for one operation (T10-05)')
    change(w, 'spl', o, (min(a + 1, 2), f))


def spill_free(w, o):
    a, f = w.spl[o]
    if a != 1 or f != 0:
        error(w, 'R6: a deallocation that is not the one deallocation of the one allocation (T10-05, T10-31)')
    change(w, 'spl', o, (a, min(f + 1, 2)))


def retain(w, name):
    if name not in w.boot:
        w.boot += (name,)


def no_mutex(w, t, what):
    if w.owner == t:
        error(w, 'L2: %s while holding the queue mutex' % what)


def lock(w, t):
    w.owner = t
    mem.acquire(w, t, w.mutex_pub)


def unlock(w, t):
    assert w.owner == t
    end_test(w)
    w.mutex_pub = synchronization(w, t)
    w.owner = -1


def pending(w):
    done = {x[0] for x in w.terminals}
    return bool(w.queue or w.owe or any(o not in done for o in w.obligations)
                or any(w.threads[t] for t in range(nscript())))


def fault(w, point):
    return any(a in ('*', w.attempts) and p == point for a, p in C.faults)


def hook(w, t, table, point, op):
    """Fire a scripted action once at an attempt point, before the point itself."""
    for attempt, p, arg in table:
        tag = 'hook.%s.%s.%s' % (attempt, p, arg)
        if attempt == w.attempts and p == point and tag not in w.signals:
            signal(w, tag)
            inv_call(w, t, p)
            if table is C.reenter:
                first = ('submit', arg)
            elif arg == 'term.other':
                # T8-56 control: the terminal of the submission made by the other thread, whoever won.
                first = ('await', 'term.%d' % (1 - op[1]), 'call')
            else:
                # A held policy call (T8-35): a foreign call that has not returned.
                first = ('await', arg, 'call')
            prepend(w, t, first, op)
            return True
    return False


# ---- initial state --------------------------------------------------------
def initial():
    w = World()
    n = nscript() + C.workers
    nops = len(C.ops)
    nobj = 2 + 3 * nops
    z = (0,) * n
    pub = (z, (0,) * nobj)
    w.errors = ()
    w.gone = (None,) * nscript()
    w.att = ()
    w.rclk = ((),) * nops
    w.attempts = 0
    w.attempting = -1
    w.wpriv = 0
    w.owner = -1
    w.mutex_pub = pub
    w.queue = ()
    w.parked = ()
    w.notified = ()
    w.owe = ()
    w.spur = 0
    w.pwait = ()
    w.pnote = ()
    w.powe = ()
    w.ops = tuple((0, 1, 0, 0, 0, False, 0, False) for _ in C.ops)
    w.pubacc = ()
    w.claims = ((),) * nops
    w.cred = ((),) * nops
    w.pq = ((),) * nops
    w.relv = ((),) * nops
    w.pol = ()
    w.tsamp = 0
    w.fifo = ()
    w.spl = ((0, 0),) * nops
    w.allocation = ('',) * nops
    w.predicate = None
    w.cwin = (-1,) * nops

    w.fin = (NOBODY,) * nops
    w.cl = (0,) * nops
    w.subm = (-1,) * nops
    w.polling = ()
    w.curobs = (-1,) * n
    w.samp = (None,) * n
    w.terminals = ()
    w.inside = ()
    w.facts = ()
    w.wit = ()
    w.signals = ()
    w.fwd = ()
    w.fsync = (None,) * nops
    w.dereg = ()
    w.destroyed = ()
    w.entered = ()
    w.joinable = ()
    w.accesses = ()
    w.obligations = tuple(range(nops))
    w.inv = ((),) * n
    w.vc = tuple(tuple(int(a == b) for b in range(n)) for a in range(n))
    w.views = ((0,) * nobj,) * n
    pre = dict(C.worker_pre)
    if C.prestart:
        phase = 'R'
        w.boot = ('identity', 'T', 'block', 'core', 'W') + tuple('slot.%d' % i for i in range(C.workers))
        w.W = C.workers
        w.slots = tuple(range(C.workers))
        w.spawn = (pub,) * C.workers
        wscripts = tuple(tuple(pre.get(s, ())) + (('enter', s),) for s in range(C.workers))
    else:
        phase = 'I'
        w.boot = ('identity',)
        w.W = 0
        w.slots = ()
        w.spawn = (None,) * C.workers
        wscripts = ((),) * C.workers
    w.threads = tuple(C.threads) + wscripts
    w.hist = (((phase, z, pub),),) + tuple(((0, z, pub),) for _ in range(nobj - 2)) + (((-1, z, pub),),)
    return w


# ---- enabledness ----------------------------------------------------------
def spur_ok(w):
    if C.spurious < 0:
        return pending(w)
    return w.spur < C.spurious


def enabled(w, t, op):
    a = op[0]
    if a == 'await':
        if C.mut == 'publisher_waits_terminal_or_deadline' and op[2:] == ('timed',):
            return True
        return op[1] in w.signals
    if a in ('pop', 'q_lock'):
        return w.owner == -1
    if a == 'poll_obs' and C.mut == 'translated_sample_under_queue_mutex' and unregistered(w, op[1]):
        return w.owner == -1
    if a == 'wake':
        return t in w.parked and w.owner == -1 and (t in w.notified or spur_ok(w))
    if a == 'ph_wake':
        return t in w.pnote
    if a == 'dereg_wait':
        return op[1] not in w.fwd
    if a == 'reuse':
        return w.gone[op[1]] is not None
    return True


def choices(w, t, op):
    a = op[0]
    if a == 'ph_load':
        return mem.load_choices(w, t, PHASE)
    if a == 'own_load':
        return mem.load_choices(w, t, MARK())
    if a in ('poll', 'poll_obs') and C.ops[op[1]].get('token', 'none') != 'none':
        if unregistered(w, op[1]) and not C.control.startswith('indivisible_first_registration'):
            return (0,)                 # the registration step samples nothing
        return stop_choices(w, t, op[1])
    if a in ('rdcur', 'cancel'):
        return mem.load_choices(w, t, o_cursor(op[1]))
    if a == 'elect' and C.weak and op[2] == 'weak' and latest(w, PHASE) == 'I':
        return (0, 1)
    if a == 'cancel_cas' and C.mut == 'weak_cancel_cas' and cursor_now(w, op[1]) == op[3]:
        return (0, 1)
    if (a == 'claim' and (C.mut == 'weak_cursor_cas' or C.control in ('fair_spin_idle_sleeper', 'fair_spin_through_poll'))
            and latest(w, o_cursor(op[1])) == op[3]):
        return (0, 1)
    if a == 'sample_T' and C.mut == 'retained_target_recheck' and 'T' in w.boot:
        return (0, 1)
    if a == 'alloc_block' and C.mut == 'retained_block_recheck' and 'block' in w.boot:
        return (0, 1)
    if a == 'make_core' and C.mut == 'retained_core_recheck' and 'core' in w.boot:
        return (0, 1)
    if a == 'ret' and C.mut == 'publisher_polls_until_deadline' and any(q[0] == op[1] for q in w.queue):
        return (0, 1)
    if (a == 'pred' and C.control == 'predicate_respin_holding_mutex' and not w.queue
            and 'parked.%d' % (t - nscript()) in w.signals and any(s and s[0][0] == 'q_lock' for s in w.threads)):
        return (0, 1)
    if a == 'ph_notify' and C.mut == 'ready_notify_one' and len(op) > 2 and len(w.pwait) > 1:
        return tuple(range(len(w.pwait)))
    return (0,)


# The cursor has a coherent modification order and no cross-object ordering duty (T10 edge E-4):
# its loads and exchanges neither acquire nor release, so no proof below can lean on it.
def cursor_load(w, t, o, alt):
    own_live(w, t, o, 'the cursor read')
    v = mem.load(w, t, o_cursor(o), alt, 'relaxed')
    change(w, 'curobs', t, v)
    return v


def cursor_store(w, t, o, v):
    own_live(w, t, o, 'the cursor exchanged')
    mem.publish(w, t, o_cursor(o), v, 'relaxed', rmw=True)
    change(w, 'curobs', t, v)


def cursor_expected(w, t, o, b):
    """T10-21/50: an exchange is attempted with the value the thread last observed."""
    own_live(w, t, o, 'a cursor exchange attempted')
    if w.curobs[t] != b:
        error(w, 'C5: exchange attempted with a value older than the last observation (T10-21, T10-50)')


# ---- start (T8) -----------------------------------------------------------
def inner_guard(w, o, what):
    """T8-47, edge S-4: a re-entrant inner invocation stores no phase, wakes nobody, leaves the mark."""
    if 'inner.%d' % o in w.facts:
        error(w, 'S6: %s by a re-entrant inner invocation (T8-47, S-4)' % what)


def dispatch(w, t, o, seen):
    """T8-10/11/43: act on an observed phase."""
    if seen == 'R':
        target = C.target or C.workers
        if C.mut == 'launch_retry_after_success' and w.W and w.W < target:
            prepend(w, t, ('launch', o, w.W))
        elif C.mut == 'fast_path_takes_queue_lock':
            # { std::lock_guard __g(__core_->__mutex_); } before the published core and W are read.
            prepend(w, t, ('q_lock', o), ('q_unlock', o), ('size', o))
        else:
            prepend(w, t, ('size', o))
    elif seen == 'I':
        prepend(w, t, ('elect', o, 'weak' if C.weak else 'strong', w.attempts))
    else:
        prepend(w, t, ('own_load', o))


def drop_rest(w, t, o, names):
    """Remove the not yet executed remainder of one submission's plan."""
    s = w.threads[t]
    i = 0
    while i < len(s) and s[i][0] in names and len(s[i]) > 1 and s[i][1] == o:
        i += 1
    change(w, 'threads', t, s[i:])


def attempt_plan(o):
    if C.mut == 'detach_before_launch':
        return (('mark_set', o), ('sample_T', o), ('alloc_block', o), ('make_core', o), ('detach', o, 0), ('launch', o, 0))
    if C.mut == 'attempting_mark_after_hc_sample':
        # __owner_.store(__self) moves after the hc sample.
        return (('sample_T', o), ('mark_set', o), ('alloc_block', o), ('make_core', o), ('launch', o, 0))
    if C.mut == 'slot_block_allocated_before_T':
        # The two ifs of __attempt are swapped: the block is allocated before T is sampled.
        return (('mark_set', o), ('alloc_block', o), ('sample_T', o), ('make_core', o), ('launch', o, 0))
    return (('mark_set', o), ('sample_T', o), ('alloc_block', o), ('make_core', o), ('launch', o, 0))


def end_attempt(w, o, ready):
    """T8-13 (no worker) or T8-14/T8-41 (some workers): store, wake, compare-and-clear."""
    if not ready:
        steps = (('pub_idle', o), ('ph_notify', o), ('mark_clear', o))
        if C.mut == 'no_notify_after_idle':
            steps = (('pub_idle', o), ('mark_clear', o))
        if C.mut == 'idle_path_keeps_mark':
            # __publish_idle without __clear_owner(): the owner's identity stays in the mark.
            steps = (('pub_idle', o), ('ph_notify', o))
        return steps
    steps = (('w_write', o), ('pub_ready', o), ('ph_notify', o), ('mark_clear', o))
    if C.mut == 'ready_before_count':
        steps = (('pub_ready', o), ('w_write', o), ('ph_notify', o), ('mark_clear', o))
    if C.mut == 'no_notify_after_ready':
        steps = (('w_write', o), ('pub_ready', o), ('mark_clear', o))
    if C.mut == 'ready_notify_one':
        # __publish_ready calls __phase_.notify_one(); the IDLE path keeps notify_all.
        steps = (('w_write', o), ('pub_ready', o), ('ph_notify', o, 'one'), ('mark_clear', o))
    return steps


def finish_attempt(w, t, o, why):
    """A failed attempt: publish its result, then the observer's caller-side error."""
    ready = bool(w.wpriv)
    if C.mut == 'ready_zero_after_slot0_throw' and why == 'launch':
        # The launch handler publishes READY whatever __private is: READY(0) after a slot-0 throw.
        ready = True
    if C.mut == 'idle_after_positive_slot_throw' and why == 'launch':
        # The launch handler publishes IDLE whenever the launcher threw, also with workers running.
        ready = False
    steps = end_attempt(w, o, ready)
    term = (('terminal', o, 'error', 'pub', why),)
    if C.mut == 'error_before_phase_store':
        prepend(w, t, *(term + steps))
    else:
        prepend(w, t, *(steps + term))


def step_start(w, t, op, alt):
    a = op[0]
    if a == 'submit':
        o = op[1]
        change(w, 'subm', o, t)
        inv_open(w, t, o)
        prepend(w, t, ('ph_load', o))
    elif a == 'ph_load':
        o = op[1]
        seen = phase_read(w, t, alt)
        COV.add('phase.seen.' + seen)
        dispatch(w, t, o, seen)
    elif a == 'elect':
        o, kind, loaded_at = op[1], op[2], op[3]
        now = latest(w, PHASE)
        if now == 'I' and alt == 0:
            # election_without_acquire keeps the release half and drops only the acquire.
            order = 'release' if C.mut == 'election_without_acquire' else 'acq_rel'
            if C.mut == 'election_success_acquire_only':
                # compare_exchange_strong(seen, attempting, memory_order_acquire, memory_order_acquire)
                order = 'acquire'
            if order != 'acq_rel':
                error(w, 'S8: the election is not an acq_rel read-modify-write on success (T8-11, J-T8-4)')
            if order == 'acquire':
                mem.acquire(w, t, w.hist[PHASE][-1][2])
            mem.publish(w, t, PHASE, 'A', order, rmw=True)
            if w.attempting != -1:
                error(w, 'S3: two start attempts at once')
            w.attempting = t
            w.attempts += 1
            w.wpriv = 0
            if w.attempts > 1:
                COV.add('elect.retry')
                if loaded_at < w.attempts - 1:
                    COV.add('elect.delayed_contender')
                # Three distinct phase modifications on this history: the initial IDLE on which the weak
                # exchange failed spuriously (no election had happened), the release store of IDLE by the
                # failed attempt in between, and this strong exchange, which reads that store.
                # The strong exchange is the immediate continuation of that weak failure: it carries the
                # identity of the IDLE modification the weak exchange failed on (op[4]; 0 is the initial one).
                if kind == 'strong' and op[4:] == (0,) and w.att[-1][3] == 'I':
                    COV.add('elect.strong_retry_after_spurious_on_initial_idle_across_failed_release')
                if kind == 'strong' and op[4:] not in ((), (0,)) and 'weaklost.%d' % t in w.wit:
                    COV.add('elect.fresh_weak_and_strong_retry_after_losing_strong_continuation')
            att_new(w, t, o)
            signal(w, 'attempt.%d' % w.attempts)
            prepend(w, t, *attempt_plan(o))
        elif now == 'I':
            # Spurious failure of a weak exchange: the failure order is acquire, expected stays IDLE.
            # election_failure_relaxed: the exchange's failure order is relaxed (both failure branches).
            phase_read(w, t, last(w, PHASE), 'relaxed' if C.mut == 'election_failure_relaxed' else 'acquire')
            COV.add('elect.spurious')
            # While the phase is IDLE every attempt has stored, so the number of attempts names the IDLE
            # modification this exchange failed on.  Only the immediate strong continuation carries it.
            if C.mut == 'election_failure_parks':
                prepend(w, t, ('ph_wait', o, 'I'))
            elif C.mut == 'weak_election_stutter':
                prepend(w, t, ('elect', o, 'weak', loaded_at))
            else:
                prepend(w, t, ('elect', o, 'strong', loaded_at, len(w.att)))
        else:
            phase_read(w, t, last(w, PHASE), 'relaxed' if C.mut == 'election_failure_relaxed' else 'acquire')
            COV.add('elect.failed.' + now)
            if kind == 'strong' and op[4:] == (0,):
                # The continuation is consumed by losing: a later win of this thread is a fresh election.
                witness(w, 'weaklost.%d' % t)
            if C.mut == 'election_failure_parks':
                prepend(w, t, ('ph_wait', o, now))
            else:
                dispatch(w, t, o, now)
    elif a == 'own_load':
        # A relaxed load of the owner identity, compared with the caller's own identity.  The mark is
        # an atomic object with a coherent history: in the stale modes the load may return any value
        # coherence allows.  A thread always sees its own last store.  Another thread can have stored
        # the same identity only if it terminated before this one was created (M-08); the platform
        # reliance (DECISIONS-T0, "I1-M round 2 review") orders that thread's completion before
        # every step of this one, which is the edge taken at the 'reuse' step.
        o = op[1]
        seen = mem.load(w, t, MARK(), alt, 'relaxed')
        if ident(t) != t and any(v == ident(t) for v, _, _ in w.hist[MARK()][:alt]):
            COV.add('identity.reused.old_install_below_the_read')
        mine = seen == ident(t)
        if C.mut == 'reentry_by_any_mark':
            mine = seen != -1
        if ident(t) != t and not mine:
            COV.add('identity.reused.caller_waits')
        if mine:
            prepend(w, t, ('inner_error', o))
        elif C.mut == 'fast_path_mid_attempt' and w.wpriv >= 1:
            prepend(w, t, ('size', o))
        else:
            prepend(w, t, ('ph_wait', o, 'A'))
    elif a == 'ph_wait':
        # std::atomic::wait: compare, and park atomically with the comparison if equal.
        o, comparand = op[1], op[2]
        now = latest(w, PHASE)
        phase_read(w, t, last(w, PHASE))
        if now == comparand:
            if 'pwait.%d' % t in w.signals:
                COV.add('phase.wait.spanned_retry')
            w.pwait = tuple(sorted(w.pwait + ((t, comparand),)))
            if w.attempting not in (-1, t) and any(r[0] == t and r[2] == 4 and r[4] for r in w.att):
                # One history: this thread owned a faulted attempt whose error was delivered, it
                # submitted again, and that submission parks on an attempt another thread won since.
                witness(w, 'resub.waited.%d' % o)
            signal(w, 'pwait.%d' % t)
            signal(w, 'pwaiters.%d' % len(w.pwait))
            COV.add('phase.wait.parked')
            prepend(w, t, ('ph_wake', o, comparand))
        else:
            if 'pwait.%d' % t not in w.signals:
                COV.add('phase.wait.no_park')
            COV.add('phase.waited')
            if C.mut == 'wake_assumes_ready':
                prepend(w, t, ('size', o))
            elif C.mut == 'waiter_shares_failure' and now == 'I':
                # The waiter takes the end of the attempt it waited for as its own failure and
                # rethrows the exception the owner stored, instead of re-reading the phase.
                prepend(w, t, ('terminal', o, 'error', 'pub', 'shared'))
            else:
                prepend(w, t, ('ph_load', o))
    elif a == 'ph_wake':
        o, comparand = op[1], op[2]
        w.pnote = tuple(x for x in w.pnote if x != t)
        COV.add('phase.woken')
        prepend(w, t, ('ph_wait', o, comparand))
    elif a == 'mark_set':
        prev = latest(w, MARK())
        if prev != -1:
            COV.add('mark.installed_before_previous_clear')
            witness(w, 'handoff.installed.%d.over.%d' % (ident(t), prev))
        mem.publish(w, t, MARK(), ident(t), 'relaxed')
    elif a == 'sample_T':
        again = C.mut == 'target_resampled_every_attempt'     # no "if (__target_ == 0)"
        if 'T' in w.boot and not again:
            boot(w, t, 'T')
            if C.mut == 'retained_target_recheck' and alt == 1:
                prepend(w, t, op)
        else:
            policy_call(w, t, 'T')
            boot(w, t, 'T', True)
            retain(w, 'T')
    elif a == 'alloc_block':
        o = op[1]
        reuse = 'block' in w.boot
        if C.mut == 'slot_block_reallocated_on_retry':
            # No "if (__slots_ == nullptr)": every attempt allocates a slot block.
            reuse = False
        if reuse:
            if 'block_built' not in w.facts:
                error(w, 'D3: a slot block whose allocation did not return is reused (J-T8-2, T8-45)')
            boot(w, t, 'block')
            if C.mut == 'retained_block_recheck' and alt == 1:
                prepend(w, t, op)
            COV.add('retained.block.reused')
            return True
        if w.inv[t] and w.inv[t][-1][1] == 'block':
            inv_back(w, t)              # resume the call already counted on its entry edge
        else:
            no_mutex(w, t, 'allocation')
            policy_call(w, t, 'block')
            if hook(w, t, C.reenter, 'block', op) or hook(w, t, C.attempt_wait, 'block', op):
                return True
        if fault(w, 'block'):
            fact(w, 'cause.%d' % o)
            att_fault(w, t, 'block')
            if C.mut == 'unallocated_slot_block_retained':
                # __slots_ is set before the allocation that throws: the pointer survives the failure.
                boot(w, t, 'block', True)
                retain(w, 'block')
            # In the allocation-before-target mutant, the sample is still pending.
            drop_rest(w, t, o, ('sample_T', 'make_core', 'detach', 'launch'))
            finish_attempt(w, t, o, 'block')
            return True
        if 'block' in w.boot:
            error(w, 'D2: a slot block allocated over the retained one (T8-45, T9-01)')
        boot(w, t, 'block', True)
        retain(w, 'block')
        fact(w, 'block_built')
    elif a == 'make_core':
        o = op[1]
        # core_rebuilt_on_retry: no "if (__core_ == nullptr)"; every attempt places a new core in
        # __core_storage_, over the retained one when an earlier attempt constructed it.
        if 'core' in w.boot and C.mut != 'core_rebuilt_on_retry':
            if 'core_built' not in w.facts:
                error(w, 'D3: a core whose construction did not complete is reused (J-T8-2, T8-45)')
            boot(w, t, 'core')
            if C.mut == 'retained_core_recheck' and alt == 1:
                prepend(w, t, op)
            COV.add('retained.core.reused')
            return True
        policy_call(w, t, 'core')
        if fault(w, 'core'):
            # A throwing construction unwinds its own subobjects (J-T8-2); nothing is retained.
            fact(w, 'cause.%d' % o)
            att_fault(w, t, 'core')
            COV.add('core.unwound')
            if C.control == 'destroy_retained_on_failure':
                w.destroyed += ('block',)
            if C.mut == 'core_pointer_before_construction':
                # __core_ = <storage address> runs before the construction call, so the pointer to
                # the unwound object survives the throw and is retained like a constructed core.
                boot(w, t, 'core', True)
                retain(w, 'core')
            drop_rest(w, t, o, ('detach', 'launch'))
            finish_attempt(w, t, o, 'core')
            return True
        if 'core' in w.boot:
            error(w, 'D2: a core constructed over the retained one (T8-11, T8-45, T9-01)')
        boot(w, t, 'core', True)
        retain(w, 'core')
        fact(w, 'core_built')
    elif a == 'launch':
        o, i = op[1], op[2]
        if hook(w, t, C.attempt_wait, 'launch.%d' % i, op) or hook(w, t, C.reenter, 'launch.%d' % i, op):
            return True
        inv_back(w, t)
        if w.W:
            error(w, 'S2: launcher called after READY was published')
        if 'slot.%d' % i in w.boot:
            error(w, 'D2: a thread object constructed over a retained one')
        policy_call(w, t, 'launch.%d' % i)
        boot(w, t, 'slot.%d' % i, True)
        if fault(w, 'launch.%d' % i):
            if C.mut == 'launcher_retried_once' and op[3:] != ('again',):
                # try { __launch(i); } catch (...) { __launch(i); }: one retry of the same slot.
                prepend(w, t, op + ('again',))
                return True
            fact(w, 'cause.%d' % o)
            att_fault(w, t, 'launch.%d' % i)
            COV.add('launch.fail.%d' % i)
            if C.control == 'destroy_slots_on_partial_failure' and w.slots:
                w.destroyed += tuple('slot.%d' % x for x in w.slots)
            finish_attempt(w, t, o, 'launch')
            if C.mut == 'detach_failed_slot':
                prepend(w, t, ('detach', o, i))
            return True
        w.slots += (i,)
        w.wpriv += 1
        retain(w, 'slot.%d' % i)
        # S-3: the entry arguments are written before the construction completes, which
        # synchronizes with the first step of the thread function.
        if C.mut == 'entry_written_after_construction':
            change(w, 'spawn', i, synchronization(w, t))
            if C.hb or C.stale:
                # the write is a later event of the launcher than the construction it follows
                change(w, 'vc', t, put(w.vc[t], t, w.vc[t][t] + 1))
            boot(w, t, 'entry.%d' % i, True)
        else:
            boot(w, t, 'entry.%d' % i, True)
            change(w, 'spawn', i, synchronization(w, t))
        change(w, 'threads', wthread(i), tuple(dict(C.worker_pre).get(i, ())) + (('enter', i),))
        target = C.target or C.workers
        nxt = (('launch', o, i + 1),) if i + 1 < target else end_attempt(w, o, True) + (('size', o),)
        if C.mut == 'phase_wake_after_owner_publication' and i + 1 >= target:
            # __attempt stores W and READY only; the notify_all and the compare-and-clear run in __submit
            # after the owner's own sizing, link and queue notify.
            nxt = (('w_write', o), ('pub_ready', o), ('size', o), ('ph_notify', o), ('mark_clear', o))
        if C.mut == 'detach_before_launch' and i == 0:
            prepend(w, t, *nxt)
        else:
            prepend(w, t, ('detach', o, i), *nxt)
    elif a == 'detach':
        o, i = op[1], op[2]
        policy_call(w, t, 'detach.%d' % i)
        if fault(w, 'detach.%d' % i):
            COV.add('detach.swallowed')
            w.joinable += (i,)
            if C.control == 'destroy_joinable_on_detach_failure':
                w.destroyed += ('slot.%d' % i,)
            if C.mut == 'detach_in_launch_try':
                # The detacher's exception reaches the launch handler: slot i is not counted,
                # launching stops, and the attempt finishes as a launch failure would.
                w.wpriv -= 1
                drop_rest(w, t, o, ('launch', 'w_write', 'pub_ready', 'ph_notify', 'mark_clear', 'size'))
                finish_attempt(w, t, o, 'detach')
            if C.mut == 'detach_failure_relaunches_slot':
                # ++__private sits inside the detacher's try: the throw skips it, so the launch loop
                # calls the launcher for the same slot again, over the joinable handle it holds.
                w.wpriv -= 1
                drop_rest(w, t, o, ('launch', 'w_write', 'pub_ready', 'ph_notify', 'mark_clear', 'size'))
                prepend(w, t, ('launch', o, i))
            if C.mut == 'detach_failure_ends_launch' or C.control == 'partial_ready_without_launcher_throw':
                # catch (...) { ++__private; break; }: slot i stays counted (w already includes it),
                # the launch of slot i + 1 is dropped, and the attempt publishes READY with W = i + 1.
                before = w.threads[t]
                drop_rest(w, t, o, ('launch',))
                if w.threads[t] != before:
                    prepend(w, t, *end_attempt(w, o, True), ('size', o))
    elif a == 'w_write':
        boot(w, t, 'W', True)
        w.W = w.wpriv
        if C.mut == 'partial_publishes_target':
            w.W = C.target or C.workers
        retain(w, 'W')
    elif a == 'pub_ready':
        if w.attempting != t:
            error(w, 'S4: phase stored by a thread that does not own the attempt')
        inner_guard(w, op[1], 'phase store')
        att_stage(w, t, 0, 1, 'phase store', 'R')
        w.attempting = -1
        mem.publish(w, t, PHASE, 'R', 'release')
        w.powe = tuple(sorted(set(w.powe) | {t}))
        COV.add('ready.W%d' % w.wpriv)
    elif a == 'pub_idle':
        if w.attempting != t:
            error(w, 'S4: phase stored by a thread that does not own the attempt')
        inner_guard(w, op[1], 'phase store')
        att_stage(w, t, 0, 1, 'phase store', 'I')
        w.attempting = -1
        mem.publish(w, t, PHASE, 'I', 'relaxed' if C.mut == 'idle_store_relaxed' else 'release')
        w.powe = tuple(sorted(set(w.powe) | {t}))
        signal(w, 'idle.%d' % w.attempts)
        COV.add('idle.after_failure')
        COV.add('idle.with_waiters%d' % len(w.pwait))
        if C.control == 'destroy_identity_on_failure':
            w.destroyed += ('identity',)
    elif a == 'ph_notify':
        inner_guard(w, op[1], 'phase wake')
        att_stage(w, t, 1, 2, 'notify')
        COV.add('phase.notify.waiters%d' % len(w.pwait))
        woken = w.pwait                # notify_all leaves no registered waiter behind
        if C.mut == 'ready_notify_one' and len(op) > 2:
            # notify_one: one registered waiter (any of them, by alt) is unblocked, the rest stay registered.
            woken = w.pwait[alt:alt + 1]
        w.pnote = tuple(sorted(set(w.pnote) | {x[0] for x in woken}))
        w.pwait = tuple(x for x in w.pwait if x not in woken)
        # The call discharges the debt of the owner that made it and of nobody else: another owner
        # that stored and has not notified yet still owes its own call.
        w.powe = tuple(x for x in w.powe if x != t)
        if w.powe:
            COV.add('phase.notify.another_owner_still_owes')
    elif a == 'mark_clear':
        # The wake, if any, was the previous step; from here on no notify is owed.
        w.powe = tuple(x for x in w.powe if x != t)
        inner_guard(w, op[1], 'compare-and-clear')
        att_stage(w, t, 2, 3, 'compare-and-clear')
        now = latest(w, MARK())
        mine = now == ident(t)
        if C.mut == 'unconditional_mark_clear':
            mine = True
        if mine:
            # a strong compare-exchange on the latest value; relaxed, like every access to the mark
            mem.publish(w, t, MARK(), -1, 'relaxed', rmw=True)
        else:
            mem.load(w, t, MARK(), last(w, MARK()), 'relaxed')
            COV.add('mark.clear_noop')
            if 'handoff.installed.%d.over.%d' % (now, ident(t)) in w.wit:
                witness(w, 'handoff.kept.%d' % now)
    elif a == 'inner_error':
        o = op[1]
        # T8-47 is for a real re-entry only: the calling thread owns the attempt in progress.  The
        # judgment uses the election record, not the comparison the implementation just made.
        if any(r[0] == t and r[2] == 0 for r in w.att):
            fact(w, 'cause.%d' % o)
        else:
            error(w, 'S5: re-entry error for a caller that does not own the attempt in progress (T8-47, T8-55)')
        fact(w, 'inner.%d' % o)
        COV.add('reentry.inner_error')
        if 'handoff.kept.%d' % ident(t) in w.wit:
            COV.add('handoff.B_installs_A_clears_B_reenters')
        steps = ()
        if C.mut == 'inner_error_resets_phase':
            # The inner invocation stores IDLE, wakes and clears the mark before its error.
            steps = (('pub_idle', o), ('ph_notify', o), ('mark_clear', o))
        if C.mut == 'inner_error_clears_mark':
            # { __clear_owner(); throw __reentry{}; }
            steps = (('mark_clear', o),)
        prepend(w, t, *steps, ('terminal', o, 'error', 'pub', 'reentry'))
    elif a == 'exit':
        # A scripted thread terminates; from here on the library may give its identity to a new thread.
        change(w, 'gone', t, synchronization(w, t))
    elif a == 'reuse':
        # First step of a thread created, independently of the pool, with the identity of the
        # terminated thread op[1].  The platform reliance: that thread's completion happens before
        # every operation of this one.
        if C.control != 'no_identity_reuse_edge':
            mem.acquire(w, t, w.gone[op[1]])
        COV.add('identity.reused')
    else:
        return False
    return True


# ---- preparation and publication (T10 section P) ---------------------------
def chunk(o, workers):
    """T10-03, in the signed encoding; a scenario may fix c (the model is independent of it)."""
    op = C.ops[o]
    if op.get('c'):
        return op['c']
    if op['kind'] == 'chunked':
        return max(1, (op['n'] // workers) // 4)
    return 1


def stop_milestones(w, o):
    """T10-51: where the operation stands when a request is made (history witnesses)."""
    if any(x[0] == o for x in w.terminals):
        return
    st = w.ops[o]
    if st[LK_] == 0:
        witness(w, 'stopat.before_publication.%d' % o)
        return
    if w.cred[o] and all(h == QUEUED for h in w.cred[o]):
        witness(w, 'stopat.queued.%d' % o)
    for u, s in enumerate(w.threads):
        # Pending: it becomes "between poll and exchange" only when this activation, on this
        # history, really attempts the exchange that follows the poll it has already made.
        if s and s[0][0] in ('rdcur', 'claim') and s[0][1] == o:
            witness(w, 'stopreq.poised.%d.%d' % (o, u))
        if s and s[0][0] == 'poll_ret' and s[0][1] == o and not s[0][4]:
            witness(w, 'stopreq.after_sample.%d.%d' % (o, s[0][2]))
    if 'claimed_n.%d' % o in w.facts:
        if all(x[3] == 2 for x in w.claims[o]):
            witness(w, 'stopat.after_all_returned.%d' % o)
        else:
            witness(w, 'stopat.after_final_claim.%d' % o)


def step_publish(w, t, op, alt):
    a = op[0]
    if a == 'size':
        o = op[1]
        cfg = C.ops[o]
        if latest(w, PHASE) != 'R' or not w.W:
            error(w, 'S1: submission proceeded before READY was published')
        if att_open(w, t) >= 0:
            error(w, 'N7: the attempter proceeded to T10 before it finished its store, wake and compare-and-clear '
                     '(T8-12, T8-41)')
        boot(w, t, 'W')
        boot(w, t, 'core')
        if cfg.get('overflow'):
            fact(w, 'cause.%d' % o)
            COV.add('size.overflow')
            prepend(w, t, ('terminal', o, 'error', 'pub', 'size'))
            return True
        n = cfg.get('n', 0)
        if cfg['kind'] == 'ordinary' or n == 0:
            c, k, bound = 1, 1, 1
        else:
            c = chunk(o, max(1, w.W))
            # The saturation fixture seeds the cursor, not the count presented to sizing.
            k = min(n // c + (n % c != 0), w.W)
            bound = min(n, w.W)
            if C.mut == 'truncate_record_count':
                k = min(max(1, n // c), w.W)
            if C.mut == 'ceil_div_overflow':
                # q = (n + c - 1) / c on the virtual's n, in size_t arithmetic (wraps at SIZE_MAX + 1).
                top = n + c - 1
                if C.size_max:
                    top %= C.size_max + 1
                k = min(top // c, w.W)
        if not 1 <= k <= bound:
            error(w, 'P3: record count outside 1 <= k <= min(n, W) (T10-02)')
        if c < 1 or k != (min(1 + (n - 1) // c, w.W) if is_bulk(o) else 1):
            error(w, 'P3: record count differs from the chunk quota capped by W (T10-02/03)')
        opset(w, o, C_, c)
        opset(w, o, K_, k)
        change(w, 'cred', o, (UNLINKED,) * k)
        pq_open(w, o, k)
        spill = cfg.get('span', 'fit') != 'fit'
        if C.mut == 'spill_although_fit':
            spill = True                # the fit test never succeeds
        tail = (('q_lock', o), ('link', o, 0, k), ('q_unlock', o), ('notify', o), ('ret', o))
        if C.mut in ('non_atomic_publication', 'split_publication_preaccounted') and k > 1:
            tail = sum(((('q_lock', o), ('link', o, j, j + 1), ('q_unlock', o)) for j in range(k)), ()) + (('notify', o), ('ret', o))
        if C.mut == 'link_outside_lock':
            tail = (('q_lock', o), ('q_unlock', o), ('link', o, 0, k), ('notify', o), ('ret', o))
        pre = ()
        if C.mut == 'prepublication_poll' and cfg.get('token', 'none') != 'none':
            pre = (('poll', o, -1, 'pre'),)
        if C.mut == 're_entry_under_lock' and spill:
            prepend(w, t, *pre, ('q_lock', o), ('spill', o), ('init', o), *tail[1:])
        elif C.mut == 'init_under_queue_mutex':
            # The queue lock is taken one block too early: the header is initialized inside the critical section.
            prepend(w, t, *pre, *((('spill', o),) if spill else ()), ('q_lock', o), ('init', o), *tail[1:])
        elif spill:
            prepend(w, t, *pre, ('spill', o), ('init', o), *tail)
        else:
            prepend(w, t, *pre, ('init', o), *tail)
    elif a == 'spill':
        o = op[1]
        gate = C.ops[o].get('spill_gate')
        if not (w.inv[t] and w.inv[t][-1][:2] == (o, 'spill')):
            spill_enter(w, o)
        if gate and 'spillcall.%d' % o not in w.signals:
            # Scenario input: the replaceable allocator is entered, asks an independent thread (signal
            # spillcall.<o>) and waits for its answer before it returns or throws (A-3).
            no_mutex(w, t, 'spill allocation')
            signal(w, 'spillcall.%d' % o)
            inv_call(w, t, 'spill')
            COV.add('spill.allocator_waits_for_an_independent_thread')
            prepend(w, t, ('await', gate, 'call'), op)
            return True
        inv_back(w, t)
        no_mutex(w, t, 'spill allocation')
        span = C.ops[o].get('span')
        threw = span == 'fail' or (span == 'fail_once' and op[2:] != ('again',))
        spill_return(w, o, threw)
        if threw:
            if C.mut == 'h9_spill_retry_once' and op[2:] != ('again',):
                prepend(w, t, op + ('again',))
                return True
            fact(w, 'cause.%d' % o)
            COV.add('spill.failed')
            if w.owner == t:
                unlock(w, t)
            drop_rest(w, t, o, ('init', 'q_lock', 'link', 'q_unlock', 'notify', 'ret'))
            prepend(w, t, ('terminal', o, 'error', 'pub', 'spill'))
            return True
        opset(w, o, SP_, 1)
        spill_alloc(w, o)
        COV.add('spill.allocated')
        if C.mut == 'spill_allocated_twice' and op[2:] != ('again',):
            # ::operator new is called a second time and overwrites __base; the first block leaks.
            prepend(w, t, op + ('again',))
    elif a == 'init':
        o = op[1]
        cfg = C.ops[o]
        opset(w, o, B_, 1)
        w.pubacc += (o,)
        touch_block(w, t, o, PUB, True)
        k = w.ops[o][K_]
        credits = k
        if C.mut == 'publisher_held_credit':
            credits = k + 1
        if C.mut == 'non_atomic_publication' and k > 1:
            credits = 0
        if C.mut == 'credits_init_one':
            # The claim-free constant of the ordinary path survives into the bulk path.
            credits = 1
        mem.publish(w, t, o_cursor(o), cfg.get('seed', 0), 'relaxed')
        mem.publish(w, t, o_credit(o), credits, 'relaxed')
    elif a == 'q_lock':
        lock(w, t)
        if not (w.threads[t] and w.threads[t][0][0] == 'link' and w.threads[t][0][1] == op[1]):
            error(w, 'L3: a publishing invocation took the queue mutex for something other than linking its own '
                     'records (T8-10, T10-01, T10-09, T10-10)')
    elif a == 'link':
        o, lo, hi = op[1], op[2], op[3]
        touch_block(w, t, o, PUB, True)
        queue_access(w, t, True)
        if C.mut == 'non_atomic_publication' and w.ops[o][K_] > 1:
            mem.publish(w, t, o_credit(o), latest(w, o_credit(o)) + (hi - lo), 'acq_rel', rmw=True)
        for j in range(lo, hi):
            cred_put(w, o, j, QUEUED)
        batch = tuple((o, j) for j in range(lo, hi))
        if C.control == 'reverse_fresh_batch':
            batch = batch[::-1]
        if C.mut == 'duplicate_batch_record' and len(batch) > 1:
            batch = (batch[0],) + batch[:-1]
        if C.mut == 'batch_linked_at_head':
            w.queue = batch + w.queue
        else:
            w.queue += batch
        fifo_link(w, o, lo, hi)
        if len(batch) > 1 and batch[0] == (o, hi - 1):
            COV.add('queue.reverse_batch')
        opset(w, o, LK_, hi)
        if published(w, o):
            signal(w, 'pub.%d' % o)
            if is_worker(t) and len({x[2] for x in w.inside}) == max(1, w.W):
                COV.add('nested.published_with_every_worker_inside')
                witness(w, 'nested.saturated.%d' % o)
    elif a == 'q_unlock':
        o = op[1]
        unlock(w, t)
        if published(w, o):
            w.pubacc = tuple(x for x in w.pubacc if x != o)
            if o not in w.owe:
                w.owe += (o,)          # This publishing unlock makes this invocation's notify due.
        if (C.mut == 'publisher_polls_before_notify' and published(w, o)
                and w.queue and all(q[0] == o for q in w.queue)):
            prepend(w, t, ('pre_notify_poll', o, 2))
    elif a == 'pre_notify_poll':
        o, remaining = op[1:]
        # V18's bounded polling of a dequeue, represented as its own backend action.
        # The already-planned notification follows if the record was taken or the budget expires.
        if remaining > 1 and any(q[0] == o for q in w.queue):
            prepend(w, t, ('pre_notify_poll', o, remaining - 1))
    elif a == 'notify':
        o = op[1]
        if C.mut == 'notify_via_block':
            touch_block(w, t, o, PUB)
        called = True
        if C.mut == 'drop_wake':
            called = False
        elif C.mut == 'skip_notify_on_worker' and is_worker(t):
            called = False
        elif C.mut == 'single_wake' or (C.mut == 'nested_notify_one' and is_worker(t)):
            sleepers = [x for x in w.parked if x not in w.notified]
            if sleepers:
                w.notified = tuple(sorted(w.notified + (sleepers[0],)))
        else:
            w.notified = tuple(sorted(set(w.notified) | set(w.parked)))
        if called:
            # Only this invocation's own notify call discharges what it owes (T10-11).
            w.owe = tuple(x for x in w.owe if x != o)
            inv_notified(w, t, o)
            if any(x not in w.notified for x in w.parked):
                error(w, 'N6: the notify of a publishing invocation left a parked worker unnotified: it is not '
                         'notify_all (T10-11, T10-13)')
        if C.mut == 'nested_handoff_wait' and is_worker(t) and any(x not in (t,) for x in w.parked) and any(q[0] == o for q in w.queue):
            # Synchronous hand-off: the nested publisher blocks until an idle worker has dequeued the records.
            prepend(w, t, ('await', 'taken.%d' % o))
        if C.mut == 'publisher_waits_terminal_or_deadline':
            prepend(w, t, ('await', 'term.%d' % o, 'timed'))
        if is_worker(t) and any(x != t for x in w.parked):
            if C.mut == 'nested_wait_child_terminal' or (C.mut == 'nested_wait_child_terminal_queued'
                                                        and any(q[0] == o for q in w.queue)):
                drop_rest(w, t, o, ('ret',))
                prepend(w, t, ('await', 'term.%d' % o, 'then_ret', o))
            if C.mut == 'nested_wait_child_terminal_ret_kept':
                prepend(w, t, ('await', 'term.%d' % o))
        COV.add('notify.parked%d' % len(w.parked))
        if C.mut == 'nested_publisher_helps' and is_worker(t):
            # After its notify, a publishing invocation on a pool worker runs one queued record
            # (lock, test, unlink, unlock, activate) before it returns; it never waits.
            prepend(w, t, ('pop', 'help'))
    elif a == 'ret':
        o = op[1]
        if (C.mut == 'publisher_polls_until_taken' or (C.mut == 'publisher_polls_until_deadline' and alt == 1)) \
                and any(q[0] == o for q in w.queue):
            prepend(w, t, op)
            return True
        inv_close(w, t, o)
        if o in w.owe:
            error(w, 'N5: a publishing invocation returned without its own queue notify (T10-11)')
        w.owe = tuple(x for x in w.owe if x != o)
        if C.mut == 'publisher_held_credit':
            prepend(w, t, ('retire', o, PUB, 'pub'))
    else:
        return False
    return True


# ---- worker loop and activations (T10 sections D and R) --------------------
def after_activation(w, t, o, j, ctx):
    """What an activation does once its decrement returned something other than 1."""
    if C.mut == 'poll_after_terminal' and ctx == 'act':
        prepend(w, t, ('poll', o, j, 'extra'))


def unregistered(w, o):
    return C.ops[o].get('token') == 'translated' and 'reg.%d' % o not in w.signals


def register(w, t, o):
    """The first query of a translated token establishes the frontend's registration (lazily).  Its
    completion is a step of its own, before the token is sampled: a forwarder can start in between.
    A request made before the registration is reflected by the registering thread itself, here."""
    signal(w, 'reg.%d' % o)
    COV.add('translated.registered')
    if 'outer.%d' % o in w.signals:
        mem.publish(w, t, o_stop(o), True, 'release')
        signal(w, 'stopped.%d' % o)
        COV.add('translated.request_before_registration_reflected')


def observe(w, t, o, mode, alt):
    """The observation of one poll: what try_query and stop_requested() returned."""
    kind = C.ops[o].get('token', 'none')
    seen = False
    if kind != 'none':
        if len(stop_choices(w, t, o)) > 1:
            COV.add('poll.stale_choice')
        seen = stop_load(w, t, o, alt)
        if not seen and stop_now(w, o):
            COV.add('poll.missed_request')
    elif C.mut == 'nullopt_reads_stop':
        seen = True
    COV.add('poll.%s.%s' % (mode, 'stop' if seen else 'none'))
    if seen:
        witness(w, 'poll_saw_stop.%d' % o)
    return seen


def polled(w, t, op, seen):
    """What the activation does with the result of a poll."""
    o, j, mode = op[1], op[2], op[3]
    if mode == 'cf':
        if C.mut == 'cf_decision_in_local':
            # Mutant: const bool s = __poll(); if (__retire()) __finish(s);  (no __set_stopped())
            prepend(w, t, ('retire', o, j, 'act', 'local', seen))
        elif seen and C.mut == 'cf_mark_after_own_retire':
            # Mutant: bool s = __poll(); if (__retire()) { if (s) __set_stopped(); __finish(); }
            prepend(w, t, ('retire', o, j, 'act', 'mark'))
        elif seen and C.mut != 'drop_dequeue_decision':
            prepend(w, t, ('mark', o, j), ('retire', o, j, 'act'))
        else:
            prepend(w, t, ('retire', o, j, 'act'))
    elif mode == 'loop':
        prepend(w, t, ('cancel', o, j) if seen else ('rdcur', o, j))
    elif mode == 'late':
        # Mutant only (skip_execute_on_late_stop): a poll between a won claim and its execute.
        b, e = op[4], op[5]
        if seen:
            prepend(w, t, ('cancel', o, j))
        else:
            prepend(w, t, ('exec', o, j, b, e), ('exec_ret', o, j, b, e), ('poll', o, j, 'loop'))
    elif mode in ('fin', 'final'):
        # Mutants only (final_repolls_in_cleanup, cleanup_polls): the final activation's own poll
        # feeds the channel, __stopped_ || __poll().
        prepend(w, t, ('cl_read', o, j, op[4], seen))
    elif mode == 'pre':
        # Mutant only (prepublication_poll): the publisher polls and completes with stopped.
        if seen:
            drop_rest(w, t, o, ('spill', 'init', 'q_lock', 'link', 'q_unlock', 'notify', 'ret'))
            prepend(w, t, ('terminal', o, 'stopped', 'pub', ''))
    if C.mut == 'dereg_at_poll_return' and C.ops[o].get('token') == 'translated' and o not in w.dereg:
        prepend(w, t, ('dereg', o), ('dereg_wait', o))


def poised(w, t, o, action, b):
    """Other threads whose next step is the given exchange on o from the same b."""
    return [u for u, s in enumerate(w.threads) if u != t and s and s[0][0] == action and s[0][1] == o and s[0][3] == b]


def step_worker(w, t, op, alt):
    a = op[0]
    if a == 'enter':
        if C.control != 'no_construction_handoff':
            mem.acquire(w, t, w.spawn[op[1]])
        if C.control == 'no_first_step':
            return True
        boot(w, t, 'entry.%d' % op[1])
        if C.mut == 'worker_entry_reads_core_pointer':
            boot(w, t, 'core')          # __worker_main ignores its argument and reads the engine's __core_
        if C.mut == 'worker_waits_ready_at_entry' and phase_read(w, t, None) != 'R':
            prepend(w, t, op)           # an acquire wait loop on the phase before the queue loop
            return True
        w.entered += (t,)
        prepend(w, t, ('pop',))
    elif a == 'pop':
        lock(w, t)
        # Markers appear only in mutant scripts: 'spun' (spin_before_wait: the wait follows the
        # re-lock with no test), 'help' (nested_publisher_helps: one non-blocking pass).
        if op[1:] == ('spun',):
            prepend(w, t, ('wait',))
        else:
            prepend(w, t, ('pred',) + op[1:])
    elif a == 'pred':
        queue_test(w, t)
        if op[1:] == ('peek',):
            return True
        if alt == 1 and C.control == 'predicate_respin_holding_mutex':
            # Classifier control (round 2, finding C): a worker that has parked before tests the empty
            # predicate again while it holds the mutex and a publisher waits at its acquisition.
            prepend(w, t, op)
            return True
        if op[1:] == ('help',):
            prepend(w, t, ('take', 'help') if w.queue else ('w_unlock',))
        elif w.queue:
            if C.mut == 'pop_outside_lock':
                prepend(w, t, ('w_unlock',), ('take', 'unlocked'))
            else:
                prepend(w, t, ('take',))
        elif C.mut == 'spin_before_wait':
            # Back-off between the test and the wait: unlock, spin, re-lock, then wait.
            prepend(w, t, ('w_unlock',), ('pop', 'spun'))
        elif C.control == 'fair_longer_empty_queue_loop' and op[1:] != ('retest',):
            # Classifier control: a correct longer loop.  Unlock, re-lock and test again; the wait
            # follows a test made under the same lock hold, so no wake is lost.
            prepend(w, t, ('w_unlock',), ('pop', 'retest'))
        else:
            prepend(w, t, ('wait',))
    elif a == 'wait':
        if w.owner != t or w.predicate is not True or w.queue:
            error(w, 'L4: wait without an empty predicate tested in this lock hold (T10-12)')
        w.parked = tuple(sorted(w.parked + (t,)))
        w.notified = tuple(x for x in w.notified if x != t)
        unlock(w, t)
        signal(w, 'parked.%d' % (t - nscript()))
        prepend(w, t, ('wake',))
    elif a == 'wake':
        lock(w, t)
        if t in w.notified:
            COV.add('wake.notified')
        else:
            COV.add('wake.spurious')
            if C.spurious >= 0:
                w.spur += 1
        w.parked = tuple(x for x in w.parked if x != t)
        w.notified = tuple(x for x in w.notified if x != t)
        prepend(w, t, ('take',) if C.mut == 'wait_without_recheck' else ('pred',))
    elif a == 'take':
        queue_access(w, t, True)
        if w.predicate is not False:
            error(w, 'L4: take without a nonempty predicate tested in this lock hold (T10-12/14)')
        end_test(w)
        if not w.queue:
            error(w, 'Q1: dequeue from an empty queue')
            if w.owner == t:
                unlock(w, t)
            prepend(w, t, ('pop',))
            return True
        if w.inv[t]:
            error(w, 'H2: record dequeued inside an open publishing invocation (T10-11, T10-13)')
        pick = len(w.queue) - 1 if C.mut == 'take_from_tail' else 0
        o, j = w.queue[pick]
        w.queue = w.queue[:pick] + w.queue[pick + 1:]
        fifo_take(w, o, j)
        if C.mut == 'nested_handoff_wait' and not any(q[0] == o for q in w.queue):
            signal(w, 'taken.%d' % o)
        cred_put(w, o, j, t)
        touch_block(w, t, o, j)
        if C.mut == 'activate_under_lock':
            prepend(w, t, ('act', o, j), ('w_unlock',), ('pop',))
        elif C.mut == 'h6_peek_after_unlock':
            prepend(w, t, ('w_unlock',), ('pred', 'peek'), ('act', o, j), ('pop',))
        elif op[1:] == ('unlocked',):
            # pop_outside_lock: the mutex was released before the unlink
            prepend(w, t, ('act', o, j), ('pop',))
        elif op[1:] == ('help',):
            # nested_publisher_helps: one activation, then back to the publishing invocation
            prepend(w, t, ('w_unlock',), ('act', o, j))
        else:
            prepend(w, t, ('w_unlock',), ('act', o, j), ('pop',))
    elif a == 'w_unlock':
        unlock(w, t)
    elif a == 'act':
        o, j = op[1], op[2]
        touch_block(w, t, o, j)
        tag = 'acted.%d.%d' % (o, t)
        if tag in w.signals:
            COV.add('one_worker_two_records')
            if C.control == 'delayed_first_activation_access':
                # A delayed action of this worker's first activation of the operation, performed
                # while the worker holds the credit of another record.
                touch_block(w, t, o, min(x for x, h in enumerate(w.cred[o]) if h == RELEASED))
        signal(w, tag)
        change(w, 'curobs', t, -1)
        loop = is_bulk(o)
        if C.mut == 'zero_count_runs_claim_loop':
            # Dispatch on "is a bulk virtual" (__items_ != nullptr) instead of n >= 1.
            loop = C.ops[o]['kind'] != 'ordinary'
        first = (('poll', o, j, 'loop' if loop else 'cf'),)
        if C.mut == 'first_poll_after_claim' and loop:
            # Mutant: for (;;) { b = load; if (b == n) break; if (CAS(b, e)) execute(b, e); if (poll()) { cancel(); break; } }
            first = (('rdcur', o, j),)
        if C.mut == 'discarded_second_query' and not loop:
            # (void)__poll(); in front of the dequeue decision: a query whose result is thrown away.
            first = (('poll', o, j, 'discard'),) + first
        if C.mut == 'skip_poll_after_park' and not loop and 'parked.%d' % (t - nscript()) in w.signals:
            # A worker that has waited before takes the decision "not stopped" without asking.
            first = (('retire', o, j, 'act'),)
        prepend(w, t, *first)
    elif a == 'poll':
        o, j, mode = op[1], op[2], op[3]
        cfg = C.ops[o]
        hold = dict(cfg.get('poll_hold', ())).get(j)
        tag = 'pollheld.%d.%d' % (o, j)
        # Entry of the proxy call: no pool mutex, the batch is published, and the credit of this
        # very activation (or its final right) is live.  Checked at entry, also for a held call.
        no_mutex(w, t, 'poll')
        if not published(w, o):
            error(w, 'P2: poll before publication (T10-08)')
        touch_r(w, t, o, j)
        if published(w, o):
            poll_credit(w, t, o, j)     # before publication there is no record credit at all: that is P2
        query_enter(w, o, j)
        held = bool(hold) and mode in ('loop', 'cf') and tag not in w.signals
        first = unregistered(w, o)
        reflected = False
        if first and C.control.startswith('indivisible_first_registration'):
            # Control: the registration and the sample are one step, as before the round-2 split.
            register(w, t, o)
            first = False
            if 'outer.%d' % o in w.signals:
                # O-M-E: the registering thread reflected an earlier request, so its own sample,
                # in the same step, reads the value it has just published, in every memory mode.
                alt = stop_last(w, o)
                reflected = True
                COV.add('translated.indivisible.reflected_request_is_sampled')
        if held or first:
            # A held poll is three steps: entry, the observation, the return (T10-64 b).  The call
            # stays open across the hold and between the observation and the return.  The first
            # query of a translated token is split the same way: entry, registration, sample, return.
            w.polling += ((o, t, j),)
            steps = (('poll_obs', o, j, mode) + op[4:],)
            if held:
                signal(w, tag)
                signal(w, 'inpoll.%d.%d' % (o, j))
                steps = (('await', hold, 'call'),) + steps
            prepend(w, t, *steps)
            return True
        seen = observe(w, t, o, mode, alt)
        assert seen or not reflected, 'the registering thread missed the request it reflected (O-M-E)'
        query_done(w, t, o, j, seen)
        polled(w, t, op, seen)
    elif a == 'poll_obs':
        o, j, mode = op[1], op[2], op[3]
        no_mutex(w, t, 'a poll (registration or sample)')
        touch_r(w, t, o, j)
        poll_credit(w, t, o, j)
        if unregistered(w, o):
            register(w, t, o)
            if C.mut == 'translated_sample_under_queue_mutex':
                # Mutant: try_query has returned; std::unique_lock lk{__mtx_}; then stop_requested().
                lock(w, t)
            prepend(w, t, op)           # the sample is the next step of this call
            return True
        seen = observe(w, t, o, mode, alt)
        if C.mut == 'translated_sample_under_queue_mutex' and w.owner == t:
            unlock(w, t)
        prepend(w, t, ('poll_ret', o, j, mode, seen) + op[4:])
    elif a == 'poll_ret':
        o, j, seen = op[1], op[2], op[4]
        no_mutex(w, t, 'a poll (return)')
        touch_r(w, t, o, j)
        poll_credit(w, t, o, j)
        op = ('poll', o, j, op[3]) + op[5:]
        query_done(w, t, o, j, seen)
        w.polling = tuple(x for x in w.polling if x != (o, t, j))
        if 'heldpoll.peer.%d.%d' % (o, j) in w.wit:
            COV.add('poll.held.peer_retired_while_open')
            witness(w, 'heldpoll.returned.%d.%d' % (o, j))
        if 'stopreq.after_sample.%d.%d' % (o, j) in w.wit:
            COV.add('poll.held.request_after_sample_before_return')
        polled(w, t, op, seen)
    elif a == 'rdcur':
        o, j = op[1], op[2]
        touch_block(w, t, o, j)
        b = cursor_load(w, t, o, alt)
        n = C.ops[o]['n']
        query_act(w, o, j, False, 'a cursor read', b == n)
        if b == n:
            COV.add('cursor.exhausted_read')
            if 'sat.lost.%d.%d' % (o, t) in w.wit:
                COV.add('saturate.paired_final_claim_then_exhausted_read')
            # No exchange follows this poll: a request made meanwhile was not "between".
            witness_move(w, 'stopreq.poised.%d.%d' % (o, t), '')
            if C.mut == 'repoll_exhausted':
                prepend(w, t, ('poll', o, j, 'loop'))
            else:
                prepend(w, t, ('retire', o, j, 'act'))
        else:
            prepend(w, t, ('claim', o, j, b))
    elif a == 'claim':
        o, j, b = op[1], op[2], op[3]
        hold = dict(C.ops[o].get('claim_hold', ())).get(j)
        tag = 'claimheld.%d.%d' % (o, j)
        if hold and tag not in w.signals:
            # T10-60: the test policy's scheduling point before a contested exchange.
            signal(w, tag)
            prepend(w, t, ('await', hold, 'call'), op)
            return True
        touch_block(w, t, o, j)
        cursor_expected(w, t, o, b)
        if 'stopreq.poised.%d.%d' % (o, t) in w.wit:
            witness_move(w, 'stopreq.poised.%d.%d' % (o, t), 'stopat.between_poll_and_exchange.%d' % o)
        n, c = C.ops[o]['n'], w.ops[o][C_]
        now = cursor_now(w, o)
        e = b + min(c, n - b)
        if C.mut == 'short_chunk':
            e = b + 1
        if C.mut == 'wrapping_cursor':
            e = (b + c) % (C.size_max + 1) if C.size_max else b + c
        if C.mut == 'clamp_after_add':
            # e = std::min(b + c, n): the sum is formed in size_t and wraps at SIZE_MAX + 1.
            e = min((b + c) % (C.size_max + 1) if C.size_max else b + c, n)
        won = now == b and alt == 0
        if C.mut == 'double_claim':
            won = True
        if not won:
            cursor_load(w, t, o, cursor_last(w, o))
            COV.add('claim.lost')
        if C.control == 'fair_spin_idle_sleeper' and alt == 1:
            # Classifier control: retry the exchange internally, without returning
            # a result to the activation or making a recurring foreign call.
            prepend(w, t, op)
            return True
        loop_step(w, o, j, 'claim', 'exec' if won else 'poll')
        if not won:
            # A completed strong exchange fails only against a different, advanced cursor (T10-50).
            if now == b and C.control != 'fair_spin_through_poll':
                error(w, 'C4: a failed cursor exchange observed an unchanged cursor (T10-50)')
            if 'rc.cancel_first.%d.%d' % (o, t) in w.wit:
                witness(w, 'rc.cancel_first.loser.%d' % o)
            if 'sat.pair.%d.%d' % (o, t) in w.wit:
                witness(w, 'sat.lost.%d.%d' % (o, t))
            nxt = ('poll', o, j, 'loop')
            if C.mut == 'poll_hoisted_out_of_loop':
                nxt = ('rdcur', o, j)
            if C.mut == 'failed_claim_skips_poll':
                # Inner retry loop: do { ... } while (!CAS(b, e)) with no poll after a failure.
                nxt = ('rdcur', o, j)
            prepend(w, t, nxt)
            return True
        if not (b < e <= n):
            error(w, 'C3: claim outside b < e <= n')
        if b != now or e != min(b + c, n) or (C.ops[o]['kind'] == 'unchunked' and e != b + 1):
            error(w, 'C6: claim does not advance the current cursor by the required interval (T10-18/19/20)')
        if 'cancel_won.%d' % o in w.facts:
            error(w, 'C1: claim succeeded after a successful cancel')
        if any(x[0] < e and b < x[1] for x in w.claims[o]):
            error(w, 'X1: an index claimed twice')
        # A claim belongs to the activation (record j) that won it: won (0), entered (1), returned (2).
        claim_put(w, o, w.claims[o] + ((b, e, j, 0),))
        if e == n:
            for u in poised(w, t, o, 'cancel_cas', b):
                witness(w, 'rc.claim_first.%d.%d' % (o, u))
            for u in poised(w, t, o, 'claim', b):
                witness(w, 'sat.pair.%d.%d' % (o, u))
        cursor_store(w, t, o, e)
        if e == n:
            fact(w, 'claimed_n.%d' % o)
            if stop_now(w, o) and C.ops[o].get('token', 'none') != 'none':
                COV.add('final_claim.with_request_pending')
        rest = (('exec', o, j, b, e), ('exec_ret', o, j, b, e), ('poll', o, j, 'loop'))
        if C.mut == 'execute_unclamped_end':
            # The CAS takes [b, e) but the call is __items_->execute(__b, __b + __c_), formed in size_t.
            x = (b + c) % (C.size_max + 1) if C.size_max else b + c
            rest = (('exec', o, j, b, x), ('exec_ret', o, j, b, x), ('poll', o, j, 'loop'))
        if C.mut == 'terminal_before_last_exit' and e == n:
            rest = (('retire', o, j, 'act'), ('exec', o, j, b, e), ('exec_ret', o, j, b, e))
        if C.mut == 'poll_hoisted_out_of_loop':
            rest = rest[:-1] + (('rdcur', o, j),)
        if C.mut == 'skip_execute_on_late_stop':
            rest = (('poll', o, j, 'late', b, e),)
        if C.mut == 'final_by_last_claim' and e == n:
            # Nothing is left to claim: leave the loop and finish as the activation that ran the last chunk.
            rest = (('exec', o, j, b, e), ('exec_ret', o, j, b, e), ('retire', o, j, 'act', 'last'))
        prepend(w, t, *rest)
    elif a == 'exec':
        o, j, b, e = op[1], op[2], op[3], op[4]
        loop_step(w, o, j, 'exec', 'exec_ret')
        no_mutex(w, t, 'execute')
        touch_r(w, t, o, j)
        if not is_worker(t):
            error(w, 'A1: execute on a thread that is not a pool worker')
        if sum(x == (b, e, j, 0) for x in w.claims[o]) != 1:
            error(w, 'X2: execute without exactly one won, not yet entered claim of this activation (T10-20)')
        claim_put(w, o, tuple((b, e, j, 1) if x == (b, e, j, 0) else x for x in w.claims[o]))
        w.inside += ((o, b, t),)
        if len({x[2] for x in w.inside}) >= 2:
            COV.add('two_workers_inside')
        signal(w, 'in.%d.%d' % (o, b))
        cfg = C.ops[o]
        extra = ()
        hold = dict(cfg.get('hold', ())).get(b)
        if hold:
            extra += (('await', hold, 'call'),)
        extra += tuple(('submit', x) for x in dict(cfg.get('on_execute', ())).get(b, ()))
        if extra:
            prepend(w, t, *extra)
    elif a == 'exec_ret':
        o, j, b, e = op[1], op[2], op[3], op[4]
        if o >= 0:
            loop_step(w, o, j, 'exec_ret', 'poll')
            touch_r(w, t, o, j)
            if sum(x == (b, e, j, 1) for x in w.claims[o]) != 1:
                error(w, 'X3: execute returned without exactly one entered claim of this activation (T10-20)')
            claim_put(w, o, tuple((b, e, j, 2) if x == (b, e, j, 1) else x for x in w.claims[o]))
        w.inside = tuple(x for x in w.inside if not (x[0] == o and x[1] == b))
    elif a == 'cancel':
        o, j = op[1], op[2]
        touch_block(w, t, o, j)
        b = cursor_load(w, t, o, alt)
        n = C.ops[o]['n']
        query_act(w, o, j, True, 'a cancel', b == n)
        if b == n:
            COV.add('cancel.lost')
            if 'claimed_n.%d' % o in w.facts:
                COV.add('cancel.lost_to_final_claim')
            if C.mut == 'cancel_after_final_claim':
                prepend(w, t, ('mark', o, j), ('retire', o, j, 'act'))
            elif C.mut == 'repoll_lost_cancel':
                prepend(w, t, ('poll', o, j, 'loop'))
            else:
                prepend(w, t, ('retire', o, j, 'act'))
        else:
            prepend(w, t, ('cancel_cas', o, j, b))
    elif a == 'cancel_cas':
        o, j, b = op[1], op[2], op[3]
        touch_block(w, t, o, j)
        cursor_expected(w, t, o, b)
        n = C.ops[o]['n']
        now = cursor_now(w, o)
        lost = now != b
        if C.mut == 'cancel_by_store':
            # Mutant: if (b != n) { __cursor_.store(__n_); __stopped_ = true; }: the decision is the read.
            lost = False
        if C.mut == 'weak_cancel_cas' and alt == 1:
            lost = True                 # a spurious failure of compare_exchange_weak
        if lost and now == b:
            error(w, 'C4: a failed cancel exchange observed an unchanged cursor (T10-21, T10-50)')
        if not lost and (b != now or b >= n):
            error(w, 'C6: cancel succeeded without the current unclaimed cursor (T10-21)')
        loop_step(w, o, j, 'cancel_cas', 'mark' if not lost else 'retire' if now == n else 'cancel_cas')
        if lost:
            # The failed exchange is the re-read of T10-21: it leaves the observed value in b.
            cursor_load(w, t, o, cursor_last(w, o))
            COV.add('cancel.retry')
            if 'rc.claim_first.%d.%d' % (o, t) in w.wit:
                witness(w, 'rc.claim_first.loser.%d' % o)
            if C.mut == 'cancel_cas_stale_expected':
                prepend(w, t, ('cancel_cas', o, j, b))
            elif C.mut == 'repoll_failed_cancel_cas':
                prepend(w, t, ('poll', o, j, 'loop'))
            elif now == n:
                COV.add('cancel.lost')
                if 'claimed_n.%d' % o in w.facts:
                    COV.add('cancel.lost_to_final_claim')
                if C.mut == 'cancel_after_final_claim':
                    prepend(w, t, ('mark', o, j), ('retire', o, j, 'act'))
                else:
                    prepend(w, t, ('retire', o, j, 'act'))
            else:
                prepend(w, t, ('cancel_cas', o, j, now))
            return True
        fact(w, 'cancel_won.%d' % o)
        cancel_winner(w, o, j)
        fact(w, 'cancel_from.%d.%d' % (o, b))
        COV.add('cancel.won.from%d' % (b - C.ops[o].get('seed', 0)))
        c = w.ops[o][C_]
        if b + min(c, n - b) == n:
            for u in poised(w, t, o, 'claim', b):
                witness(w, 'rc.cancel_first.%d.%d' % (o, u))
        if C.mut != 'claim_after_cancel':
            cursor_store(w, t, o, n)
        if C.mut == 'credit_leak_on_stop':
            prepend(w, t, ('mark', o, j))
        elif C.mut == 'repoll_won_cancel':
            prepend(w, t, ('mark', o, j), ('poll', o, j, 'loop'))
        elif C.mut == 'mark_after_own_retire':
            prepend(w, t, ('retire', o, j, 'act', 'mark'))
        else:
            prepend(w, t, ('mark', o, j), ('retire', o, j, 'act'))
    elif a == 'mark':
        o, j = op[1], op[2]
        loop_step(w, o, j, 'mark', 'retire')
        if not is_bulk(o) and (not 0 <= j < len(w.pq[o]) or w.pq[o][j][:3] != (1, 1, True)):
            error(w, 'PQ4: stopped mark by a claim-free activation whose single completed query did not return stop (T10-16/17)')
        touch_block(w, t, o, j)
        touch_mark(w, t, o, True)
        opset(w, o, MK_, True)
    elif a == 'retire':
        o, j, ctx = op[1], op[2], op[3]
        late = op[4:] == ('mark',)      # mutant only (mark_after_own_retire): the mark is still to be written
        query_settled(w, o, j)
        touch_block(w, t, o, j)
        if C.mut == 'retire_load_store' and op[4:5] != ('store',):
            # (__credits_ = __credits_ - 1) == 0: first an atomic load (seq_cst, so acquire) ...
            prepend(w, t, op + ('store', count_load(w, t, o, count_last(w, o))))
            return True
        if op[4:5] == ('store',):
            # ... then a separate store (release) of the loaded value minus one; no read-modify-write.
            old = op[5]
            rmw, order = False, 'release'
        else:
            old = count_now(w, o)
            rmw, order = True, 'acq_rel'
            if C.mut == 'retire_without_acquire' or C.control == 'receiver_only_credit_chain':
                order = 'release'
            if C.mut == 'cf_release_by_store' and not is_bulk(o):
                # Mutant: k == 1, so: __credits_.store(0, std::memory_order_relaxed); __finish();
                rmw, order, old = False, 'relaxed', 1
        count_write(w, t, o, old - 1, order, rmw)
        release_form(w, t, o, j, rmw, order, old)
        if old < 1:
            error(w, 'K1: credit count below zero')
        # The record credit, tracked apart from the count the implementation keeps.
        if 0 <= j < len(w.cred[o]) and w.cred[o][j] == t:
            cred_put(w, o, j, RELEASED)
        else:
            error(w, 'K2: a credit released by an invocation that holds no record credit (J-T10-6)')
        last_credit = all(h == RELEASED for h in w.cred[o])
        if last_credit:
            fin_put(w, o, (t, j))
        if 'heldpoll.returned.%d.%d' % (o, j) in w.wit:
            witness(w, 'heldpoll.retired.%d' % o)
        if old == 1 and not last_credit:
            error(w, 'K3: finality decided while a record credit is live (T10-29)')
        if old != 1 and 'cancel_won.%d' % o in w.facts and not w.ops[o][MK_]:
            # T10-64 (a): another activation retires between a winning cancel and its mark write.
            witness(w, 'delayed_mark.%d' % o)
        if old != 1:
            for x in w.polling:
                if x[0] == o and x[1] != t:
                    # A peer's non-final decrement while a poll of the operation is open (T10-64 b).
                    signal(w, 'retired_in_poll.%d' % o)
                    witness(w, 'heldpoll.peer.%d.%d' % (o, x[2]))
        if C.mut == 'second_count_load' or (C.mut == 'final_count_recheck' and old == 1):
            prepend(w, t, ('recount', o, j, ctx))
        elif old == 1 or op[4:] == ('last',) or C.mut == 'discard_retire_result':
            # ('last',) is a marker of final_by_last_claim only: "I ran the last chunk" also finishes.
            COV.add('final.%s' % ctx)
            if C.mut == 'read_terminal_data_after_destroy':
                prepend(w, t, ('cl_destroy', o, j), ('cl_read', o, j, ctx, 'destroyed'))
            elif C.mut == 'cleanup_polls' or C.control == 'extra_poll_under_final_right':
                prepend(w, t, ('poll', o, j, 'final', ctx))
            elif C.mut == 'final_repolls_in_cleanup':
                # __finish computes the channel as __stopped_ || __poll(): one more fresh poll.
                prepend(w, t, ('poll', o, j, 'fin', ctx))
            else:
                prepend(w, t, *((('mark', o, j),) if late else ()),
                        ('cl_read', o, j, ctx) + op[4:6] * (op[4:5] == ('local',)))
        else:
            COV.add('retire.nonfinal')
            signal(w, 'nonfinal.%d' % o)
            if late:
                prepend(w, t, ('mark', o, j))
            after_activation(w, t, o, j, ctx)
    elif a == 'recount':
        o, j, ctx = op[1], op[2], op[3]
        touch_block(w, t, o, j)
        if count_load(w, t, o, count_last(w, o)) == 0:
            prepend(w, t, ('cl_read', o, j, ctx))

    elif a == 'cl_read':
        # T10-31 (1)(2): the channel, r, the spill flag and the base are copied into locals.  The
        # locals travel in the steps that follow; nothing after the destruction reads the block.
        o, j, ctx = op[1], op[2], op[3]
        destroyed = op[4:5] == ('destroyed',)       # mutant only: the copy follows the destruction
        final_by_return(w, o, j, 'the cleanup')
        touch_block(w, t, o, j)
        touch_mark(w, t, o)
        if C.mut == 'cf_token_kept_past_decrement' and not is_bulk(o) and C.ops[o].get('token', 'none') != 'none':
            # Mutant: the token returned by the dequeue poll is kept in a local of __activate and
            # stop_requested() is called on it again after the decrement; the result is discarded.
            touch_r(w, t, o, j)
            stop_load(w, t, o, stop_last(w, o))
        if C.mut == 'final_cursor_read':
            # Mutant: FORGE_ASSERT(__stopped_ || __cursor_.load(std::memory_order_relaxed) == __n_);
            cursor_load(w, t, o, cursor_last(w, o))
        if any(x[0] == o for x in w.polling):
            error(w, 'T7: cleanup began while a poll of the operation is open (T10-64 b)')
        # E-3/E-5, checked directly: the last receiver access of every other activation happens
        # before the final activation's cleanup (the credit chain carries it).
        for jj, clock in w.rclk[o]:
            if jj != j:
                if any(x > y for x, y in zip(clock, w.vc[t])):
                    error(w, 'HB2: a non-final activation\'s last receiver access is not ordered before the cleanup (E-3, E-5)')
                else:
                    COV.add('hb.receiver.nonfinal_access_before_cleanup')
        cl_step(w, o, 2 if destroyed else 0, 2 if destroyed else 1, 'copy')
        channel = 'stopped' if w.ops[o][MK_] or op[4:] == (True,) or op[4:] == ('local', True) else 'value'
        spilled = w.ops[o][SP_] == 1                # the header's spill flag, read while the block is alive
        term = ('terminal', o, channel, ctx, '', j)
        free = (('cl_free', o, j),) if spilled else ()
        tail = free + (term,)
        if C.mut == 'free_after_terminal' or C.control == 'late_free_on_fit':
            tail = (term,) + free
        if C.mut == 'spill_flag_read_after_destroy':
            # Only the channel and r are copied; the spill flag is read from the header after std::destroy_at.
            tail = (('cl_flag', o, j, term),)
        prepend(w, t, *(tail if destroyed else (('cl_destroy', o, j),) + tail))
    elif a == 'cl_destroy':
        o, j = op[1], op[2]
        touch_block(w, t, o, j, True)
        cl_step(w, o, 1, 2, 'destroy')
        opset(w, o, B_, 2)
    elif a == 'cl_flag':
        # Mutant only (spill_flag_read_after_destroy).
        o, j, term = op[1], op[2], op[3]
        touch_block(w, t, o, j)
        prepend(w, t, *((('cl_free', o, j),) if w.ops[o][SP_] == 1 else ()), term)
    elif a == 'cl_free':
        o, j = op[1], op[2]
        cl_step(w, o, 2, 3, 'free')
        no_mutex(w, t, 'spill deallocation')
        if w.ops[o][SP_] != 1:
            error(w, 'R5: spill deallocation without a live spill allocation (T10-05)')
        if w.fin[o] != (t, j):
            error(w, 'H1: spill freed by an activation that is not the final one')
        spill_free(w, o)
        opset(w, o, SP_, 2)
        COV.add('spill.freed_before_terminal')
    elif a == 'terminal':
        o, channel, ctx, why = op[1], op[2], op[3], op[4]
        j = op[5] if len(op) > 5 else PUB
        cfg = C.ops[o]
        no_mutex(w, t, 'terminal')
        touch_r(w, t, o, j, True)
        if any(x[0] == o for x in w.terminals):
            error(w, 'T1: second terminal for one submission')
        if any(x[3] != 2 for x in w.claims[o]):
            error(w, 'T2: terminal entered before every claimed interval was executed and returned')
        if any(x[0] == o for x in w.polling):
            error(w, 'T7: terminal entered while a poll of the operation is open (T10-64 b)')
        if ctx != 'act':
            inv_close(w, t, o)
            if w.allocation[o] != ('threw' if why == 'spill' else '') or w.spl[o] != (0, 0):
                error(w, 'R7: caller error disagrees with the spill call and its outcome (T10-05/06/36)')
            if w.ops[o][LK_]:
                error(w, 'T3: caller-side terminal after publication')
            if channel != 'error':
                error(w, 'T4: value or stopped entered by the publishing invocation')
            if w.subm[o] != t:
                error(w, 'T8: caller-side error on a thread other than the submitting one')
            if why in ('launch', 'block', 'core', 'detach', 'shared'):
                # The observer's error: this submission's own attempt, its injected fault, and the
                # owner's store, notify and compare-and-clear all before it (T8-13, T8-41).
                mine = [i for i, r in enumerate(w.att) if r[:2] == (t, o)]
                if len(mine) == 1 and w.att[mine[0]][2] == 3 and w.att[mine[0]][4]:
                    att_report(w, mine[0])
                else:
                    error(w, 'N2: observer error without this submission\'s own faulted attempt having finished '
                             'its store, notify and compare-and-clear (T8-13, T8-41)')
        else:
            if not is_worker(t):
                error(w, 'A1: terminal of a published batch on a thread that is not a pool worker')
            if w.fin[o] != (t, j):
                error(w, 'T4: terminal of a published batch entered by an activation that is not the final one')
            if count_now(w, o) != 0:
                error(w, 'T5: terminal entered while a credit is outstanding')
            final_by_return(w, o, j, 'the terminal')
            if (channel == 'stopped') != bool(w.ops[o][MK_]):
                error(w, 'CH: the channel of the backend terminal is not what the stopped mark says; the mark is the '
                         'only carrier of the decision to the cleanup (T10-16, T10-21, T10-31)')
            if w.spl[o] != ((1, 1) if cfg.get('span', 'fit') != 'fit' else (0, 0)):
                error(w, 'R6: allocations and deallocations %r at the terminal: exactly one each for a spill, none for '
                         'a fit (T10-04, T10-05, T10-31)' % (w.spl[o],))
            if w.allocation[o] != ('returned' if cfg.get('span', 'fit') != 'fit' else ''):
                error(w, 'R7: published batch without the required spill outcome (T10-04/05/06)')
            # Copy, destroy, the free if and only if there is a spill, terminal.
            cl_step(w, o, 3 if w.ops[o][SP_] else 2, 4, 'terminal')
            if w.ops[o][B_] != 2:
                error(w, 'T6: terminal entered before the block lifetime ended')
            if w.ops[o][SP_] == 1:
                error(w, 'R4: terminal entered with the spill not freed (T10-05, T10-31)')
            fin_put(w, o, NOBODY)               # the final right ends at terminal entry
        w.terminals += ((o, channel, t),)
        opset(w, o, R_, 0)                       # backend access to r and s ends here
        signal(w, 'term.%d' % o)
        COV.add('terminal.%s%s' % (channel, '.' + why if why else ''))
        for x in w.wit:
            if x.startswith('stopat.') and x.endswith('.%d' % o):
                COV.add('stop.%s.%s' % (x.split('.')[1], channel))
        if channel == 'value' and 'rc.claim_first.loser.%d' % o in w.wit:
            COV.add('race.claim_first.witnessed')
        if channel == 'stopped' and 'rc.cancel_first.loser.%d' % o in w.wit:
            COV.add('race.cancel_first.witnessed')
        if channel == 'stopped' and 'delayed_mark.%d' % o in w.wit:
            COV.add('delayed_mark_writer.stopped')
        if 'heldpoll.retired.%d' % o in w.wit:
            COV.add('poll.held.peer_retired_while_open_then_poller_retired_then_terminal')
        if channel == 'value' and 'resub.waited.%d' % o in w.wit:
            COV.add('resubmit.failed_owner_waits_on_other_winner_then_value')
        if 'nested.saturated.%d' % o in w.wit:
            COV.add('nested.saturated_child_completed')
        extra = ()
        if cfg.get('token') == 'translated':
            if o in w.fwd:
                witness(w, 'fwd.at_terminal.%d' % o)
            # The frontend continuation carries the channel the backend committed.
            extra += (('dereg', o), ('dereg_wait', o), ('outward', o, channel))
            if C.mut == 'dereg_at_poll_return' and o in w.dereg:
                extra = (('outward', o, channel),)
            if C.control == 'outward_without_wait':
                extra = (('dereg', o), ('outward', o, channel))
            if C.mut == 'dereg_after_wait':
                # The proxy terminal waits until no forwarder runs and only then commits the
                # removal: a forwarder that starts in between is neither refused nor waited for.
                extra = (('dereg_wait', o), ('dereg', o), ('outward', o, channel))
        else:
            opset(w, o, OUT_, channel)
        follow = cfg.get('on_error', ()) if channel == 'error' else cfg.get('on_terminal', ())
        extra += tuple(('submit', x) for x in follow)
        if cfg.get('hold_terminal'):
            w.inside += ((-1 - o, 0, t),)
            if len({x[2] for x in w.inside}) >= 2:
                COV.add('two_workers_inside')
            signal(w, 'interm.%d' % o)
            extra += (('await', cfg['hold_terminal'], 'call'), ('exec_ret', -1 - o, 0, 0, 0))
        if C.mut == 'record_read_after_terminal' and channel != 'error':
            extra += (('rec_read', o, j),)
        if extra:
            prepend(w, t, *extra)
    elif a == 'rec_read':
        touch_block(w, t, op[1], op[2])
    else:
        return False
    return True


def step_script(w, t, op, alt):
    a = op[0]
    if a in ('dereg', 'dereg_wait', 'outward'):
        # The proxy terminal runs on the thread that entered it. Its removal and
        # any wait are inside that terminal, before the same thread delivers outward.
        o = op[1]
        if (C.ops[o].get('token') != 'translated' or not any(x[0] == o and x[2] == t for x in w.terminals)
                or w.ops[o][OUT_] or (o in w.dereg) != (a != 'dereg')):
            error(w, 'F2: translated removal, wait or outward delivery outside the proxy terminal order (T10-35/51)')
    if a == 'signal':
        signal(w, op[1])
    elif a == 'await':
        if op[2:3] == ('then_ret',):
            prepend(w, t, ('ret', op[3]))
    elif a == 'stop':
        stop_milestones(w, op[1])
        mem.publish(w, t, o_stop(op[1]), True, 'release')
        signal(w, 'stopped.%d' % op[1])
    elif a == 'fwd_begin':
        o = op[1]
        if o in w.dereg:
            # The removal is committed: no new callback starts.
            COV.add('forwarder.after_removal')
            change(w, 'threads', t, tuple(x for x in w.threads[t] if x != ('fwd_end', o)))
        elif 'reg.%d' % o not in w.signals:
            # No query has established the registration yet: no callback exists to run.  The
            # request stays with the outer source and is reflected when the first query registers.
            COV.add('forwarder.before_registration')
            stop_milestones(w, o)
            signal(w, 'outer.%d' % o)
            change(w, 'threads', t, tuple(x for x in w.threads[t] if x != ('fwd_end', o)))
        else:
            w.fwd += (o,)
            stop_milestones(w, o)
            mem.publish(w, t, o_stop(o), True, 'release')
            signal(w, 'stopped.%d' % o)
    elif a == 'fwd_end':
        o = op[1]
        if w.ops[o][OUT_]:
            error(w, 'F1: a forwarder was still running at the outward completion (T10-35/51)')
        mem.access(w, t, 'rx.%d' % o)
        w.fwd = tuple(x for x in w.fwd if x != o)
        change(w, 'fsync', o, synchronization(w, t))
    elif a == 'dereg':
        o = op[1]
        w.dereg += (o,)
        COV.add('dereg')
        # M-03, one realizable history: the registration exists (a forwarder runs only then), no
        # poll saw the request, the backend committed value, and the forwarder overlaps the removal.
        if o in w.fwd and 'poll_saw_stop.%d' % o not in w.wit and any(x[:2] == (o, 'value') for x in w.terminals):
            witness(w, 'tr.overlap.%d' % o)
        # The other realizable history of the split first query: registered, then the request, then
        # the sample sees it, the backend commits stopped, and the forwarder still overlaps the removal.
        if o in w.fwd and 'poll_saw_stop.%d' % o in w.wit and any(x[:2] == (o, 'stopped') for x in w.terminals):
            witness(w, 'tr.overlap_stopped.%d' % o)
    elif a == 'dereg_wait':
        o = op[1]
        # dereg_wait_relaxed: the wait sees the forwarder's return through a relaxed load of the
        # adapter's "running" flag, so nothing the forwarder did happens before the outward completion.
        if w.fsync[o] is not None and C.mut != 'dereg_wait_relaxed':
            mem.acquire(w, t, w.fsync[o])
    elif a == 'outward':
        o = op[1]
        if o in w.fwd:
            error(w, 'F1: a forwarder was still running at the outward completion (T10-35/51)')
        mem.access(w, t, 'rx.%d' % o, True)
        delivered = op[2]
        if C.control == 'wrong_outward_channel' and delivered == 'value' and latest(w, o_stop(o)):
            # Control: the continuation derives its channel from the token instead of the committed one.
            delivered = 'stopped'
        opset(w, o, OUT_, delivered)    # the channel actually delivered outward
        if 'fwd.at_terminal.%d' % o in w.wit:
            COV.add('forwarder.in_flight_at_terminal_returned_before_outward')
        if 'tr.overlap.%d' % o in w.wit and o not in w.fwd and delivered == 'value':
            COV.add('translated.registered_negative_poll_value_forwarder_overlaps_removal_returns_outward_value')
        if 'tr.overlap_stopped.%d' % o in w.wit and o not in w.fwd and delivered == 'stopped':
            COV.add('translated.registered_then_request_sampled_stopped_forwarder_overlaps_removal_returns_outward_stopped')
    else:
        return False
    return True


# The only steps a thread takes while it holds the queue mutex (T10-10, T10-12, T10-14): the
# publisher's link and unlock, the worker's predicate test, unlink, wait and unlock.  Every other
# step is outside the mutex by T10-01, T8-10 and T10-10; the rule is on the whole step set, not on
# a list of steps that must not be locked.
UNDER_MUTEX = ('link', 'q_unlock', 'pred', 'take', 'wait', 'w_unlock')


def execute(w, t, op, alt=0):
    global STEPPER
    COV.add(op[0])
    if w.owner == t and op[0] not in UNDER_MUTEX:
        error(w, 'L2: %s while holding the queue mutex (T10-01, T10-10)' % op[0])
    depth = len(w.inv[t])
    after_notify = depth and w.inv[t][-1][2] and not w.inv[t][-1][1]
    due = w.inv[t][-1][0] if depth and w.inv[t][-1][0] in w.owe else None
    # A stepper returns False only for an action that is not its own.
    for stepper in (step_start, step_publish, step_worker, step_script):
        STEPPER = stepper.__name__
        done = stepper(w, t, op, alt) is not False
        STEPPER = ''
        if done:
            if due is not None and not (op == ('notify', due) and len(w.inv[t]) == depth
                                        and w.inv[t][-1] == (due, '', 1) and due not in w.owe):
                error(w, 'N8: the next backend action after the publishing unlock did not issue its queue notify '
                         '(T10-11, T10-13)')
            if after_notify and len(w.inv[t]) != depth - 1:
                error(w, 'N8: a publishing invocation took a step after its notify that is not its return (T10-11, T10-13)')
            return
    raise ValueError(op)


def moves(w):
    out = []
    for t, script in enumerate(w.threads):
        if not script or not enabled(w, t, script[0]):
            continue
        for alt in choices(w, t, script[0]):
            v = copy.copy(w)
            change(v, 'threads', t, script[1:])
            execute(v, t, script[0], alt)
            # The thread's clock advances after every step that published something (a mutex
            # release, an atomic store or RMW, a thread construction, a forwarder return):
            # later events of the thread must not look ordered before that publication's
            # acquirers.  Steps that publish nothing keep the clock, which keeps the HB state
            # space finite and small.
            if (C.hb or C.stale) and (v.mutex_pub is not w.mutex_pub or v.hist is not w.hist
                                      or v.spawn is not w.spawn or v.fsync is not w.fsync):
                change(v, 'vc', t, put(v.vc[t], t, v.vc[t][t] + 1))
            out.append(((t, script[0]), v))
    return out


def successors(k):
    w = state(k)
    if w.errors:
        return []
    out = moves(w)
    if not C.fair:
        # The large and clocked graphs do not get a second, full SCC search. A set of
        # exact self-edges is itself a candidate SCC, including when no *one* edge is
        # fair. Test the complete set of call-free self-edges at this vertex.
        loops = [(0, t, op[0], 0, pos, op) for pos, ((t, op), v) in enumerate(out)
                 if w.threads[t] == v.threads[t] and key(v) == k and not call_executed(op[0], w, v)]
        if loops:
            check_stutter(w, k, loops)
    return out


# ---- invariants -----------------------------------------------------------
# Every step whose enabledness depends on another thread, with the object it waits on. The flag says whether
# the backend's own code may take that step inside an open publishing invocation.
WAIT_OBJECT = {
    'q_lock': ('the queue mutex, for the link', True),
    'pop': ('the queue mutex, for a dequeue (H2 judges the dequeue)', True),
    'ph_wake': ('the start phase (T8-43)', True),
    'wake': ('the queue condition variable: a publication by another invocation', False),
    'await': ('an event raised by another thread', False),
    'dereg_wait': ('the frontend forwarder', False),
    'reuse': ('the termination of a scripted thread', False),
    'poll_obs': ('none in the base (mutant only: the queue mutex)', True),
}


def invocation_wait(w, t):
    s = w.threads[t]
    if not s or not w.inv[t] or w.inv[t][-1][1]:
        return ''          # no open invocation, or the wait is that of a foreign call in progress (A-3)
    obj = WAIT_OBJECT.get(s[0][0])
    if obj is None or obj[1]:
        return ''
    if is_worker(t):
        return 'N8: a publishing invocation on a pool worker is waiting before its return (T10-13, T10-48)'
    return ('N8: a publishing invocation is waiting on something other than the queue mutex or the start phase '
            'before its return (T10-11)')


def state_violations(w):
    e = list(w.errors)
    asleep = [t for t in w.parked if t not in w.notified]
    if w.queue and w.owner == -1 and not w.owe and asleep:
        e.append('W1: queue nonempty, mutex free, no notify owed, a worker parked (T10-46)')
    for t in range(len(w.threads)):
        why = invocation_wait(w, t)
        if why and why not in e:
            e.append(why)
    if any(x[1] == w.owner for x in w.polling):
        e.append('L2: the queue mutex is held by a thread inside an open poll (T10-15)')
    now = latest(w, PHASE)
    if not w.powe and any(c != now for _, c in w.pwait):
        e.append('W3: phase changed, no notify owed, a submitter parked on the old value (T8-13/41/43)')
    if now == 'R' and w.W != len(w.slots):
        e.append('W2: published W differs from the number of constructed workers (T8-14, T8-41)')
    why = phase_selection(w)
    if why:
        e.append('W4: the stored phase is not the one selected by the executed fault and the constructed slots: %s '
                 '(T8-12, T8-13, T8-14, T8-17, T8-41)' % why)
    if (now == 'A') != any(r[2] == 0 for r in w.att):
        e.append('N4: the phase is ATTEMPTING without an elected owner that has not stored, or the converse (T8-11, T8-47)')
    if w.owner == -1 and any(0 < st[LK_] < st[K_] for st in w.ops):
        e.append('P1: a partly linked batch is visible with the queue mutex free (T10-09)')
    if set(w.destroyed) & set(w.boot):
        e.append('D1: destructor of retained, fully constructed pool state ran (T9-01)')
    if BAD and key(w) in BAD:
        e.append('L1: fair nonterminal cycle under A-1, A-3, A-4, A-5 (M-06)')
    return tuple(e)


def phase_selection(w):
    """T8-13/14/41 as a total function, judged in every state in which no attempt is in progress, so
    in particular in the state each phase store produces, whether or not anyone submits afterwards.

    The last elected attempt's executed fault (written at the policy call that threw) and the
    constructed slots select the phase: a block, core or slot-0 launcher failure selects IDLE with
    nothing constructed and W = 0; a launcher failure at slot k >= 1 selects READY with W = k and
    exactly the slots 0..k-1; no failure (a throwing detach is swallowed and is none) selects
    READY with W = T and exactly the slots 0..T-1.  Returns '' or what is wrong."""
    now = latest(w, PHASE)
    if now == 'A' or not w.att:
        return ''                              # an attempt in progress, or no attempt yet (initial or prestarted)
    fault = w.att[-1][4]
    if fault in ('block', 'core', 'launch.0'):
        want, n = 'I', 0
    elif fault.startswith('launch.'):
        want, n = 'R', int(fault.split('.')[1])
    else:
        want, n = 'R', C.target or C.workers
    if now != want:
        return 'phase %s stored where %s is selected (executed fault %r)' % (now, want, fault or 'none')
    if w.W != n or w.slots != tuple(range(n)):
        return 'W = %d and slots %r where exactly the %d-slot prefix is selected (executed fault %r)' % (
            w.W, w.slots, n, fault or 'none')
    made = tuple(x for x in w.pol if x.startswith('launch.'))
    calls = n + 1 if fault.startswith('launch.') else 0 if fault else n
    if made != tuple('launch.%d' % x for x in range(calls)):
        return 'launcher calls %r where exactly %d are made, slot by slot (T8-58; executed fault %r)' % (made, calls, fault or 'none')
    return ''


def tiles(intervals, lo, hi):
    at = lo
    for b, e in sorted(intervals):
        if b != at:
            return False
        at = e
    return at == hi


def terminal_violations(w):
    e = list(state_violations(w))
    for t, script in enumerate(w.threads):
        if script and not (is_worker(t) and script[0][0] == 'wake' and t in w.parked):
            e.append('R3: a thread is blocked forever or a wake was lost')
            break
    if w.queue:
        e.append('R3: a record is stranded in the queue')
    if w.attempting == -1:
        # Every owner finished: store, notify, compare-and-clear, and the observer error of a faulted attempt.
        if any(r[2] != (4 if r[4] else 3) for r in w.att):
            e.append('N3: an attempt ended without its store, notify, compare-and-clear and observer error (T8-13, T8-41)')
        if latest(w, MARK()) != -1:
            e.append('M1: the owner mark is left set with no attempt in progress (T8-13, T8-38, T8-41)')
    count = {}
    for o, channel, t in w.terminals:
        count[o] = count.get(o, 0) + 1
    for o in w.obligations:
        if count.get(o, 0) != 1:
            e.append('T0: a submission did not get exactly one terminal')
            break
    allowed = dict(C.expect)
    for o, channel, t in w.terminals:
        cfg = C.ops[o]
        n, seed = cfg.get('n', 0), cfg.get('seed', 0)
        bulk = is_bulk(o)
        done = [(b, x) for b, x, _, st in w.claims[o] if st == 2]
        cause = 'cause.%d' % o in w.facts
        if 'inner.%d' % o in w.facts and channel != 'error':
            e.append('CH: a re-entrant inner invocation did not end with its error (T8-47)')
        if o in allowed and channel not in allowed[o]:
            e.append('CH: terminal channel outside the scenario expectation')
        if (channel == 'error') != cause:
            e.append('CH: error terminal without a failure observed by this submission, or the converse (T10-36, T8-13)')
        if channel == 'error' and w.claims[o]:
            e.append('CH: error terminal after a claim')
        if not w.ops[o][OUT_]:
            e.append('CH: outward completion missing')
        elif w.ops[o][OUT_] != channel:
            e.append('CH: the channel delivered outward differs from the committed backend channel (T10-35, T10-51)')
        if channel == 'value' and bulk and not tiles(done, seed, n):
            e.append('CH: value terminal without every index executed exactly once (T10-41)')
        if channel == 'value' and bulk and 'claimed_n.%d' % o not in w.facts:
            e.append('CH: value terminal although the cursor did not reach n by a claim')
        if channel == 'value' and not bulk and dequeue_saw_stop(w, o):
            e.append('CH: value terminal although the dequeue poll saw stop')
        if channel == 'stopped' and bulk:
            won = [int(x.rsplit('.', 1)[1]) for x in w.facts if x.startswith('cancel_from.%d.' % o)]
            if len(won) != 1 or 'claimed_n.%d' % o in w.facts:
                e.append('CH: stopped terminal without exactly one winning cancel from b < n')
            elif not tiles(done, seed, won[0]):
                e.append('CH: stopped terminal whose executed intervals are not exactly [0, b) of the winning cancel (T10-23/42)')
        if channel == 'stopped' and not bulk and not dequeue_saw_stop(w, o):
            e.append('CH: stopped terminal although the dequeue poll saw no stop')
    return tuple(dict.fromkeys(e))


def is_blocked(k):
    w = state(k)
    return any(s and not enabled(w, t, s[0]) for t, s in enumerate(w.threads))


def is_aborted(w):
    return False


def metrics():
    return {'max_store_buffer': 0}


# ---- M-06: fair nonterminal cycles ----------------------------------------
# Thread status in one state, as the progress premises see it:
#   run    next step is enabled and is neither a mutex acquisition nor an optional wake (A-1, A-4)
#   acq    an outstanding queue-mutex acquisition: pop, q_lock, or the wake of a notified worker (A-5)
#   sleep  parked on the condition variable and not notified; a spurious wake is permitted, never owed
#   held   inside a foreign call that has not returned: an item, a terminal, a poll or a policy
#          call held by the scenario (A-3)
#   gate   a scenario gate outside every foreign call (choreography of a scripted thread or of a
#          worker before its first step); no premise says that a gate opens
#   wait   blocked on the phase or on the frontend's removal
#   done   no step left
def status(w, t):
    s = w.threads[t]
    if not s:
        return 'done'
    a = s[0][0]
    if a == 'wake':
        return 'acq' if t in w.notified else 'sleep'
    if a in ('pop', 'q_lock'):
        return 'acq'
    if a == 'await' and not enabled(w, t, s[0]):
        return 'held' if s[0][2:] == ('call',) else 'gate'
    if not enabled(w, t, s[0]):
        return 'wait'
    return 'run'


def judge(states, edges):
    """Judge one strongly connected set (at least one internal edge) against the fairness constraints.

    states: {id: view}, a view being dict(status=(per thread), owner=(holder of the queue mutex or -1),
            pending=bool); edges: [(src, thread, action, dst, ...)] inside the set.
    The signed premises are the constraints an infinite run inside the set must satisfy:

      A-1, A-4 (justice)  a thread that is 'run' in every state takes a step in the set;
      A-3 (justice)       no thread is 'held' (inside an unreturned foreign call) in every state;
      A-5 and T10-65      for a thread whose mutex acquisition is enabled in some state of the set
                          (it is 'acq' there and the mutex is free) but that never acquires in the set,
                          exclude the states where its acquisition is enabled. A-5 requires acquisition
                          once contention ends. Unending contention is outside T10-65's scope.

    An acquisition edge is one on which the owner of the mutex changes from nobody to the stepping
    thread.  Returns (verdict, thread, remove):
      'FAIR'                         every constraint holds on the set: the walk through all of it is
                                     a fair run, so the set is a fair nonterminal cycle;
      'excluded_by_scheduling', t    justice fails for t; it fails on every subset too, nothing to refine;
      'excluded_by_returns', t       the same for A-3;
      'after_all_work_completed'     no work is pending in the set, so the drain claim is not about it;
      'mutex_contention_never_ends', t, remove
      'excluded_by_admission', t, remove
                                     an enabled acquisition of t is never taken in the set. remove is
                                     every state in which a starved acquisition is enabled. The tag
                                     says whether another thread acquires in the set (T10-65 puts
                                     unending contention out of scope) or nobody does (A-5 as signed:
                                     contention for the acquisition has ended).
    The caller removes those states and judges what is left again (Emerson-Lei refinement)."""
    ids = sorted(states)
    nthreads = len(states[ids[0]]['status'])
    if not all(states[v]['pending'] for v in ids):
        # Nothing is left to drain: T10-65 says nothing about such a cycle (reported, not judged).
        return 'after_all_work_completed', -1, ()
    stepping = {e[1] for e in edges}
    acquiring = {e[1] for e in edges if states[e[0]]['owner'] == -1 and states[e[3]]['owner'] == e[1]}
    for t in range(nthreads):
        if t not in stepping:
            kinds = {states[v]['status'][t] for v in ids}
            if kinds == {'run'}:
                return 'excluded_by_scheduling', t, ()
            if kinds == {'held'}:
                return 'excluded_by_returns', t, ()
    starved = {}
    for t in range(nthreads):
        if t not in acquiring:
            enabled_at = [v for v in ids if states[v]['status'][t] == 'acq' and states[v]['owner'] == -1]
            if enabled_at:
                starved[t] = enabled_at
    if starved:
        remove = tuple(sorted({v for vs in starved.values() for v in vs}))
        tag = 'mutex_contention_never_ends' if acquiring else 'excluded_by_admission'
        return tag, min(starved), remove
    return 'FAIR', -1, ()


def strongly_connected(nodes, edges):
    """The strongly connected sets with at least one internal edge of the graph (nodes, edges)."""
    local = {v: i for i, v in enumerate(sorted(nodes))}
    out = [[] for _ in local]
    for e in edges:
        out[local[e[0]]].append(local[e[3]])
    comp = components(len(local), lambda i: out[i])
    sets = {}
    for e in edges:
        if comp[local[e[0]]] == comp[local[e[3]]]:
            sets.setdefault(comp[local[e[0]]], ([], []))[1].append(e)
    for v in local:
        if comp[local[v]] in sets:
            sets[comp[local[v]]][0].append(v)
    return [(sorted(vs), inner) for _, (vs, inner) in sorted(sets.items(), key=lambda kv: min(kv[1][0]))]


def fair_sets(nodes, edges, view, report=None):
    """Emerson-Lei fair-cycle search on a graph without foreign-call edges.

    Every strongly connected set is judged; a set that fails the acquisition constraint (A-5 with
    T10-65's scope) loses the states in which a starved acquisition is enabled, and the strongly
    connected sets of the remainder are judged again, until nothing changes. Returns the surviving
    fair sets [(states, edges)]; report
    is called with (verdict, thread, states, edges) for every set judged."""
    fair = []
    work = strongly_connected(nodes, edges)[::-1]
    while work:
        vs, inner = work.pop()
        verdict, t, remove = judge({v: view(v) for v in vs}, inner)
        if report:
            report(verdict, t, vs, inner)
        if verdict == 'FAIR':
            fair.append((vs, inner))
        elif remove:
            gone = set(remove)
            keep = [v for v in vs if v not in gone]
            work.extend(strongly_connected(keep, [e for e in inner if e[0] not in gone and e[3] not in gone])[::-1])
    return fair


def components(n, succ):
    """Strongly connected components (iterative Tarjan).  succ(v) -> list of successors."""
    low = [0] * n
    num = [-1] * n
    on = [False] * n
    comp = [-1] * n
    stack = []
    counter = 0
    ncomp = 0
    for root in range(n):
        if num[root] != -1:
            continue
        work = [(root, 0)]
        while work:
            v, pi = work[-1]
            out = succ(v)
            if pi == 0:
                num[v] = low[v] = counter
                counter += 1
                stack.append(v)
                on[v] = True
            if pi < len(out):
                work[-1] = (v, pi + 1)
                u = out[pi]
                if num[u] == -1:
                    work.append((u, 0))
                elif on[u]:
                    low[v] = min(low[v], num[u])
            else:
                work.pop()
                if work:
                    low[work[-1][0]] = min(low[work[-1][0]], low[v])
                if low[v] == num[v]:
                    while True:
                        u = stack.pop()
                        on[u] = False
                        comp[u] = ncomp
                        if u == v:
                            break
                    ncomp += 1
    return comp


def covering_walk(vs, inner):
    """A closed walk inside one strongly connected set that visits every state and takes an edge
    of every (thread, action) pair that occurs in the set, so that nothing the classification
    depends on (who steps, who acquires, which actions move, every state's status) is left out.

    vs: the states; inner: the edges (src, thread, action, dst, position) inside the set.
    Returns the list of edges, starting and ending at min(vs).
    """
    out = {}
    for e in inner:
        out.setdefault(e[0], []).append(e)

    def path(src, accept):
        seen = {src: None}
        todo = [src]
        for x in todo:
            for e in out.get(x, ()):
                if accept(e):
                    walk = [e]
                    while seen[x] is not None:
                        walk.append(seen[x])
                        x = seen[x][0]
                    return walk[::-1]
                if e[3] not in seen:
                    seen[e[3]] = e
                    todo.append(e[3])
        raise AssertionError('no path inside a strongly connected set')

    start = min(vs)
    walk = []
    at = start
    visited = {start}
    pairs = set()
    while True:
        missing_pairs = {(e[1], e[2]) for e in inner} - pairs
        missing_states = set(vs) - visited
        if missing_pairs:
            leg = path(at, lambda e: (e[1], e[2]) in missing_pairs)
        elif missing_states:
            leg = path(at, lambda e: e[3] in missing_states)
        else:
            break
        walk += leg
        at = leg[-1][3]
        visited.update(e[3] for e in leg)
        pairs.update((e[1], e[2]) for e in leg)
    if at != start or not walk:
        walk += path(at, lambda e: e[3] == start)
    assert walk[0][0] == start and walk[-1][3] == start
    assert all(walk[i][3] == walk[i + 1][0] for i in range(len(walk) - 1))
    return walk


def judged_walk(vs, inner, view):
    """Build the closed walk that covers a judged set and judge the walk again, alone, from the
    states it visits and the edges it takes: who steps, who acquires, where an acquisition is
    enabled.  The walk must get the verdict of its set."""
    verdict, who, _ = judge({v: view(v) for v in vs}, inner)
    walk = covering_walk(vs, inner)
    again = judge({e[0]: view(e[0]) for e in walk}, walk)
    assert again[:2] == (verdict, who), ('the closed walk is judged differently from its set', again, verdict)
    return verdict, who, walk


def save_walk(prefix, walk):
    """Serialize a prefix and a closed walk, both given as (thread, action, position) rows.  A saved
    step is (thread, the action with all its arguments, the alternative among the outcomes of that
    action in that state, the position among all moves of that state): the stable arguments and the
    position name the same move, and either is enough to find it."""
    w = initial()
    rows = []
    for t, op, pos in prefix + walk:
        ms = moves(w)
        same = [i for i, (meta, _) in enumerate(ms) if meta == (t, op)]
        rows.append((t, op, same.index(pos), pos))
        w = ms[pos][1]
    return repr((tuple(rows[:len(prefix)]), tuple(rows[len(prefix):])))


def replay_saved(text):
    """Deserialize a saved witness and re-execute it from the initial state.  Every step is found
    by its stable arguments (thread, action, alternative) and must be the move at the saved
    position; the walk must be nonempty and must close on the state the prefix reaches."""
    prefix, walk = ast.literal_eval(text)
    w = initial()
    at = None
    for n, (t, op, alt, pos) in enumerate(prefix + walk):
        if n == len(prefix):
            at = key(w)
        ms = moves(w)
        same = [i for i, (meta, _) in enumerate(ms) if meta == (t, op)]
        assert type(alt) is int and type(pos) is int and 0 <= alt < len(same) and same[alt] == pos, (
            'replay diverged', n, t, op, alt, pos)
        w = ms[pos][1]
    assert walk and key(w) == at, 'the saved walk does not close'
    return True


# The start steps that have a branch which makes no call out of the backend (the resource is retained).
RETAINED_CALLS = ('sample_T', 'alloc_block', 'make_core')


def call_executed(action, before, after):
    """Whether the edge before -> after, labelled action, executed a call out of the backend (T10-65).
    RETAINED_CALLS append to the attempt's call record at entry, including entry into a split call.
    Neither a retained hit nor resumption of an already entered call appends to it."""
    if action not in FOREIGN:
        return False
    if action in RETAINED_CALLS:
        return after.pol != before.pol
    return True


def path_to(target):
    """Recover a prefix for an exact stutter found by the main search, without engine internals."""
    root = key(initial())
    parents = {root: None}
    queue = [root]
    for k in queue:
        if k == target:
            path = []
            while parents[k] is not None:
                k, step = parents[k]
                path.append(step)
            return path[::-1]
        for pos, (meta, v) in enumerate(moves(state(k))):
            if state_violations(v):
                continue
            nxt = key(v)
            if nxt not in parents:
                parents[nxt] = (k, (*meta, pos))
                queue.append(nxt)
                if len(queue) > 400000:
                    raise AssertionError('witness recovery bound exceeded')
    raise AssertionError('unreachable stutter')


def check_stutter(w, k, loops):
    """A replayable L1 counterexample suffices. Absence of a stutter is *not* a drain proof.
    The full journal gate rejects every cyclic pass outside the whole-graph analysis."""
    global BAD
    view = dict(status=tuple(status(w, t) for t in range(len(w.threads))), owner=w.owner, pending=pending(w))
    if k in BAD or judge({0: view}, loops)[0] != 'FAIR':
        return
    tag, _, walk = judged_walk([0], loops, lambda _: view)
    assert tag == 'FAIR'
    prefix = path_to(k)
    steps = [(e[1], e[5], e[4]) for e in walk]
    saved = save_walk(prefix, steps)
    assert replay_saved(saved)
    text = lambda rows: ' '.join('t%d:%s' % (t, op[0]) for t, op, _ in rows)
    FAIR_TAGS.add('fair.cycle.FAIR')
    FAIR_TAGS.add('fair.witness.FAIR: replayed; prefix=[%s]; closed walk=[%s]; replay=%s' % (
        text(prefix), text(steps), saved))
    BAD = BAD.union((k,))


def fair_analysis():
    """Find every recurrent suffix inside T10-65's bounds and classify it; return (bad keys, tags).

    The whole reachable graph is built, so every prefix is kept.  A suffix that repeats a
    foreign call (FOREIGN) makes infinitely many foreign calls and is outside the drain claim
    (T10-65: finitely many submissions and foreign calls), so the recurrent sets are the strongly
    connected components of the graph without the foreign-call edges."""
    w0 = initial()
    index = {key(w0): 0}
    keys = [key(w0)]
    parent = [None]
    edges = []
    i = 0
    while i < len(keys):
        w = state(keys[i])
        out = []
        if not w.errors:
            for pos, (meta, v) in enumerate(moves(w)):
                kv = key(v)
                j = index.get(kv)
                if j is None:
                    j = len(keys)
                    index[kv] = j
                    keys.append(kv)
                    parent.append((i, meta[0], meta[1][0], pos, meta[1]))
                out.append((i, meta[0], meta[1][0], j, pos, meta[1]))
        edges.append(out)
        i += 1
        if len(keys) > 400000:
            raise AssertionError('fair analysis bound exceeded')
    n = len(keys)
    whole = components(n, lambda v: [e[3] for e in edges[v]])
    foreign = lambda e: call_executed(e[2], state(keys[e[0]]), state(keys[e[3]]))
    comp = components(n, lambda v: [e[3] for e in edges[v] if not foreign(e)])
    nthreads = len(keys[0][0])
    cache = {}

    def view(v):
        if v not in cache:
            w = state(keys[v])
            cache[v] = dict(status=tuple(status(w, t) for t in range(nthreads)), owner=w.owner, pending=pending(w))
        return cache[v]

    bad = set()
    tags = set()
    shown = {}
    if any(foreign(e) and whole[v] == whole[e[3]] for v in range(n) for e in edges[v]):
        # Reported, not judged: such a cycle makes infinitely many foreign calls.
        tags.add('fair.scope.cycle_with_recurring_foreign_call_outside_T10-65')

    def report(verdict, t, vs, inner):
        tags.add('fair.cycle.' + verdict)
        if verdict == 'mutex_contention_never_ends':
            # Which steps make up the contention loops that were set aside (reported, not judged).
            tags.add('fair.contention.loop.' + '-'.join(sorted({e[2] for e in inner})))
        if verdict in ('FAIR', 'mutex_contention_never_ends', 'excluded_by_admission'):
            # the witness of a tag is its smallest set (ties: the earliest reached)
            if verdict not in shown or len(vs) < len(shown[verdict][0]):
                shown[verdict] = (vs, inner)

    recurrent = [e for v in range(n) for e in edges[v] if comp[e[3]] == comp[v] and not foreign(e)]
    for vs, inner in fair_sets(range(n), recurrent, view, report):
        # A surviving fair set: every state of it lies on a fair nonterminal cycle.
        bad.update(keys[v] for v in vs)
    for tag in sorted(shown):
        vs, inner = shown[tag]
        if True:
            tag, who, walk = judged_walk(vs, inner, view)
            prefix = []
            v = walk[0][0]
            while parent[v] is not None:
                prefix.append((parent[v][1], parent[v][4], parent[v][3]))
                v = parent[v][0]
            prefix = prefix[::-1]
            steps = [(e[1], e[5], e[4]) for e in walk]
            # The witness is saved with its choices and the saved text itself is replayed.
            saved = save_walk(prefix, steps)
            assert replay_saved(saved)
            text = lambda rows: ' '.join('t%d:%s' % (t, op[0]) for t, op, _ in rows)
            note = ''
            if tag in ('mutex_contention_never_ends', 'excluded_by_admission'):
                head = state(keys[walk[0][0]]).threads[who][0]
                competitors = sorted({e[1] for e in walk if view(e[0])['owner'] == -1 and view(e[3])['owner'] == e[1]})
                free = sum(1 for e in walk if view(e[0])['owner'] == -1 and view(e[0])['status'][who] == 'acq')
                assert free and who not in {e[1] for e in walk}
                assert bool(competitors) == (tag == 'mutex_contention_never_ends')
                note = '; starved=t%d at %s, enabled in %d of the %d states of the walk and never taken; competing acquirers=%s' % (
                    who, head[0], free, len(walk), ','.join('t%d' % t for t in competitors) or 'none')
            tags.add('fair.witness.%s: replayed; prefix=[%s]; closed walk=[%s]%s; replay=%s' % (
                tag, text(prefix), text(steps), note, saved))
    return frozenset(bad), tags


FAIR_TAGS = set()


def coverage():
    COV.update(FAIR_TAGS)
    if C.assert_coverage:
        missing = set(C.required_coverage) - COV
        assert not missing, (C.name, sorted(missing))
        earned = set(C.forbidden_coverage) & COV
        assert not earned, (C.name, 'negative witness earned', sorted(earned))
    return sorted(COV)


def step_table():
    return [('protocol', a, s.lines, 'atomic / mutex / plain / library / script', s.desc) for a, s in STEPS.items()]


def describe_initial(w):
    return 'threads=%r' % (w.threads,)


def describe(meta, w):
    t, op = meta
    lines = ('model-only: V18 polls before issuing the queue notify' if op[0] == 'pre_notify_poll'
             else STEPS[op[0]].lines)
    ops = ' '.join('%d:b%dr%dk%dm%dl%dcl%d' % (i, x[B_], x[R_], x[K_], x[MK_], x[LK_], w.cl[i]) for i, x in enumerate(w.ops))
    atom = ' '.join('%s' % (latest(w, i),) for i in range(len(w.hist) - 1))
    return ('t%d %-40s [%s] atoms=%s queue=%s owner=%s parked=%s notified=%s owe=%s pwait=%s pnote=%s mark=%s att=%s W=%s '
            'ops=%s cred=%s claims=%s term=%s' % (
                t, op, lines.split(' :: ')[0], atom, w.queue, w.owner, w.parked, w.notified, w.owe,
                w.pwait, w.pnote, latest(w, MARK()), w.att, w.W, ops, w.cred, w.claims, w.terminals))


def configure(cfg):
    global C, mem, BAD
    C = cfg
    COV.clear()
    FAIR_TAGS.clear()
    BAD = frozenset()
    mem = Memory(cfg, error)
    if cfg.fair:
        bad, tags = fair_analysis()
        COV.clear()
        FAIR_TAGS.update(tags)
        BAD = bad
