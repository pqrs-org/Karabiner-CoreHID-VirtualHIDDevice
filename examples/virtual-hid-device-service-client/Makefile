all:
	xcodegen generate
	xcodebuild -configuration Release -alltargets SYMROOT="$(CURDIR)/build"

clean:
	rm -rf virtual-hid-device-service-client.xcodeproj
	rm -rf build

run:
	sudo ./build/Release/virtual-hid-device-service-client
