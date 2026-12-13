#include "fixture.hpp"

int main(int argc, char** argv) {
    return fixture::check(fixture::before_main, fixture::from_library(), argc > 1 ? argv[1] : nullptr);
}
