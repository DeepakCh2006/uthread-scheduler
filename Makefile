CC        = gcc
CFLAGS    = -Wall -Wextra -Iinclude -g

BUILD_DIR = build
LIB_OBJ   = $(BUILD_DIR)/uthread.o

.PHONY: all lib day2 day3 day4 day5 day6 test clean

all: day2 day3 day4 day5 day6 $(BUILD_DIR)/test_suite

lib: $(LIB_OBJ)

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(LIB_OBJ): src/uthread.c include/uthread.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c src/uthread.c -o $(LIB_OBJ)

day2: $(BUILD_DIR)/day2_cooperative
$(BUILD_DIR)/day2_cooperative: demos/day2_cooperative.c $(LIB_OBJ) include/uthread.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) demos/day2_cooperative.c $(LIB_OBJ) -o $@

day3: $(BUILD_DIR)/day3_preemptive
$(BUILD_DIR)/day3_preemptive: demos/day3_preemptive.c $(LIB_OBJ) include/uthread.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) demos/day3_preemptive.c $(LIB_OBJ) -o $@

day4: $(BUILD_DIR)/day4_sync
$(BUILD_DIR)/day4_sync: demos/day4_sync.c $(LIB_OBJ) include/uthread.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) demos/day4_sync.c $(LIB_OBJ) -o $@

day5: $(BUILD_DIR)/day5_priority_pi
$(BUILD_DIR)/day5_priority_pi: demos/day5_priority_pi.c $(LIB_OBJ) include/uthread.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) demos/day5_priority_pi.c $(LIB_OBJ) -o $@

day6: $(BUILD_DIR)/day6_bench_stress
$(BUILD_DIR)/day6_bench_stress: demos/day6_bench_stress.c $(LIB_OBJ) include/uthread.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) demos/day6_bench_stress.c $(LIB_OBJ) -o $@

$(BUILD_DIR)/test_suite: tests/test_suite.c $(LIB_OBJ) include/uthread.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) tests/test_suite.c $(LIB_OBJ) -o $@

test: $(BUILD_DIR)/test_suite
	./$(BUILD_DIR)/test_suite

clean:
	rm -f $(BUILD_DIR)/uthread.o \
	      $(BUILD_DIR)/day2_cooperative \
	      $(BUILD_DIR)/day3_preemptive \
	      $(BUILD_DIR)/day4_sync \
	      $(BUILD_DIR)/day5_priority_pi \
	      $(BUILD_DIR)/day6_bench_stress \
	      $(BUILD_DIR)/test_suite
