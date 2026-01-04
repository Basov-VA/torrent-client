all: compile

compile:
	cmake -S . -B cmake-build
	cd cmake-build && make

run: compile
	./cmake-build/torrent_client --help

test-download: compile
	./cmake-build/torrent_client -d ./test_download resources/example.torrent

test-verbose: compile
	./cmake-build/torrent_client -v -d ./test_download resources/example.torrent

clean:
	rm -rf cmake-build downloads test_download

.PHONY: all compile run test-download test-verbose clean