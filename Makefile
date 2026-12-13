
CC = gcc
CFLAGS = -std=c11 -Wall -Wextra -pthread
# Allowed libraries: C standard library, pthread (-pthread above) and libm.
# Add -lm here when a module first needs it.
LDLIBS =
TARGET = minios

# Sources per module. A new module adds its .c files to its own variable
# and its headers to HDR; every target below picks them up.
COMMON_SRC = src/common/util.c
SCHED_SRC = src/sched/cli.c src/sched/parser.c src/sched/simulator.c src/sched/policies.c src/sched/trace.c src/sched/csv.c src/sched/compare.c
SYNC_SRC = src/sync/cli.c src/sync/counter.c src/sync/csem.c src/sync/prodcons.c src/sync/philosophers.c src/sync/barber.c
DEADLOCK_SRC = src/deadlock/cli.c src/deadlock/input.c src/deadlock/bank_input.c src/deadlock/banker.c src/deadlock/detect_input.c src/deadlock/detect.c
VARIANT_SRC = src/variant/cli.c src/variant/generate.c src/variant/gen.c

SRC = src/main.c $(COMMON_SRC) $(SCHED_SRC) $(SYNC_SRC) $(DEADLOCK_SRC) $(VARIANT_SRC)
HDR = src/common/util.h src/sched/sched.h src/sched/trace.h src/sync/sync.h src/sync/csem.h src/deadlock/banker.h src/deadlock/deadlock.h src/deadlock/input.h src/deadlock/detect.h src/variant/variant.h src/variant/generate.h src/variant/gen.h

# Test and sanitizer binaries live in build/ so they never replace ./minios.
BUILD = build
PARSER_SRC = tests/test_parser.c src/sched/parser.c
COMMON_TEST_SRC = tests/test_common.c $(COMMON_SRC)
CSEM_TEST_SRC = tests/test_csem.c src/sync/csem.c $(COMMON_SRC)
CSEM_TEST_INC = -Isrc/sync -Isrc/common
BANKER_TEST_SRC = tests/test_banker.c src/deadlock/banker.c
DETECT_TEST_SRC = tests/test_detect.c src/deadlock/detect.c
VARIANT_TEST_SRC = tests/test_variant.c src/variant/generate.c src/variant/gen.c
SANFLAGS = -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer
SAN_ENV = SANITIZER=1 ASAN_OPTIONS=detect_leaks=1:exitcode=86 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1:exitcode=86
TSANFLAGS = -g -O1 -fsanitize=thread
# GCC 13's ThreadSanitizer runtime fails to start under the high-entropy
# ASLR of the WSL2 6.x kernel ("FATAL: ThreadSanitizer: unexpected memory
# mapping"). `setarch -R` turns ASLR off for the launched test process and
# its children only; no system setting is changed. Where TSan starts
# normally, run plain TSan with:  make tsan TSAN_LAUNCH=
# A TSan start-up failure or report always makes the tests fail.
TSAN_LAUNCH = setarch $$(uname -m) -R
TSAN_RUN = TSAN_OPTIONS=halt_on_error=1:exitcode=66 $(TSAN_LAUNCH)

all: $(TARGET)

$(TARGET): $(SRC) $(HDR)
	$(CC) $(CFLAGS) $(SRC) -o $(TARGET) $(LDLIBS)

$(BUILD)/test_parser: $(PARSER_SRC) $(HDR)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -Isrc/sched $(PARSER_SRC) -o $@ $(LDLIBS)

$(BUILD)/test_common: $(COMMON_TEST_SRC) $(HDR)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -Isrc/common $(COMMON_TEST_SRC) -o $@ $(LDLIBS)

$(BUILD)/test_csem: $(CSEM_TEST_SRC) $(HDR)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(CSEM_TEST_INC) $(CSEM_TEST_SRC) -o $@ $(LDLIBS)

$(BUILD)/test_csem-asan: $(CSEM_TEST_SRC) $(HDR)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(SANFLAGS) $(CSEM_TEST_INC) $(CSEM_TEST_SRC) -o $@ $(LDLIBS)

$(BUILD)/test_csem-tsan: $(CSEM_TEST_SRC) $(HDR)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(TSANFLAGS) $(CSEM_TEST_INC) $(CSEM_TEST_SRC) -o $@ $(LDLIBS)

$(BUILD)/test_banker: $(BANKER_TEST_SRC) $(HDR)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -Isrc/deadlock $(BANKER_TEST_SRC) -o $@ $(LDLIBS)

$(BUILD)/test_banker-asan: $(BANKER_TEST_SRC) $(HDR)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(SANFLAGS) -Isrc/deadlock $(BANKER_TEST_SRC) -o $@ $(LDLIBS)

$(BUILD)/test_detect: $(DETECT_TEST_SRC) $(HDR)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -Isrc/deadlock $(DETECT_TEST_SRC) -o $@ $(LDLIBS)

$(BUILD)/test_detect-asan: $(DETECT_TEST_SRC) $(HDR)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(SANFLAGS) -Isrc/deadlock $(DETECT_TEST_SRC) -o $@ $(LDLIBS)

$(BUILD)/test_variant: $(VARIANT_TEST_SRC) $(HDR)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -Isrc/variant $(VARIANT_TEST_SRC) -o $@ $(LDLIBS)

$(BUILD)/test_variant-asan: $(VARIANT_TEST_SRC) $(HDR)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(SANFLAGS) -Isrc/variant $(VARIANT_TEST_SRC) -o $@ $(LDLIBS)

# Same program with a 200 ms sync time budget, to test the time-limit stop.
$(BUILD)/minios-timelimit: $(SRC) $(HDR)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -DSYNC_TIME_LIMIT_MS=200 $(SRC) -o $@ $(LDLIBS)

$(BUILD)/minios-asan: $(SRC) $(HDR)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(SANFLAGS) $(SRC) -o $@ $(LDLIBS)

$(BUILD)/test_parser-asan: $(PARSER_SRC) $(HDR)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(SANFLAGS) -Isrc/sched $(PARSER_SRC) -o $@ $(LDLIBS)

$(BUILD)/test_common-asan: $(COMMON_TEST_SRC) $(HDR)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(SANFLAGS) -Isrc/common $(COMMON_TEST_SRC) -o $@ $(LDLIBS)

$(BUILD)/minios-tsan: $(SRC) $(HDR)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(TSANFLAGS) $(SRC) -o $@ $(LDLIBS)

$(BUILD)/test_common-tsan: $(COMMON_TEST_SRC) $(HDR)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(TSANFLAGS) -Isrc/common $(COMMON_TEST_SRC) -o $@ $(LDLIBS)

test: $(TARGET) $(BUILD)/test_parser $(BUILD)/test_common $(BUILD)/test_csem $(BUILD)/test_banker $(BUILD)/test_detect $(BUILD)/test_variant $(BUILD)/minios-timelimit
	MINIOS=./$(TARGET) TEST_PARSER=$(BUILD)/test_parser bash tests/run-sched-tests.sh
	MINIOS=./$(TARGET) TIMELIMIT_MINIOS=$(BUILD)/minios-timelimit bash tests/run-sync-tests.sh
	MINIOS=./$(TARGET) TEST_BANKER=$(BUILD)/test_banker TEST_DETECT=$(BUILD)/test_detect bash tests/run-deadlock-tests.sh
	MINIOS=./$(TARGET) TEST_VARIANT=$(BUILD)/test_variant bash tests/run-variant-tests.sh
	$(BUILD)/test_common
	$(BUILD)/test_csem

asan: $(BUILD)/minios-asan $(BUILD)/test_parser-asan $(BUILD)/test_common-asan $(BUILD)/test_csem-asan $(BUILD)/test_banker-asan $(BUILD)/test_detect-asan $(BUILD)/test_variant-asan
	$(SAN_ENV) MINIOS=$(BUILD)/minios-asan TEST_PARSER=$(BUILD)/test_parser-asan bash tests/run-sched-tests.sh
	$(SAN_ENV) MINIOS=$(BUILD)/minios-asan bash tests/run-sync-tests.sh
	$(SAN_ENV) MINIOS=$(BUILD)/minios-asan TEST_BANKER=$(BUILD)/test_banker-asan TEST_DETECT=$(BUILD)/test_detect-asan bash tests/run-deadlock-tests.sh
	$(SAN_ENV) MINIOS=$(BUILD)/minios-asan TEST_VARIANT=$(BUILD)/test_variant-asan bash tests/run-variant-tests.sh
	$(SAN_ENV) $(BUILD)/test_common-asan
	$(SAN_ENV) $(BUILD)/test_csem-asan

# ThreadSanitizer, safe (synchronized) modes only: any report fails.
tsan: $(BUILD)/minios-tsan $(BUILD)/test_common-tsan $(BUILD)/test_csem-tsan
	$(TSAN_RUN) $(BUILD)/test_common-tsan
	$(TSAN_RUN) $(BUILD)/test_csem-tsan
	SANITIZER=1 SAFE_ONLY=1 MINIOS=$(BUILD)/minios-tsan $(TSAN_RUN) bash tests/run-sync-tests.sh

# Controlled experiment, separate from the clean suite: TSan must detect
# the deliberate data race of the unsafe counter mode.
tsan-race: $(BUILD)/minios-tsan
	MINIOS=$(BUILD)/minios-tsan $(TSAN_LAUNCH) bash tests/tsan-race-experiment.sh

clean:
	rm -f $(TARGET)
	rm -rf $(BUILD)

.PHONY: all test asan tsan tsan-race clean
