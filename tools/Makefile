#
# `make host-test` compiles main/tx_frame.c with the two Kconfig macros it
# reads and runs the property test in tools/tx_frame_host_test.c.
# This is the P0 gate in PLAN.md: it must pass before any hardware work.

CC      ?= cc
CFLAGS  ?= -O2 -Wall -Wextra -Werror -std=c11
BUILD   := ../build_host

# Stand-ins for the ESP-IDF headers tx_frame.c includes.
STUBS   := $(BUILD)/stub
HEADERS := -I$(STUBS)

# Values mirror main/Kconfig.projbuild defaults. Passed as command-line macros
# and as a stub sdkconfig.h, so the module builds with or without the header.
CONFIG  := -DCONFIG_CSI_TX_ICMP_PAYLOAD=32 -DCONFIG_CSI_TX_UDP_PORT=5555

.PHONY: all host-test clean
all: host-test

$(STUBS)/lwip/def.h:
	@mkdir -p $(dir $@)
	@printf '#pragma once\n#include <arpa/inet.h>\n' > $@

$(STUBS)/sdkconfig.h: $(STUBS)/lwip/def.h
	@printf '#pragma once\n#define CONFIG_CSI_TX_ICMP_PAYLOAD 32\n#define CONFIG_CSI_TX_UDP_PORT 5555\n' > $@

$(BUILD)/tx_frame.o: ../main/tx_frame.c $(STUBS)/sdkconfig.h
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(HEADERS) $(CONFIG) -c $< -o $@

$(BUILD)/tx_frame_host_test: tx_frame_host_test.c $(BUILD)/tx_frame.o
	$(CC) $(CFLAGS) $(HEADERS) $(CONFIG) $^ -o $@

host-test: $(BUILD)/tx_frame_host_test
	$(BUILD)/tx_frame_host_test

clean:
	rm -rf $(BUILD)
