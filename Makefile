CC        = gcc
CFLAGS    = -Wall -Wextra -Iinclude -g

BUILD_DIR = build
LIB_OBJ   = $(BUILD_DIR)/uthread.o

.PHONY: all lib day2 day3 day4 clean

all: day2 day3 day4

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

clean:
	rm -f $(BUILD_DIR)/uthread.o $(BUILD_DIR)/day2_cooperative $(BUILD_DIR)/day3_preemptive $(BUILD_DIR)/day4_sync