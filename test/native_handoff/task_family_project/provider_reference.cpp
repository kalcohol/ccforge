// The public getter references the replacement query. Forge supplies no
// definition of the query, so this links only if the application defines it.

#include <execution>

int main() {
    static_cast<void>(std::execution::get_parallel_scheduler());
}
