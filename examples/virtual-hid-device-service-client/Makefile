all:
	xcodebuild -project virtual-hid-device-service-client.xcodeproj -configuration Release -alltargets SYMROOT="$(CURDIR)/build" $(XCODEBUILD_FLAGS)

clean:
	rm -rf build

run:
	sudo ./build/Release/virtual-hid-device-service-client
