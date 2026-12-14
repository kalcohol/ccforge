int within_library(const char* expected);

int main(int argc, char** argv) {
    return argc == 2 ? within_library(argv[1]) : 1;
}
