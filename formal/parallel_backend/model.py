"""Queue/join protocol of the default parallel scheduler backend (signed T8, T10).

Explicit-state model from the signed I1-M round-2 archive.  Threads run scripts
of small steps; every step is one shared access or one indivisible library
operation.  Start (T8) uses a release/acquire phase with registered waiters and
an explicit notification; the queue is a mutex and a condition variable; an
operation block carries an atomic cursor, an atomic credit count and a plain
stopped mark.

Oracle state is kept apart from the implementation state it judges: record
credits (cred, fin), claimed intervals (claims), the cleanup order (cl), facts
(what a poll saw, which cursor transition won, which fault a submission
observed) and history witnesses (wit).  They are written through helpers on the
common path only; self_tests.py rejects a helper call under a mutant or control
branch.
"""
import copy
from types import SimpleNamespace
from engine.memory import Memory, put, change, synchronization

C = None
mem = None
COV = set()
BAD = frozenset()
ACQUIRE = ('pop', 'wake', 'q_lock')        # steps that take the queue mutex
WAITLOOP = ('wake', 'pred', 'wait')        # the empty-queue loop of a worker

# action -> (planned fragment(s) "function | tokens" in <src>/default_pool.cpp, description).
# " || " joins the fragments of one step. PLANNED retains later-slice anchors;
# only the source step set below is resolved against the I1a translation unit.
PLANNED = {
    'submit': ('__engine::__submit | const std::size_t __workers = __admit();', 'T8-10/11/43: a publishing invocation begins'),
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
    'size': ('__engine::__prepare | const std::size_t __chunk = 1; || __engine::__prepare | const std::size_t __k = __quota < __workers ? __quota : __workers;', 'T10-02/03/07: checked sizing'),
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
    'act': ('__core::__run | __rec->__hdr_->__activate();', 'J-T10-6: a record activation begins'),
    'poll': ('__header::__poll | const auto __tok = __r_->template try_query<std::inplace_stop_token>(std::get_stop_token); || __header::__poll | return __tok && __tok->stop_requested();', 'T10-15: one fresh poll'),
    'rdcur': ('__header::__run_bulk | std::size_t __b = __cursor_.load(std::memory_order_acquire);', 'T10-18 (3): read the cursor'),
    'claim': ('__header::__run_bulk | __cursor_.compare_exchange_strong(__b, __e, std::memory_order_acq_rel, std::memory_order_acquire)', 'T10-18 (4): the claim'),
    'exec': ('__header::__run_bulk | __items_->execute(__b, __e);', 'T10-18 (4): execute outside every lock'),
    'exec_ret': ('model-only: execute returns', 'A-3: the item returns'),
    'cancel': ('__header::__cancel | std::size_t __b = __cursor_.load(std::memory_order_acquire);', 'T10-21: read for the cancel'),
    'cancel_cas': ('__header::__cancel | __cursor_.compare_exchange_strong(__b, __n_, std::memory_order_acq_rel, std::memory_order_acquire)', 'T10-21: the cancel; a failure is the re-read'),
    'mark': ('__header::__set_stopped | __stopped_ = true;', 'J-T10-2: mark written before the own decrement'),
    'retire': ('__header::__retire | return __credits_.fetch_sub(1, std::memory_order_acq_rel) == 1;', 'T10-29: the only finality test'),
    'recount': ('model-only: mutant second load of the credit count', 'mutant only'),
    'cl_read': ('__header::__finish | const bool __stopped = __stopped_; || __header::__finish | __proxy* const __r = __r_; || __header::__finish | const bool __spilled = __spilled_; || __header::__finish | void* const __base = __base_; || __header::__finish | const std::size_t __k = __k_;', 'T10-31 (1)(2): copy channel, r, spill flag, base, record count'),
    'cl_destroy': ('__header::__finish | std::destroy_n(__rec, __k); || __header::__finish | std::destroy_at(this);', 'T10-31 (3): end of the record and header lifetimes'),
    'cl_free': ('__header::__finish | ::operator delete(__base, std::align_val_t{alignof(__op_block)});', 'T10-31 (4): free the spill'),
    'terminal': ('__header::__finish | __stopped ? __r->set_stopped() : __r->set_value(); || __engine::__submit | __r.set_error(std::current_exception());', 'T10-31 (5), T10-36: the backend terminal (worker) or the caller-side error'),
    'rec_read': ('model-only: mutant read of the record after the terminal', 'mutant only'),
    'stop': ('model-only: request_stop on the source behind the proxy', 'script: a stop request'),
    'fwd_begin': ('model-only: the frontend forwarder starts (locked adapter)', 'script: translated request'),
    'fwd_end': ('model-only: the frontend forwarder returns', 'script: translated request'),
    'dereg': ('model-only: the frontend proxy terminal commits the removal of its registration', 'T10-35/51: no new callback afterwards'),
    'dereg_wait': ('model-only: the removal waits for a running forwarder', 'T10-35/51: the locked adapter wait'),
    'outward': ('model-only: the frontend completes outward; the receiver may destroy itself', 'T10-51: after the removal'),
    'signal': ('model-only: scenario choreography', 'script'),
    'await': ('model-only: scenario choreography or a held callback', 'script'),
}
# The landing set changes source qualification only, not the model catalogue,
# the step identities or the transitions. Add these five references in I1b.
I1B_SOURCE_STEPS = frozenset(('rdcur', 'claim', 'exec', 'cancel', 'cancel_cas'))
I1A_SOURCE_STEPS = frozenset(a for a, (ref, _) in PLANNED.items() if ' | ' in ref) - I1B_SOURCE_STEPS
STEPS = {
    a: SimpleNamespace(lines=ref if a not in I1B_SOURCE_STEPS else 'deferred to I1b: ' + a, desc=desc)
    for a, (ref, desc) in PLANNED.items()
}

FIELDS = ('threads errors mark boot attempts attempting wpriv W slots joinable entered owner mutex_pub queue '
          'parked notified owe spur pwait pnote powe ops pubacc claims cred fin cl subm polling curobs terminals '
          'inside facts wit signals spawn fwd fsync dereg destroyed vc views hist accesses obligations').split()
# Oracle state; see the module docstring and self_tests.py.
PROTECTED = {'obligations', 'facts', 'wit', 'claims', 'cred', 'fin', 'cl'}
ORACLE_HELPERS = ('fact', 'witness', 'claim_put', 'cred_put', 'fin_put', 'cl_step')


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


def fin_put(w, o, t):
    change(w, 'fin', o, t)


def cl_step(w, o, need, then, what):
    """T10-31: copy (1), destroy (2), optional free (3), terminal (4), in that order, once each."""
    if w.cl[o] != need:
        error(w, 'T6: cleanup order violated, %s at stage %d (T10-31)' % (what, w.cl[o]))
    change(w, 'cl', o, then)


def signal(w, name):
    if name not in w.signals:
        w.signals = tuple(sorted(w.signals + (name,)))


def block_right(w, t, o):
    """The holder table: the publishing access, a live record credit, or the final activation."""
    return t in w.cred[o] or w.fin[o] == t or (w.subm[o] == t and o in w.pubacc)


def touch_block(w, t, o, write=False):
    if w.ops[o][B_] != 1:
        error(w, 'R1: operation block accessed outside its lifetime')
    if not block_right(w, t, o):
        error(w, 'H1: block accessed with no record credit, publishing access or final right (T10-09/11/29/30)')
    mem.access(w, t, 'block.%d' % o, write)


def touch_r(w, t, o, end=False):
    """An access to r (and s); end=True is terminal entry, after which the receiver may destroy both."""
    if not w.ops[o][R_]:
        error(w, 'R2: r or s accessed after terminal entry')
    if not (block_right(w, t, o) or (w.subm[o] == t and w.ops[o][LK_] == 0)):
        error(w, 'H1: r accessed with no record credit, publishing access or final right (T10-29/30/33)')
    mem.access(w, t, 'r.%d' % o, end)


def boot(w, t, name, write=False):
    mem.access(w, t, 'boot.' + name, write)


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
            if table is C.reenter:
                first = ('submit', arg)
            elif arg == 'term.other':
                # T8-56 control: the terminal of the submission made by the other thread, whoever won.
                first = ('await', 'term.%d' % (1 - op[1]))
            else:
                first = ('await', arg)
            prepend(w, t, first, op)
            return True
    return False


# ---- initial state --------------------------------------------------------
def initial():
    w = World()
    n = nscript() + C.workers
    nops = len(C.ops)
    nobj = 1 + 3 * nops
    z = (0,) * n
    pub = (z, (0,) * nobj)
    w.errors = ()
    w.mark = -1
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
    w.fin = (-1,) * nops
    w.cl = (0,) * nops
    w.subm = (-1,) * nops
    w.polling = ()
    w.curobs = (-1,) * n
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
    w.hist = (((phase, z, pub),),) + tuple(((0, z, pub),) for _ in range(nobj - 1))
    return w


# ---- enabledness ----------------------------------------------------------
def spur_ok(w):
    if C.spurious < 0:
        return pending(w)
    return w.spur < C.spurious


def enabled(w, t, op):
    a = op[0]
    if a == 'await':
        return op[1] in w.signals
    if a in ('pop', 'q_lock'):
        return w.owner == -1
    if a == 'wake':
        return t in w.parked and w.owner == -1 and (t in w.notified or spur_ok(w))
    if a == 'ph_wake':
        return t in w.pnote
    if a == 'dereg_wait':
        return op[1] not in w.fwd
    return True


def choices(w, t, op):
    a = op[0]
    if a == 'ph_load':
        return mem.load_choices(w, t, PHASE)
    if a == 'poll' and C.ops[op[1]].get('token', 'none') != 'none':
        return mem.load_choices(w, t, o_stop(op[1]))
    if a in ('rdcur', 'cancel'):
        return mem.load_choices(w, t, o_cursor(op[1]))
    if a == 'elect' and C.weak and op[2] == 'weak' and latest(w, PHASE) == 'I':
        return (0, 1)
    if a == 'claim' and (C.mut == 'weak_cursor_cas' or C.control == 'fair_spin_idle_sleeper') and latest(w, o_cursor(op[1])) == op[3]:
        return (0, 1)
    return (0,)


# The cursor has a coherent modification order and no cross-object ordering duty (T10 edge E-4):
# its loads and exchanges neither acquire nor release, so no proof below can lean on it.
def cursor_load(w, t, o, alt):
    v = mem.load(w, t, o_cursor(o), alt, 'relaxed')
    change(w, 'curobs', t, v)
    return v


def cursor_store(w, t, o, v):
    mem.publish(w, t, o_cursor(o), v, 'relaxed', rmw=True)
    change(w, 'curobs', t, v)


def cursor_expected(w, t, o, b):
    """T10-21/50: an exchange is attempted with the value the thread last observed."""
    if w.curobs[t] != b:
        error(w, 'C5: exchange attempted with a value older than the last observation (T10-21, T10-50)')


# ---- start (T8) -----------------------------------------------------------
def dispatch(w, t, o, seen):
    """T8-10/11/43: act on an observed phase."""
    if seen == 'R':
        target = C.target or C.workers
        if C.mut == 'launch_retry_after_success' and w.W and w.W < target:
            prepend(w, t, ('launch', o, w.W))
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
    return (('mark_set', o), ('sample_T', o), ('alloc_block', o), ('make_core', o), ('launch', o, 0))


def end_attempt(w, o, ready):
    """T8-13 (no worker) or T8-14/T8-41 (some workers): store, wake, compare-and-clear."""
    if not ready:
        steps = (('pub_idle', o), ('ph_notify', o), ('mark_clear', o))
        if C.mut == 'no_notify_after_idle':
            steps = (('pub_idle', o), ('mark_clear', o))
        return steps
    steps = (('w_write', o), ('pub_ready', o), ('ph_notify', o), ('mark_clear', o))
    if C.mut == 'ready_before_count':
        steps = (('pub_ready', o), ('w_write', o), ('ph_notify', o), ('mark_clear', o))
    if C.mut == 'no_notify_after_ready':
        steps = (('w_write', o), ('pub_ready', o), ('mark_clear', o))
    return steps


def finish_attempt(w, t, o, why):
    """A failed attempt: publish its result, then the observer's caller-side error."""
    steps = end_attempt(w, o, bool(w.wpriv))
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
        prepend(w, t, ('ph_load', o))
    elif a == 'ph_load':
        o = op[1]
        seen = mem.load(w, t, PHASE, alt)
        COV.add('phase.seen.' + seen)
        dispatch(w, t, o, seen)
    elif a == 'elect':
        o, kind, loaded_at = op[1], op[2], op[3]
        now = latest(w, PHASE)
        if now == 'I' and alt == 0:
            # election_without_acquire keeps the release half and drops only the acquire.
            order = 'release' if C.mut == 'election_without_acquire' else 'acq_rel'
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
                if 'weakfail.%d' % t in w.wit:
                    COV.add('elect.strong_retry_after_spurious_across_released_idle')
            prepend(w, t, *attempt_plan(o))
        elif now == 'I':
            # Spurious failure of a weak exchange: the failure order is acquire, expected stays IDLE.
            mem.load(w, t, PHASE, last(w, PHASE))
            COV.add('elect.spurious')
            witness(w, 'weakfail.%d' % t)
            if C.mut == 'election_failure_parks':
                prepend(w, t, ('ph_wait', o, 'I'))
            elif C.mut == 'weak_election_stutter':
                prepend(w, t, ('elect', o, 'weak', loaded_at))
            else:
                prepend(w, t, ('elect', o, 'strong', loaded_at))
        else:
            mem.load(w, t, PHASE, last(w, PHASE))
            COV.add('elect.failed.' + now)
            if C.mut == 'election_failure_parks':
                prepend(w, t, ('ph_wait', o, now))
            else:
                dispatch(w, t, o, now)
    elif a == 'own_load':
        # A relaxed load of the owner identity.  Reading the latest value is exact for the only
        # question asked ("is it me?"): a thread always sees its own last store, and nobody
        # else ever stores this thread's identity (README, memory assumptions).
        o = op[1]
        mine = w.mark == t
        if C.mut == 'reentry_by_any_mark':
            mine = w.mark != -1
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
        mem.load(w, t, PHASE, last(w, PHASE))
        if now == comparand:
            if 'pwait.%d' % t in w.signals:
                COV.add('phase.wait.spanned_retry')
            w.pwait = tuple(sorted(w.pwait + ((t, comparand),)))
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
            else:
                prepend(w, t, ('ph_load', o))
    elif a == 'ph_wake':
        o, comparand = op[1], op[2]
        w.pnote = tuple(x for x in w.pnote if x != t)
        COV.add('phase.woken')
        prepend(w, t, ('ph_wait', o, comparand))
    elif a == 'mark_set':
        if w.mark != -1:
            COV.add('mark.installed_before_previous_clear')
            witness(w, 'handoff.installed.%d.over.%d' % (t, w.mark))
        w.mark = t
    elif a == 'sample_T':
        if 'T' in w.boot:
            boot(w, t, 'T')
        else:
            boot(w, t, 'T', True)
            retain(w, 'T')
    elif a == 'alloc_block':
        o = op[1]
        if 'block' in w.boot:
            boot(w, t, 'block')
            COV.add('retained.block.reused')
            return True
        if hook(w, t, C.reenter, 'block', op) or hook(w, t, C.attempt_wait, 'block', op):
            return True
        no_mutex(w, t, 'allocation')
        if fault(w, 'block'):
            fact(w, 'cause.%d' % o)
            drop_rest(w, t, o, ('make_core', 'launch'))
            finish_attempt(w, t, o, 'block')
            return True
        boot(w, t, 'block', True)
        retain(w, 'block')
    elif a == 'make_core':
        o = op[1]
        if 'core' in w.boot:
            boot(w, t, 'core')
            COV.add('retained.core.reused')
            return True
        if fault(w, 'core'):
            # A throwing construction unwinds its own subobjects (J-T8-2); nothing is retained.
            fact(w, 'cause.%d' % o)
            COV.add('core.unwound')
            if C.control == 'destroy_retained_on_failure':
                w.destroyed += ('block',)
            drop_rest(w, t, o, ('launch',))
            finish_attempt(w, t, o, 'core')
            return True
        boot(w, t, 'core', True)
        retain(w, 'core')
    elif a == 'launch':
        o, i = op[1], op[2]
        if hook(w, t, C.attempt_wait, 'launch.%d' % i, op) or hook(w, t, C.reenter, 'launch.%d' % i, op):
            return True
        if w.W:
            error(w, 'S2: launcher called after READY was published')
        if 'slot.%d' % i in w.boot:
            error(w, 'D2: a thread object constructed over a retained one')
        boot(w, t, 'slot.%d' % i, True)
        if fault(w, 'launch.%d' % i):
            fact(w, 'cause.%d' % o)
            COV.add('launch.fail.%d' % i)
            if C.control == 'destroy_slots_on_partial_failure' and w.slots:
                w.destroyed += tuple('slot.%d' % x for x in w.slots)
            finish_attempt(w, t, o, 'launch')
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
        prepend(w, t, ('detach', o, i), *nxt)
    elif a == 'detach':
        o, i = op[1], op[2]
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
    elif a == 'w_write':
        boot(w, t, 'W', True)
        w.W = w.wpriv
        if C.mut == 'partial_publishes_target':
            w.W = C.target or C.workers
        retain(w, 'W')
    elif a == 'pub_ready':
        if w.attempting != t:
            error(w, 'S4: phase stored by a thread that does not own the attempt')
        w.attempting = -1
        mem.publish(w, t, PHASE, 'R', 'release')
        w.powe = tuple(sorted(set(w.powe) | {t}))
        COV.add('ready.W%d' % w.wpriv)
    elif a == 'pub_idle':
        if w.attempting != t:
            error(w, 'S4: phase stored by a thread that does not own the attempt')
        w.attempting = -1
        mem.publish(w, t, PHASE, 'I', 'release')
        w.powe = tuple(sorted(set(w.powe) | {t}))
        COV.add('idle.after_failure')
        COV.add('idle.with_waiters%d' % len(w.pwait))
        if C.control == 'destroy_identity_on_failure':
            w.destroyed += ('identity',)
    elif a == 'ph_notify':
        COV.add('phase.notify.waiters%d' % len(w.pwait))
        w.pnote = tuple(sorted(set(w.pnote) | {x[0] for x in w.pwait}))
        w.pwait = ()
        w.powe = ()                    # notify_all leaves no registered waiter behind
    elif a == 'mark_clear':
        # The wake, if any, was the previous step; from here on no notify is owed.
        w.powe = tuple(x for x in w.powe if x != t)
        mine = w.mark == t
        if C.mut == 'unconditional_mark_clear':
            mine = True
        if mine:
            w.mark = -1
        else:
            COV.add('mark.clear_noop')
            if 'handoff.installed.%d.over.%d' % (w.mark, t) in w.wit:
                witness(w, 'handoff.kept.%d' % w.mark)
    elif a == 'inner_error':
        o = op[1]
        fact(w, 'cause.%d' % o)
        COV.add('reentry.inner_error')
        if 'handoff.kept.%d' % t in w.wit:
            COV.add('handoff.B_installs_A_clears_B_reenters')
        if C.mut == 'inner_error_resets_phase':
            w.attempting = -1
            mem.publish(w, t, PHASE, 'I', 'release')
            w.pnote = tuple(sorted(set(w.pnote) | {x[0] for x in w.pwait}))
            w.pwait = ()
            w.mark = -1
        prepend(w, t, ('terminal', o, 'error', 'pub', 'reentry'))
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
    if any(s and s[0][0] in ('rdcur', 'claim') and s[0][1] == o for s in w.threads):
        witness(w, 'stopat.between_poll_and_exchange.%d' % o)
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
        boot(w, t, 'W')
        boot(w, t, 'core')
        if cfg.get('overflow'):
            fact(w, 'cause.%d' % o)
            COV.add('size.overflow')
            prepend(w, t, ('terminal', o, 'error', 'pub', 'size'))
            return True
        n = cfg.get('n', 0)
        if cfg['kind'] == 'ordinary' or n == 0:
            c, k, bound = 0, 1, 1
        else:
            c = chunk(o, max(1, w.W))
            rest = n - cfg.get('seed', 0)
            k = min(rest // c + (rest % c != 0), w.W)
            bound = min(rest, w.W)
            if C.mut == 'ceil_div_overflow':
                # q = (n + c - 1) / c on the virtual's n, in size_t arithmetic (wraps at SIZE_MAX + 1).
                top = n + c - 1
                if C.size_max:
                    top %= C.size_max + 1
                k = min(top // c, w.W)
        if not 1 <= k <= bound:
            error(w, 'P3: record count outside 1 <= k <= min(n, W) (T10-02)')
        opset(w, o, C_, c)
        opset(w, o, K_, k)
        change(w, 'cred', o, (UNLINKED,) * k)
        spill = cfg.get('span', 'fit') != 'fit'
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
        elif spill:
            prepend(w, t, *pre, ('spill', o), ('init', o), *tail)
        else:
            prepend(w, t, *pre, ('init', o), *tail)
    elif a == 'spill':
        o = op[1]
        no_mutex(w, t, 'spill allocation')
        if C.ops[o].get('span') == 'fail':
            fact(w, 'cause.%d' % o)
            COV.add('spill.failed')
            if w.owner == t:
                unlock(w, t)
            drop_rest(w, t, o, ('init', 'q_lock', 'link', 'q_unlock', 'notify', 'ret'))
            prepend(w, t, ('terminal', o, 'error', 'pub', 'spill'))
            return True
        opset(w, o, SP_, 1)
        COV.add('spill.allocated')
    elif a == 'init':
        o = op[1]
        cfg = C.ops[o]
        opset(w, o, B_, 1)
        w.pubacc += (o,)
        touch_block(w, t, o, True)
        k = w.ops[o][K_]
        credits = k
        if C.mut == 'publisher_held_credit':
            credits = k + 1
        if C.mut == 'non_atomic_publication' and k > 1:
            credits = 0
        mem.publish(w, t, o_cursor(o), cfg.get('seed', 0), 'relaxed')
        mem.publish(w, t, o_credit(o), credits, 'relaxed')
    elif a == 'q_lock':
        lock(w, t)
    elif a == 'link':
        o, lo, hi = op[1], op[2], op[3]
        touch_block(w, t, o, True)
        mem.access(w, t, 'queue', True)
        if C.mut == 'non_atomic_publication' and w.ops[o][K_] > 1:
            mem.publish(w, t, o_credit(o), latest(w, o_credit(o)) + (hi - lo), 'acq_rel', rmw=True)
        for j in range(lo, hi):
            cred_put(w, o, j, QUEUED)
        w.queue += tuple((o, j) for j in range(lo, hi))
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
            w.owe += (o,)
    elif a == 'notify':
        o = op[1]
        if C.mut == 'notify_via_block':
            touch_block(w, t, o)
        if C.mut == 'drop_wake':
            pass
        elif C.mut == 'skip_notify_on_worker' and is_worker(t):
            pass
        elif C.mut == 'single_wake':
            sleepers = [x for x in w.parked if x not in w.notified]
            if sleepers:
                w.notified = tuple(sorted(w.notified + (sleepers[0],)))
        else:
            w.notified = tuple(sorted(set(w.notified) | set(w.parked)))
        w.owe = tuple(x for x in w.owe if x != o)
        COV.add('notify.parked%d' % len(w.parked))
    elif a == 'ret':
        o = op[1]
        w.owe = tuple(x for x in w.owe if x != o)
        if C.mut == 'publisher_held_credit':
            prepend(w, t, ('retire', o, -1, 'pub'))
    else:
        return False
    return True


# ---- worker loop and activations (T10 sections D and R) --------------------
def after_activation(w, t, o, j, ctx):
    """What an activation does once its decrement returned something other than 1."""
    if C.mut == 'poll_after_terminal' and ctx == 'act':
        prepend(w, t, ('poll', o, j, 'extra'))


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
        w.entered += (t,)
        prepend(w, t, ('pop',))
    elif a == 'pop':
        lock(w, t)
        prepend(w, t, ('pred',))
    elif a == 'pred':
        mem.access(w, t, 'queue')
        prepend(w, t, ('take',) if w.queue else ('wait',))
    elif a == 'wait':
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
        mem.access(w, t, 'queue', True)
        if not w.queue:
            error(w, 'Q1: dequeue from an empty queue')
            unlock(w, t)
            prepend(w, t, ('pop',))
            return True
        o, j = w.queue[0]
        w.queue = w.queue[1:]
        cred_put(w, o, j, t)
        touch_block(w, t, o)
        if C.mut == 'activate_under_lock':
            prepend(w, t, ('act', o, j), ('w_unlock',), ('pop',))
        else:
            prepend(w, t, ('w_unlock',), ('act', o, j), ('pop',))
    elif a == 'w_unlock':
        unlock(w, t)
    elif a == 'act':
        o, j = op[1], op[2]
        touch_block(w, t, o)
        tag = 'acted.%d.%d' % (o, t)
        if tag in w.signals:
            COV.add('one_worker_two_records')
        signal(w, tag)
        change(w, 'curobs', t, -1)
        loop = is_bulk(o)
        if C.mut == 'zero_count_runs_claim_loop':
            # Dispatch on "is a bulk virtual" (__items_ != nullptr) instead of n >= 1.
            loop = C.ops[o]['kind'] != 'ordinary'
        prepend(w, t, ('poll', o, j, 'loop' if loop else 'cf'))
    elif a == 'poll':
        o, j, mode = op[1], op[2], op[3]
        cfg = C.ops[o]
        hold = dict(cfg.get('poll_hold', ())).get(j)
        tag = 'pollheld.%d.%d' % (o, j)
        if hold and tag not in w.signals:
            # Entry of a held poll: the proxy call is open, the record credit is live (T10-64 b).
            signal(w, tag)
            signal(w, 'inpoll.%d.%d' % (o, j))
            touch_r(w, t, o)
            w.polling += ((o, t),)
            prepend(w, t, ('await', hold), op)
            return True
        no_mutex(w, t, 'poll')
        if not published(w, o):
            error(w, 'P2: poll before publication (T10-08)')
        touch_r(w, t, o)
        if (o, t) in w.polling:
            w.polling = tuple(x for x in w.polling if x != (o, t))
            if 'nonfinal.%d' % o in w.signals:
                COV.add('poll.held.peer_retired_meanwhile')
                witness(w, 'heldpoll.%d' % o)
        kind = cfg.get('token', 'none')
        seen = False
        if kind != 'none':
            if len(mem.load_choices(w, t, o_stop(o))) > 1:
                COV.add('poll.stale_choice')
            seen = bool(mem.load(w, t, o_stop(o), alt))
            if not seen and latest(w, o_stop(o)):
                COV.add('poll.missed_request')
        COV.add('poll.%s.%s' % (mode, 'stop' if seen else 'none'))
        # The claim-free fact follows the operation's static class, not the dispatch under test.
        if seen and not is_bulk(o):
            fact(w, 'cf_stop.%d' % o)
        if mode == 'cf':
            if seen and C.mut != 'drop_dequeue_decision':
                prepend(w, t, ('mark', o), ('retire', o, j, 'act'))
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
        elif mode == 'pre':
            # Mutant only (prepublication_poll): the publisher polls and completes with stopped.
            if seen:
                drop_rest(w, t, o, ('spill', 'init', 'q_lock', 'link', 'q_unlock', 'notify', 'ret'))
                prepend(w, t, ('terminal', o, 'stopped', 'pub', ''))
    elif a == 'rdcur':
        o, j = op[1], op[2]
        touch_block(w, t, o)
        b = cursor_load(w, t, o, alt)
        n = C.ops[o]['n']
        if b == n:
            COV.add('cursor.exhausted_read')
            if 'sat.lost.%d.%d' % (o, t) in w.wit:
                COV.add('saturate.paired_final_claim_then_exhausted_read')
            prepend(w, t, ('retire', o, j, 'act'))
        else:
            prepend(w, t, ('claim', o, j, b))
    elif a == 'claim':
        o, j, b = op[1], op[2], op[3]
        touch_block(w, t, o)
        cursor_expected(w, t, o, b)
        n, c = C.ops[o]['n'], w.ops[o][C_]
        now = latest(w, o_cursor(o))
        e = b + min(c, n - b)
        if C.mut == 'wrapping_cursor':
            e = (b + c) % (C.size_max + 1) if C.size_max else b + c
        won = now == b and alt == 0
        if C.mut == 'double_claim':
            won = True
        if not won:
            # A completed strong exchange fails only against a different, advanced cursor (T10-50).
            cursor_load(w, t, o, last(w, o_cursor(o)))
            if now == b and C.control != 'fair_spin_idle_sleeper':
                error(w, 'C4: a failed cursor exchange observed an unchanged cursor (T10-50)')
            COV.add('claim.lost')
            if 'rc.cancel_first.%d.%d' % (o, t) in w.wit:
                witness(w, 'rc.cancel_first.loser.%d' % o)
            if 'sat.pair.%d.%d' % (o, t) in w.wit:
                witness(w, 'sat.lost.%d.%d' % (o, t))
            nxt = ('poll', o, j, 'loop')
            if C.mut == 'poll_hoisted_out_of_loop':
                nxt = ('rdcur', o, j)
            prepend(w, t, nxt)
            return True
        if not (b < e <= n):
            error(w, 'C3: claim outside b < e <= n')
        if 'cancel_won.%d' % o in w.facts:
            error(w, 'C1: claim succeeded after a successful cancel')
        if any(x[0] < e and b < x[1] for x in w.claims[o]):
            error(w, 'X1: an index claimed twice')
        claim_put(w, o, w.claims[o] + ((b, e, t, 0),))
        if e == n:
            for u in poised(w, t, o, 'cancel_cas', b):
                witness(w, 'rc.claim_first.%d.%d' % (o, u))
            for u in poised(w, t, o, 'claim', b):
                witness(w, 'sat.pair.%d.%d' % (o, u))
        cursor_store(w, t, o, e)
        if e == n:
            fact(w, 'claimed_n.%d' % o)
            if latest(w, o_stop(o)) and C.ops[o].get('token', 'none') != 'none':
                COV.add('final_claim.with_request_pending')
        rest = (('exec', o, j, b, e), ('exec_ret', o, j, b, e), ('poll', o, j, 'loop'))
        if C.mut == 'terminal_before_last_exit' and e == n:
            rest = (('retire', o, j, 'act'), ('exec', o, j, b, e), ('exec_ret', o, j, b, e))
        if C.mut == 'poll_hoisted_out_of_loop':
            rest = rest[:-1] + (('rdcur', o, j),)
        if C.mut == 'skip_execute_on_late_stop':
            rest = (('poll', o, j, 'late', b, e),)
        prepend(w, t, *rest)
    elif a == 'exec':
        o, j, b, e = op[1], op[2], op[3], op[4]
        no_mutex(w, t, 'execute')
        touch_r(w, t, o)
        if not is_worker(t):
            error(w, 'A1: execute on a thread that is not a pool worker')
        mine = [x for x in w.claims[o] if x[:3] == (b, e, t) and x[3] == 0]
        if not mine:
            error(w, 'X2: execute without a matching claim of this activation (T10-20)')
        claim_put(w, o, tuple((x[0], x[1], x[2], 1) if x[:3] == (b, e, t) else x for x in w.claims[o]))
        w.inside += ((o, b, t),)
        if len({x[2] for x in w.inside}) >= 2:
            COV.add('two_workers_inside')
        signal(w, 'in.%d.%d' % (o, b))
        cfg = C.ops[o]
        extra = ()
        hold = dict(cfg.get('hold', ())).get(b)
        if hold:
            extra += (('await', hold),)
        extra += tuple(('submit', x) for x in dict(cfg.get('on_execute', ())).get(b, ()))
        if extra:
            prepend(w, t, *extra)
    elif a == 'exec_ret':
        o, b, e = op[1], op[3], op[4]
        if o >= 0:
            touch_r(w, t, o)
            claim_put(w, o, tuple((x[0], x[1], x[2], 2) if x[:3] == (b, e, t) else x for x in w.claims[o]))
        w.inside = tuple(x for x in w.inside if not (x[0] == o and x[1] == b))
    elif a == 'cancel':
        o, j = op[1], op[2]
        touch_block(w, t, o)
        b = cursor_load(w, t, o, alt)
        n = C.ops[o]['n']
        if b == n:
            COV.add('cancel.lost')
            if 'claimed_n.%d' % o in w.facts:
                COV.add('cancel.lost_to_final_claim')
            if C.mut == 'cancel_after_final_claim':
                prepend(w, t, ('mark', o), ('retire', o, j, 'act'))
            else:
                prepend(w, t, ('retire', o, j, 'act'))
        else:
            prepend(w, t, ('cancel_cas', o, j, b))
    elif a == 'cancel_cas':
        o, j, b = op[1], op[2], op[3]
        touch_block(w, t, o)
        cursor_expected(w, t, o, b)
        n = C.ops[o]['n']
        now = latest(w, o_cursor(o))
        if now != b:
            # The failed exchange is the re-read of T10-21: it leaves the observed value in b.
            cursor_load(w, t, o, last(w, o_cursor(o)))
            COV.add('cancel.retry')
            if 'rc.claim_first.%d.%d' % (o, t) in w.wit:
                witness(w, 'rc.claim_first.loser.%d' % o)
            if C.mut == 'cancel_cas_stale_expected':
                prepend(w, t, ('cancel_cas', o, j, b))
            elif now == n:
                COV.add('cancel.lost')
                if 'claimed_n.%d' % o in w.facts:
                    COV.add('cancel.lost_to_final_claim')
                if C.mut == 'cancel_after_final_claim':
                    prepend(w, t, ('mark', o), ('retire', o, j, 'act'))
                else:
                    prepend(w, t, ('retire', o, j, 'act'))
            else:
                prepend(w, t, ('cancel_cas', o, j, now))
            return True
        fact(w, 'cancel_won.%d' % o)
        fact(w, 'cancel_from.%d.%d' % (o, b))
        COV.add('cancel.won.from%d' % (b - C.ops[o].get('seed', 0)))
        c = w.ops[o][C_]
        if b + min(c, n - b) == n:
            for u in poised(w, t, o, 'claim', b):
                witness(w, 'rc.cancel_first.%d.%d' % (o, u))
        if C.mut != 'claim_after_cancel':
            cursor_store(w, t, o, n)
        if C.mut == 'credit_leak_on_stop':
            prepend(w, t, ('mark', o))
        elif C.mut == 'mark_after_own_retire':
            prepend(w, t, ('retire', o, j, 'act', 'mark'))
        else:
            prepend(w, t, ('mark', o), ('retire', o, j, 'act'))
    elif a == 'mark':
        o = op[1]
        touch_block(w, t, o)
        mem.access(w, t, 'mark.%d' % o, True)       # a plain member, ordered by the credit chain (E-3)
        opset(w, o, MK_, True)
    elif a == 'retire':
        o, j, ctx = op[1], op[2], op[3]
        late = op[4:] == ('mark',)      # mutant only (mark_after_own_retire): the mark is still to be written
        touch_block(w, t, o)
        old = latest(w, o_credit(o))
        order = 'acq_rel'
        if C.mut == 'retire_without_acquire':
            order = 'release'
        mem.publish(w, t, o_credit(o), old - 1, order, rmw=True)
        if old < 1:
            error(w, 'K1: credit count below zero')
        # The record credit, tracked apart from the count the implementation keeps.
        if 0 <= j < len(w.cred[o]) and w.cred[o][j] == t:
            cred_put(w, o, j, RELEASED)
        else:
            error(w, 'K2: a credit released by a thread that holds no record credit (J-T10-6)')
        last_credit = all(h == RELEASED for h in w.cred[o])
        if last_credit:
            fin_put(w, o, t)
        if old == 1 and not last_credit:
            error(w, 'K3: finality decided while a record credit is live (T10-29)')
        if old != 1 and 'cancel_won.%d' % o in w.facts and not w.ops[o][MK_]:
            # T10-64 (a): another activation retires between a winning cancel and its mark write.
            witness(w, 'delayed_mark.%d' % o)
        if C.mut == 'second_count_load':
            prepend(w, t, ('recount', o, j, ctx))
        elif old == 1:
            COV.add('final.%s' % ctx)
            if C.mut == 'read_terminal_data_after_destroy':
                prepend(w, t, ('cl_destroy', o), ('cl_read', o, ctx, True))
            else:
                prepend(w, t, *((('mark', o),) if late else ()), ('cl_read', o, ctx, False))
        else:
            COV.add('retire.nonfinal')
            signal(w, 'nonfinal.%d' % o)
            if late:
                prepend(w, t, ('mark', o))
            after_activation(w, t, o, j, ctx)
    elif a == 'recount':
        o, j, ctx = op[1], op[2], op[3]
        touch_block(w, t, o)
        if latest(w, o_credit(o)) == 0:
            prepend(w, t, ('cl_read', o, ctx, False))
    elif a == 'cl_read':
        o, ctx, destroyed = op[1], op[2], op[3]
        touch_block(w, t, o)
        mem.access(w, t, 'mark.%d' % o)
        if any(x[0] == o for x in w.polling):
            error(w, 'T7: cleanup began while a poll of the operation is open (T10-64 b)')
        cl_step(w, o, 2 if destroyed else 0, 1 if not destroyed else 2, 'copy')
        channel = 'stopped' if w.ops[o][MK_] else 'value'
        tail = (('cl_free', o), ('terminal', o, channel, ctx, ''))
        if C.mut == 'free_after_terminal':
            tail = (('terminal', o, channel, ctx, ''), ('cl_free', o))
        prepend(w, t, *(tail if destroyed else (('cl_destroy', o),) + tail))
    elif a == 'cl_destroy':
        o = op[1]
        touch_block(w, t, o, True)
        cl_step(w, o, 1, 2, 'destroy')
        opset(w, o, B_, 2)
    elif a == 'cl_free':
        o = op[1]
        cl_step(w, o, 2, 3, 'free')
        if w.ops[o][SP_] == 1:
            no_mutex(w, t, 'spill deallocation')
            if w.fin[o] != t:
                error(w, 'H1: spill freed by a thread that is not the final activation')
            opset(w, o, SP_, 2)
            COV.add('spill.freed_before_terminal')
    elif a == 'terminal':
        o, channel, ctx, why = op[1], op[2], op[3], op[4]
        cfg = C.ops[o]
        no_mutex(w, t, 'terminal')
        touch_r(w, t, o, True)
        if any(x[0] == o for x in w.terminals):
            error(w, 'T1: second terminal for one submission')
        if any(x[3] != 2 for x in w.claims[o]):
            error(w, 'T2: terminal entered before every claimed interval was executed and returned')
        if any(x[0] == o for x in w.polling):
            error(w, 'T7: terminal entered while a poll of the operation is open (T10-64 b)')
        if ctx != 'act':
            if w.ops[o][LK_]:
                error(w, 'T3: caller-side terminal after publication')
            if channel != 'error':
                error(w, 'T4: value or stopped entered by the publishing invocation')
            if w.subm[o] != t:
                error(w, 'T8: caller-side error on a thread other than the submitting one')
        else:
            if not is_worker(t):
                error(w, 'A1: terminal of a published batch on a thread that is not a pool worker')
            if w.fin[o] != t:
                error(w, 'T4: terminal of a published batch entered by an activation that is not the final one')
            if latest(w, o_credit(o)) != 0:
                error(w, 'T5: terminal entered while a credit is outstanding')
            cl_step(w, o, 3, 4, 'terminal')
            if w.ops[o][B_] != 2:
                error(w, 'T6: terminal entered before the block lifetime ended')
            if w.ops[o][SP_] == 1:
                error(w, 'R4: terminal entered with the spill not freed (T10-05, T10-31)')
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
        if 'heldpoll.%d' % o in w.wit:
            COV.add('poll.held.terminal_after_poller_retired')
        if 'nested.saturated.%d' % o in w.wit:
            COV.add('nested.saturated_child_completed')
        extra = ()
        if cfg.get('token') == 'translated':
            if o in w.fwd:
                witness(w, 'fwd.at_terminal.%d' % o)
            extra += (('dereg', o), ('dereg_wait', o), ('outward', o))
            if C.control == 'outward_without_wait':
                extra = (('dereg', o), ('outward', o))
        else:
            opset(w, o, OUT_, True)
        follow = cfg.get('on_error', ()) if channel == 'error' else cfg.get('on_terminal', ())
        extra += tuple(('submit', x) for x in follow)
        if cfg.get('hold_terminal'):
            w.inside += ((-1 - o, 0, t),)
            if len({x[2] for x in w.inside}) >= 2:
                COV.add('two_workers_inside')
            signal(w, 'interm.%d' % o)
            extra += (('await', cfg['hold_terminal']), ('exec_ret', -1 - o, 0, 0, 0))
        if C.mut == 'record_read_after_terminal' and channel != 'error':
            extra += (('rec_read', o),)
        if extra:
            prepend(w, t, *extra)
    elif a == 'rec_read':
        touch_block(w, t, op[1])
    else:
        return False
    return True


def step_script(w, t, op, alt):
    a = op[0]
    if a == 'signal':
        signal(w, op[1])
    elif a == 'await':
        pass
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
        w.dereg += (op[1],)
        COV.add('dereg')
    elif a == 'dereg_wait':
        o = op[1]
        if w.fsync[o] is not None:
            mem.acquire(w, t, w.fsync[o])
    elif a == 'outward':
        o = op[1]
        if o in w.fwd:
            error(w, 'F1: a forwarder was still running at the outward completion (T10-35/51)')
        mem.access(w, t, 'rx.%d' % o, True)
        opset(w, o, OUT_, True)
        if 'fwd.at_terminal.%d' % o in w.wit:
            COV.add('forwarder.in_flight_at_terminal_returned_before_outward')
    else:
        return False
    return True


def execute(w, t, op, alt=0):
    COV.add(op[0])
    # A stepper returns False only for an action that is not its own.
    for stepper in (step_start, step_publish, step_worker, step_script):
        if stepper(w, t, op, alt) is not False:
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
    return moves(w)


# ---- invariants -----------------------------------------------------------
def state_violations(w):
    e = list(w.errors)
    asleep = [t for t in w.parked if t not in w.notified]
    if w.queue and w.owner == -1 and not w.owe and asleep:
        e.append('W1: queue nonempty, mutex free, no notify owed, a worker parked (T10-46)')
    now = latest(w, PHASE)
    if not w.powe and any(c != now for _, c in w.pwait):
        e.append('W3: phase changed, no notify owed, a submitter parked on the old value (T8-13/41/43)')
    if now == 'R' and w.W != len(w.slots):
        e.append('W2: published W differs from the number of constructed workers (T8-14, T8-41)')
    if w.owner == -1 and any(0 < st[LK_] < st[K_] for st in w.ops):
        e.append('P1: a partly linked batch is visible with the queue mutex free (T10-09)')
    if set(w.destroyed) & set(w.boot):
        e.append('D1: destructor of retained, fully constructed pool state ran (T9-01)')
    if BAD and key(w) in BAD:
        e.append('L1: fair nonterminal cycle under A-1, A-3, A-4, A-5 (M-06)')
    return tuple(e)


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
        if o in allowed and channel not in allowed[o]:
            e.append('CH: terminal channel outside the scenario expectation')
        if (channel == 'error') != cause:
            e.append('CH: error terminal without a failure observed by this submission, or the converse (T10-36, T8-13)')
        if channel == 'error' and w.claims[o]:
            e.append('CH: error terminal after a claim')
        if not w.ops[o][OUT_]:
            e.append('CH: outward completion missing')
        if channel == 'value' and bulk and not tiles(done, seed, n):
            e.append('CH: value terminal without every index executed exactly once (T10-41)')
        if channel == 'value' and bulk and 'claimed_n.%d' % o not in w.facts:
            e.append('CH: value terminal although the cursor did not reach n by a claim')
        if channel == 'value' and not bulk and 'cf_stop.%d' % o in w.facts:
            e.append('CH: value terminal although the dequeue poll saw stop')
        if channel == 'stopped' and bulk:
            won = [int(x.rsplit('.', 1)[1]) for x in w.facts if x.startswith('cancel_from.%d.' % o)]
            if len(won) != 1 or 'claimed_n.%d' % o in w.facts:
                e.append('CH: stopped terminal without exactly one winning cancel from b < n')
            elif not tiles(done, seed, won[0]):
                e.append('CH: stopped terminal whose executed intervals are not exactly [0, b) of the winning cancel (T10-23/42)')
        if channel == 'stopped' and not bulk and 'cf_stop.%d' % o not in w.facts:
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
#   held   inside a foreign call that has not returned: a scenario hold (A-3)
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
        return 'held'
    if not enabled(w, t, s[0]):
        return 'wait'
    return 'run'


def needs(w, t):
    """Does draining the pending work depend on this thread's outstanding acquisition?"""
    s = w.threads[t]
    if not s:
        return False
    if s[0][0] == 'q_lock':
        return True
    return s[0][0] in ('pop', 'wake') and bool(w.queue)


def classify(states, edges):
    """Classify one strongly connected set of states with at least one internal edge.

    states: list of dicts with 'status' (tuple, per thread), 'free' (queue mutex free),
            'needs' (tuple of bool, per thread), 'pending' (bool)
    edges:  list of (thread, action) for the edges inside the set
    Returns (tag, starved, competitors).  Weak fairness is decided on the walk that covers
    the whole set: a thread that is 'run' in every state and never steps excludes every walk
    in the set, and conversely the covering walk is at least as fair as any walk inside it.
    """
    nthreads = len(states[0]['status'])
    stepping = {t for t, _ in edges}
    acquirers = {t for t, a in edges if a in ACQUIRE}
    assert all(s['pending'] for s in states), 'a cycle after all work completed'
    starved = []
    for t in range(nthreads):
        if t in stepping:
            continue
        kinds = {s['status'][t] for s in states}
        if kinds == {'run'}:
            return 'excluded_by_scheduling', t, ()          # A-1, A-4
        if kinds == {'held'}:
            return 'excluded_by_returns', t, ()             # A-3
        if kinds == {'acq'}:
            if not (acquirers - {t}):
                if all(s['free'] for s in states):
                    return 'excluded_by_admission', t, ()   # A-5: contention has ended
                continue                                     # the mutex is held throughout by a stepping thread
            if all(s['needs'][t] for s in states):
                starved.append(t)
    # No premise excludes the set.  It is the T10-65 exception only if the drain depends on a
    # starved acquisition and everything that moves is the empty-queue loop that keeps competing.
    if starved and all(a in WAITLOOP for _, a in edges):
        return 'mutex_contention_never_ends', starved[0], tuple(sorted(acquirers))
    return 'FAIR', -1, ()


def fair_analysis():
    """Classify every nontrivial strongly connected component; return (bad keys, tags)."""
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
            for meta, v in moves(w):
                kv = key(v)
                j = index.get(kv)
                if j is None:
                    j = len(keys)
                    index[kv] = j
                    keys.append(kv)
                    parent.append((i, meta))
                out.append((meta[0], meta[1][0], j))
        edges.append(out)
        i += 1
        if len(keys) > 400000:
            raise AssertionError('fair analysis bound exceeded')
    n = len(keys)
    # iterative Tarjan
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
            if pi == 0:
                num[v] = low[v] = counter
                counter += 1
                stack.append(v)
                on[v] = True
            if pi < len(edges[v]):
                work[-1] = (v, pi + 1)
                u = edges[v][pi][2]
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
    members = {}
    for v in range(n):
        members.setdefault(comp[v], []).append(v)
    nthreads = len(keys[0][0])

    def view(v):
        w = state(keys[v])
        return dict(status=tuple(status(w, t) for t in range(nthreads)), free=w.owner == -1,
                    needs=tuple(needs(w, t) for t in range(nthreads)), pending=pending(w))

    bad = set()
    tags = set()
    shown = set()
    for cid in sorted(members, key=lambda c: min(members[c])):
        vs = members[cid]
        inner = [(v, t, a, u) for v in vs for t, a, u in edges[v] if comp[u] == cid]
        if not inner:
            continue
        tag, who, competitors = classify([view(v) for v in vs], [(t, a) for _, t, a, _ in inner])
        tags.add('fair.cycle.' + tag)
        if tag == 'FAIR':
            bad.update(keys[v] for v in vs)
        if tag in ('FAIR', 'mutex_contention_never_ends') and tag not in shown:
            shown.add(tag)
            tags.add(walk_witness(tag, who, competitors, vs, inner, edges, comp, cid, parent, keys, view))
    return frozenset(bad), tags


def walk_witness(tag, who, competitors, vs, inner, edges, comp, cid, parent, keys, view):
    """A prefix and a closed walk inside the component, re-checked state by state."""
    start = min(vs)
    prefix = 0
    v = start
    while parent[v] is not None:
        v = parent[v][0]
        prefix += 1

    def path(src, accept):
        """Shortest path inside the component from src to the first edge that accept() takes."""
        seen = {src: None}
        todo = [src]
        for x in todo:
            for t, a, u in edges[x]:
                if comp[u] != cid:
                    continue
                if accept(x, t, a, u):
                    out = [(x, t, a, u)]
                    while seen[x] is not None:
                        out.append(seen[x])
                        x = seen[x][0]
                    return out[::-1]
                if u not in seen:
                    seen[u] = (x, t, a, u)
                    todo.append(u)
        raise AssertionError('no path inside a strongly connected component')

    walk = []
    at = start
    for t in sorted({t for _, t, _, _ in inner}):
        leg = path(at, lambda x, tt, a, u: tt == t)
        walk += leg
        at = leg[-1][3]
    if at != start or not walk:
        walk += path(at, lambda x, tt, a, u: u == start)
    # Independent re-check of the walk against the premises.
    assert walk[0][0] == start and walk[-1][3] == start
    assert all(walk[i][3] == walk[i + 1][0] for i in range(len(walk) - 1))
    stepping = {t for _, t, _, _ in walk}
    views = [view(x) for x, _, _, _ in walk]
    assert all(s['pending'] for s in views)
    for t in range(len(views[0]['status'])):
        if t in stepping:
            continue
        kinds = {s['status'][t] for s in views}
        assert kinds != {'run'}, 'the walk is excluded by A-1/A-4'
        assert kinds != {'held'}, 'the walk is excluded by A-3'
        if kinds == {'acq'} and t != who:
            assert any(tt != t and a in ACQUIRE for _, tt, a, _ in walk), 'the walk is excluded by A-5'
    if tag == 'mutex_contention_never_ends':
        assert who not in stepping
        assert all(s['status'][who] == 'acq' and s['needs'][who] for s in views)
        assert any(t != who and a in ACQUIRE for _, t, a, _ in walk)
        assert all(a in WAITLOOP for _, _, a, _ in walk)
        head = state(keys[start]).threads[who][0]
        return ('fair.witness.contention: prefix=%d steps; closed walk=%s; starved=t%d at %s (drain depends on it); '
                'competing acquirers=%s' % (prefix, ' '.join('t%d:%s' % (t, a) for _, t, a, _ in walk), who, head[0],
                                            ','.join('t%d' % t for t in competitors)))
    return 'fair.witness.FAIR: prefix=%d steps; closed walk=%s' % (prefix, ' '.join('t%d:%s' % (t, a) for _, t, a, _ in walk))


FAIR_TAGS = set()


def coverage():
    COV.update(FAIR_TAGS)
    if C.assert_coverage:
        missing = set(C.required_coverage) - COV
        assert not missing, (C.name, sorted(missing))
    return sorted(COV)


def step_table():
    return [('protocol', a, s.lines, 'atomic / mutex / plain / library / script', s.desc) for a, s in STEPS.items()]


def describe_initial(w):
    return 'threads=%r' % (w.threads,)


def describe(meta, w):
    t, op = meta
    ops = ' '.join('%d:b%dr%dk%dm%dl%dcl%d' % (i, x[B_], x[R_], x[K_], x[MK_], x[LK_], w.cl[i]) for i, x in enumerate(w.ops))
    atom = ' '.join('%s' % (latest(w, i),) for i in range(len(w.hist)))
    return ('t%d %-40s [%s] atoms=%s queue=%s owner=%s parked=%s notified=%s owe=%s pwait=%s pnote=%s mark=%s W=%s '
            'ops=%s cred=%s claims=%s term=%s' % (
                t, op, STEPS[op[0]].lines.split(' :: ')[0], atom, w.queue, w.owner, w.parked, w.notified, w.owe,
                w.pwait, w.pnote, w.mark, w.W, ops, w.cred, w.claims, w.terminals))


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
