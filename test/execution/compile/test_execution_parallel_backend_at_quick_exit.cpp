// Independent SDK availability probe for I1a-07. Link it, never run it.
#include <cstdlib>

int main() { return std::at_quick_exit(+[] {}); }
