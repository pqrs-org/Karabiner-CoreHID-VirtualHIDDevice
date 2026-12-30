SWIFTC = xcrun swiftc
BUILD_DIR = $(CURDIR)/build
DAEMON_DIR = ../../../src/Daemon
SWIFT_FLAGS = -swift-version 6 -warnings-as-errors -module-cache-path "$(BUILD_DIR)/module-cache"

.PHONY: all run clean
all: $(BUILD_DIR)/test
	$(MAKE) run

$(BUILD_DIR)/libCoreHID.dylib: CoreHID.swift
	mkdir -p "$(BUILD_DIR)"
	$(SWIFTC) $(SWIFT_FLAGS) -parse-as-library -emit-library -emit-module -module-name CoreHID \
		CoreHID.swift -emit-module-path "$(BUILD_DIR)/CoreHID.swiftmodule" -o "$@"

$(BUILD_DIR)/test: main.swift $(DAEMON_DIR)/src/VirtualDevice.swift $(DAEMON_DIR)/include/virtual_device_parameters.h $(BUILD_DIR)/libCoreHID.dylib
	$(SWIFTC) $(SWIFT_FLAGS) -I "$(BUILD_DIR)" -L "$(BUILD_DIR)" -lCoreHID \
		-Xlinker -rpath -Xlinker "$(BUILD_DIR)" \
		-import-objc-header $(DAEMON_DIR)/include/virtual_device_parameters.h \
		$(DAEMON_DIR)/src/VirtualDevice.swift main.swift -o "$@"

run:
	"$(BUILD_DIR)/test"

clean:
	rm -rf "$(BUILD_DIR)"
