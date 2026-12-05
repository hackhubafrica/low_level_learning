CC := clang
CXX := clang++
CFLAGS := -std=c17 -Wall -Wextra -Wpedantic -g
CXXFLAGS := -std=c++17 -Wall -Wextra -Wpedantic -g
BUILD_DIR := build

C_SOURCES := firstprogram.c hello.c math.c test.c
C_PROGRAMS := $(C_SOURCES:.c=)

.PHONY: all clean

all: $(addprefix $(BUILD_DIR)/,$(C_PROGRAMS))

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(BUILD_DIR)/%: %.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) $< -o $@

clean:
	rm -rf $(BUILD_DIR)
