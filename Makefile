CXX     ?= g++
CXXFLAGS := -O3 -std=c++20 -Wall -Wextra -Iinclude -pthread

TEST     := build/test_queues
TEST_TSAN := build/test_queues_tsan
BENCH    := build/bench

.PHONY: all test tsan bench check

all: $(TEST) $(BENCH)

$(TEST): tests/test_queues.cpp include/lockfree.hpp
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -o $@ tests/test_queues.cpp

# ThreadSanitizer build. Run via setarch -R because TSAN and ASLR conflict on
# recent kernels (the "unexpected memory mapping" failure).
$(TEST_TSAN): tests/test_queues.cpp include/lockfree.hpp
	@mkdir -p build
	$(CXX) -O1 -std=c++20 -Iinclude -pthread -fsanitize=thread -g -o $@ tests/test_queues.cpp

$(BENCH): bench/bench.cpp include/lockfree.hpp
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -o $@ bench/bench.cpp

test: $(TEST)
	./$(TEST)

tsan: $(TEST_TSAN)
	setarch $(shell uname -m) -R ./$(TEST_TSAN)

bench: $(BENCH)
	./$(BENCH)

check: test tsan
