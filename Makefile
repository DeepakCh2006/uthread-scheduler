CC        = gcc
CFLAGS    = -Wall -Wextra -Iinclude -g

BUILD_DIR = build
LIB_OBJ   = $(BUILD_DIR)/uthread.o

.PHONY: all lib day2 clean

all: day2

lib: $(LIB_OBJ)

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(LIB_OBJ): src/uthread.c include/uthread.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c src/uthread.c -o $(LIB_OBJ)

day2: $(BUILD_DIR)/day2_cooperative

$(BUILD_DIR)/day2_cooperative: demos/day2_cooperative.c $(LIB_OBJ) include/uthread.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) demos/day2_cooperative.c $(LIB_OBJ) -o $(BUILD_DIR)/day2_cooperative

clean:
	rm -f $(BUILD_DIR)/uthread.o $(BUILD_DIR)/day2_cooperative