// HELDOUT-B part D2: compile controls of B-D2-21 (T5 B1, owner ruling U4 on
// HELDOUT-B-D1). Each case is a complete program that forms a bulk sender
// with a bool shape on a dependent recording child, connects it as an rvalue
// to a receiver with environment env<> and starts it.
//
//   1  ex::bulk
//   2  ex::bulk_unchunked
//
// Positive arm: the child's completion domain intercepts all three bulk tags,
// so the default loop is never instantiated and the program compiles, links
// and runs. Rejected arm (FORGE_Q2_REJECT): the same program with a domain
// that has no handler; the default loop is reached and the program must not
// compile. No diagnostic phase is asserted.

#include "../runtime/stage2_heldout_d2_fixtures.hpp"
#include "native_policy_config.hpp"

#if !FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
#error "The D2 controls need native execution policy objects"
#endif

namespace ex = std::execution;
using namespace q2d2;

#if defined(FORGE_Q2_REJECT)
using domain = Rec<0u>;
#else
using domain = Rec<V_ALL>;
#endif

#if FORGE_Q2_CASE == 1
using tag = ex::bulk_t;
#elif FORGE_Q2_CASE == 2
using tag = ex::bulk_unchunked_t;
#else
#error "Unknown FORGE_Q2_CASE"
#endif

int main() {
    result out;
    auto sndr = cpo<tag>()(RDep<domain>{}, ex::seq, true, BoolF{});
    auto op = ex::connect(std::move(sndr), rcv<>{&out});
    ex::start(op);
    // One call f(false), one value completion, one started replacement.
    return out.values == 1 && out.total() == 1 && g.term_started == 1 && g.log.size() == 1 ? 0 : 1;
}
