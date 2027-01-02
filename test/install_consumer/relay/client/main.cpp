#include <utility>
#include <relay.hpp>

struct recorder {
    int calls = 0;
    int digits = 0;

    void append(int digit) & noexcept {
        ++calls;
        digits = digits * 10 + digit;
    }
};

int main() {
    recorder target;
    relay({std::cw<&recorder::append>, target});
    return target.calls == 2 && target.digits == 34 ? 0 : 1;
}
