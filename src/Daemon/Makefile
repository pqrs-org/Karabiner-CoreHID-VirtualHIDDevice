DAEMON_NAME = Karabiner-CoreHID-VirtualHIDDevice-Daemon

all:
	$(MAKE) -C ../../vendor/vendor/src/spdlog-build
	bash ../../scripts/update_version.sh
	xcodegen generate
	xcodebuild -project "$(DAEMON_NAME).xcodeproj" -configuration Release -alltargets SYMROOT="$(CURDIR)/build"

clean:
	rm -rf *.xcodeproj
	rm -rf build

xcode:
	open "$(DAEMON_NAME).xcodeproj"

codesign:
	cd .. && bash scripts/codesign.sh
