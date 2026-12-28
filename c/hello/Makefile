CC ?= clang
CFLAGS ?= -std=c17 -Wall -Wextra -Wpedantic -g
BUILD_DIR := build
TARGET := $(BUILD_DIR)/hello

.PHONY: all run clean

all: $(TARGET)

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(TARGET): src/hello.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) $< -o $@

run: $(TARGET)
	./$(TARGET)

clean:
	rm -rf $(BUILD_DIR)
