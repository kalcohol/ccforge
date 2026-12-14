// Unrelated TUs in older dialects use the same ABI and no shadow headers.
#include <string>

namespace {
volatile auto length = std::string(40, 'x').size();
}
