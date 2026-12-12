#include <forge/synchronized.hpp>

#include <iostream>
#include <thread>
#include <utility>

struct totals {
    int batches = 0;
    int items = 0;
};

int main() {
    forge::synchronized<totals> progress;
    auto record = [&](int items) {
        progress.with_lock([items](totals& state) {
            ++state.batches;
            state.items += items;
        });
    };

    std::thread worker(record, 12);
    record(8);
    worker.join();

    // Copy related fields together, then do the IO after releasing the lock.
    const auto snapshot = std::as_const(progress).with_lock(
        [](const totals& state) { return state; });
    std::cout << snapshot.batches << " batches, " << snapshot.items << " items\n";
    return snapshot.batches == 2 && snapshot.items == 20 ? 0 : 1;
}
