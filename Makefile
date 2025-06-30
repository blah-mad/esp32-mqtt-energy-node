CC ?= cc
CFLAGS ?= -O2
WARNINGS = -std=c11 -Wall -Wextra -Wpedantic -Werror -Wconversion -Wshadow -Wformat=2
BUILD_DIR = .build
SOURCES = main/energy.c main/lab_mqtt.c test/test_main.c
HEADERS = main/energy.h main/lab_mqtt.h

.PHONY: test sanitize
test: $(BUILD_DIR)/test
	./$(BUILD_DIR)/test

sanitize: $(BUILD_DIR)/test-sanitized
	./$(BUILD_DIR)/test-sanitized

$(BUILD_DIR):
	mkdir -p $@

$(BUILD_DIR)/test: $(SOURCES) $(HEADERS) | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARNINGS) -Imain $(SOURCES) $(LDFLAGS) -o $@

$(BUILD_DIR)/test-sanitized: $(SOURCES) $(HEADERS) | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(WARNINGS) -O1 -g -fno-omit-frame-pointer \
		-fsanitize=address,undefined -Imain $(SOURCES) $(LDFLAGS) -o $@

.PHONY: demo
demo: $(BUILD_DIR)/offline-demo
	@./$(BUILD_DIR)/offline-demo

$(BUILD_DIR)/offline-demo: main/energy.c tools/offline_demo.c main/energy.h | $(BUILD_DIR)
	@$(CC) $(CPPFLAGS) $(CFLAGS) $(WARNINGS) -Imain main/energy.c tools/offline_demo.c $(LDFLAGS) -o $@

.PHONY: ubsan
ubsan: $(BUILD_DIR)/test-ubsan
	./$(BUILD_DIR)/test-ubsan

$(BUILD_DIR)/test-ubsan: $(SOURCES) $(HEADERS) | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(WARNINGS) -O1 -g -fno-omit-frame-pointer \
		-fsanitize=undefined -Imain $(SOURCES) $(LDFLAGS) -o $@
