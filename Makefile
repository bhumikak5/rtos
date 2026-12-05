CC      ?= gcc
CFLAGS  ?= -std=gnu11 -Wall -Wextra -Wpedantic -O2 -g
BUILD   := build

all: $(BUILD)/demo $(BUILD)/test_allocator

$(BUILD)/demo: src/main.c src/allocator.c src/rtos.c src/allocator.h src/rtos.h | $(BUILD)
	$(CC) $(CFLAGS) src/main.c src/allocator.c src/rtos.c -o $@

$(BUILD)/test_allocator: tests/test_allocator.c src/allocator.c src/allocator.h | $(BUILD)
	$(CC) $(CFLAGS) -UNDEBUG tests/test_allocator.c src/allocator.c -o $@

$(BUILD):
	mkdir -p $(BUILD)

run: $(BUILD)/demo
	./$(BUILD)/demo

test: $(BUILD)/test_allocator
	./$(BUILD)/test_allocator

clean:
	rm -rf $(BUILD)

.PHONY: all run test clean
