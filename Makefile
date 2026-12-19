VERSION = $(shell head -n 1 version)
DIST_ZIP = dist/Karabiner-CoreHID-VirtualHIDDevice-$(VERSION).zip

CLANG_FORMAT_FILES = \
	'*.h' \
	'*.hpp' \
	'*.hpp.in' \
	'*.cpp' \
	':(exclude)vendor/**'

FORMAT_VENDOR_EXCLUDES = ':(exclude)vendor/**' ':(exclude)**/vendor/**'

all:
	@echo 'Type `make notarized-app`'

.PHONY: build check-staple notarized-app

build:
	$(MAKE) -C src/Daemon

clean:
	git clean -x -f -d *

clean-launch-services-database:
	$(MAKE) -C tools/clean-launch-services-database

check-staple:
	@bash scripts/distribution.sh check-staple "$(DIST_ZIP)"

.PHONY: format clang-format swift-format shell-format ruff-format prettier-format xcode-project-format

.PHONY: format
format: clang-format swift-format shell-format ruff-format prettier-format xcode-project-format
	clang-format -i -- vendor/pqrs-vendor-lock.json

xcode-project-format:
	find src examples tests -name build -prune -o -type f -name '*.xcproj' -print0 | xargs -0 -n 1 sh -c 'xcrun xcprojformatter --update "$$(dirname "$$0")"'

clang-format:
	git ls-files -z -- $(CLANG_FORMAT_FILES) | xargs -0 clang-format -i

swift-format:
	git ls-files -z -- '*.swift' ':(exclude)vendor/**' | xargs -0 swift-format -i

shell-format:
	git ls-files -z -- '*.sh' $(FORMAT_VENDOR_EXCLUDES) | xargs -0 -r shfmt -w -i 4 -ci

ruff-format:
	git ls-files -z -- '*.py' $(FORMAT_VENDOR_EXCLUDES) | xargs -0 -r ruff format

prettier-format:
	git ls-files -z -- '*.md' '*.json' '*.yml' '*.yaml' .clang-format .swift-format \
		$(FORMAT_VENDOR_EXCLUDES) ':(exclude)**/*.icon/**' | \
		xargs -0 -r prettier --write

swiftlint:
	swiftlint

notarized-app: build
	$(MAKE) -C src/Daemon codesign
	bash scripts/distribution.sh archive-and-notarize "$(DIST_ZIP)"
	say "notarization completed"
