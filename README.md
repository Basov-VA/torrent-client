# Torrent Client Prototype

A command-line torrent client written in C++.

## Usage

```bash
# Show help
./cmake-build/torrent_client_prototype --help

# Download torrent
./cmake-build/torrent_client_prototype resources/example.torrent

# Download to specific directory
./cmake-build/torrent_client_prototype -d ./my_downloads resources/example.torrent

# Verbose output
./cmake-build/torrent_client -v -d ./downloads resources/example.torrent

# Download all torrent files from resources/
./cmake-build/torrent_client --test-all