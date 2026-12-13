#include <execution>

#include <cstdio>

int within_library(const char*);

int main() {
    auto owner = std::execution::parallel_scheduler_replacement::query_parallel_scheduler_backend();
    std::puts(owner ? "caller acquired a backend" : "null");
    return within_library(nullptr);
}
