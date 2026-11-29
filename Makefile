
CC = gcc
CFLAGS = -std=c11 -Wall -Wextra -pthread
TARGET = minios
SRC = src/main.c src/sched/parser.c src/sched/simulator.c src/sched/policies.c src/sched/trace.c src/sched/csv.c src/sched/compare.c
HDR = src/sched/sched.h src/sched/trace.h

# Test and sanitizer binaries live in build/ so they never replace ./minios.
BUILD = build
PARSER_SRC = tests/test_parser.c src/sched/parser.c
SANFLAGS = -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer
SAN_ENV = SANITIZER=1 ASAN_OPTIONS=detect_leaks=1:exitcode=86 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1:exitcode=86

all: $(TARGET)

$(TARGET): $(SRC) $(HDR)
	$(CC) $(CFLAGS) $(SRC) -o $(TARGET)

$(BUILD)/test_parser: $(PARSER_SRC) $(HDR)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -Isrc/sched $(PARSER_SRC) -o $@

$(BUILD)/minios-asan: $(SRC) $(HDR)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(SANFLAGS) $(SRC) -o $@

$(BUILD)/test_parser-asan: $(PARSER_SRC) $(HDR)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(SANFLAGS) -Isrc/sched $(PARSER_SRC) -o $@

test: $(TARGET) $(BUILD)/test_parser
	MINIOS=./$(TARGET) TEST_PARSER=$(BUILD)/test_parser bash tests/run-sched-tests.sh

asan: $(BUILD)/minios-asan $(BUILD)/test_parser-asan
	$(SAN_ENV) MINIOS=$(BUILD)/minios-asan TEST_PARSER=$(BUILD)/test_parser-asan bash tests/run-sched-tests.sh

clean:
	rm -f $(TARGET)
	rm -rf $(BUILD)

.PHONY: all test asan clean

