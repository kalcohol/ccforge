#include <forge_native_execution.hpp>

// Load the dependencies first so this checks the task_scheduler include path,
// not how a vendor header handles an already-active Windows-style macro.
#include <algorithm>
#include "cpp26/execution/affine.hpp"
#include "cpp26/execution/bulk.hpp"
#include "cpp26/execution/inline_scheduler.hpp"
#include "cpp26/execution/parallel_scheduler_replacement.hpp"

#ifdef FORGE_TASK_BULK_WITH_MIN_MACRO
#undef min
#define min(a, b) forge_test_unexpected_min_macro_expansion(a, b)
#endif

#include "cpp26/execution/task_scheduler.hpp"

#ifdef FORGE_TASK_BULK_WITH_MIN_MACRO
#ifndef min
#error "The min macro must stay active while including task_scheduler.hpp"
#endif
#undef min
#endif
