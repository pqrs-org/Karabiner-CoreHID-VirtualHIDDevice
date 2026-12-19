DAEMON_NAME = Karabiner-CoreHID-VirtualHIDDevice-Daemon

all:
	bash ../../scripts/update_version.sh
	xcodebuild -project "$(DAEMON_NAME).xcodeproj" -configuration Release -alltargets SYMROOT="$(CURDIR)/build" $(XCODEBUILD_FLAGS)

clean:
	rm -rf build

xcode:
	open "$(DAEMON_NAME).xcodeproj"

codesign:
	cd .. && bash scripts/codesign.sh
