APP_NAME = Karabiner-CoreHID-VirtualHIDDevice-SMAppServiceExample
DAEMON_NAME = Karabiner-CoreHID-VirtualHIDDevice-Daemon
VERSION = $(shell head -n 1 ../../version)
BUILT_APP = build/Release/Karabiner-CoreHID-VirtualHIDDevice-SMAppServiceExample.app
INSTALLED_APP = /Applications/Karabiner-CoreHID-VirtualHIDDevice-SMAppServiceExample.app
SERVICE_MANAGER = /Applications/Karabiner-CoreHID-VirtualHIDDevice-SMAppServiceExample.app/Contents/MacOS/Karabiner-CoreHID-VirtualHIDDevice-SMAppServiceExample

define uninstall_app
if [ -e "$(INSTALLED_APP)" ]; then \
	"$(SERVICE_MANAGER)" unregister || exit $$?; \
	sudo rm -rf "$(INSTALLED_APP)"; \
fi
endef

.PHONY: all prepare-daemon install uninstall

all: prepare-daemon
	bash ../../scripts/update_version.sh
	rm -rf build/launchd "$(BUILT_APP)"
	bash ../../scripts/render_launchd_plists.sh "$(CURDIR)/build/launchd" "$(INSTALLED_APP)/Contents/Helpers"
	xcodebuild -project "$(APP_NAME).xcodeproj" -configuration Release -alltargets SYMROOT="$(CURDIR)/build" $(XCODEBUILD_FLAGS)
	mkdir -p "$(BUILT_APP)/Contents/Library/LaunchDaemons"
	ditto "build/launchd/LaunchDaemons/org.pqrs.Karabiner-CoreHID-VirtualHIDDevice-Daemon.plist" "$(BUILT_APP)/Contents/Library/LaunchDaemons/org.pqrs.Karabiner-CoreHID-VirtualHIDDevice-Daemon.plist"
	SRCROOT="$(CURDIR)" TARGET_BUILD_DIR="$(CURDIR)/build/Release" CONTENTS_FOLDER_PATH="$(APP_NAME).app/Contents" bash scripts/embed-daemon.sh
ifneq ($(SKIP_CODESIGN),1)
	$(MAKE) codesign
endif

prepare-daemon:
	rm -rf build/daemon
	mkdir -p build/daemon
ifdef DAEMON_APP
	ditto "$(DAEMON_APP)" "build/daemon/$(DAEMON_NAME).app"
else
	ditto -x -k "../../dist/Karabiner-CoreHID-VirtualHIDDevice-$(VERSION).zip" build/daemon
endif
	test -x "build/daemon/$(DAEMON_NAME).app/Contents/MacOS/$(DAEMON_NAME)"

# The sample removes the previous installation before registering the new one.
# An installation or registration failure after removal requires a manual reinstall.
install: all
	@set -eu; \
		staging_dir=$$(sudo mktemp -d "/Applications/.$(APP_NAME).XXXXXXXX"); \
		trap 'sudo rm -rf "$$staging_dir"' EXIT; \
		staged_app="$$staging_dir/$(APP_NAME).app"; \
		sudo ditto --noacl "$(BUILT_APP)" "$$staged_app"; \
		sudo chown -R root:wheel "$$staged_app"; \
		sudo chmod -R go-w "$$staged_app"; \
		$(uninstall_app); \
		sudo mv "$$staged_app" "/Applications/"
	"$(SERVICE_MANAGER)" register
	"$(SERVICE_MANAGER)" status

uninstall:
	@$(uninstall_app)

clean:
	rm -rf build

xcode:
	open "$(APP_NAME).xcodeproj"

codesign:
	bash scripts/codesign.sh
