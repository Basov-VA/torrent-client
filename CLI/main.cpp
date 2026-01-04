#include <iostream>
#include <string>
#include <vector>
#include <cstring>
#include <filesystem>
#include <random>
#include <thread>
#include <algorithm>
#include <atomic>

#include "../core/torrent_tracker.h"
#include "../core/piece_storage.h"
#include "../core/peer_connect.h"
#include "../core/byte_tools.h"
#include "../core/thread_safe_io.h"
#include "../core/torrent_file.h"

namespace fs = std::filesystem;

std::atomic<int> globalPeersCounter(0);
std::atomic<int> globalConnectionsStarted(0);
std::atomic<int> globalConnectionsEnded(0);
std::atomic<int> globalConnectionAttempts(0);

std::string GeneratePeerId() {
    const std::string client_id = "-TS";  // TorrentSimple
    const std::string version = "100";    // Version 1.0.0
    
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<> dis(0, 9);
    
    std::string peer_id = client_id + version + "-";
    
    while (peer_id.length() < 20) {
        peer_id += std::to_string(dis(gen));
    }
    
    if (peer_id.length() > 20) {
        peer_id = peer_id.substr(0, 20);
    }
    
    return peer_id;
}

const std::string PeerId = GeneratePeerId();

void CheckDownloadedPiecesIntegrity(const std::filesystem::path& outputFilename, const TorrentFile& tf, PieceStorage& pieces) {
    pieces.CloseOutputFile();

    if (std::filesystem::file_size(outputFilename) != tf.length) {
        throw std::runtime_error("Output file has wrong size");
    }

    if (pieces.GetPiecesSavedToDiscIndices().size() != pieces.PiecesSavedToDiscCount()) {
        throw std::runtime_error("Cannot determine real amount of saved pieces");
    }

    if (pieces.PiecesSavedToDiscCount() < pieces.TotalPiecesCount()) {
        throw std::runtime_error("Downloaded pieces amount is not enough");
    }

    if (pieces.TotalPiecesCount() != tf.pieceHashes.size() || pieces.TotalPiecesCount() < 200) {
        throw std::runtime_error("Wrong amount of pieces");
    }

    std::vector<size_t> pieceIndices = pieces.GetPiecesSavedToDiscIndices();
    std::sort(pieceIndices.begin(), pieceIndices.end());

    std::ifstream file(outputFilename, std::ios_base::binary);
    for (size_t pieceIndex : pieceIndices) {
        const std::streamoff positionInFile = pieceIndex * tf.pieceLength;
        file.seekg(positionInFile);
        if (!file.good()) {
            throw std::runtime_error("Cannot read from file");
        }
        std::string pieceDataFromFile(tf.pieceLength, '\0');
        file.read(pieceDataFromFile.data(), tf.pieceLength);
        const size_t readBytesCount = file.gcount();
        pieceDataFromFile.resize(readBytesCount);
        const std::string realHash = CalculateSHA1(pieceDataFromFile);

        if (realHash != tf.pieceHashes[pieceIndex]) {
            ThreadSafeIO::PrintError("File piece with index " + std::to_string(pieceIndex) + 
                                   " started at position " + std::to_string(positionInFile) +
                                   " with length " + std::to_string(pieceDataFromFile.length()) + 
                                   " has wrong hash " + HexEncode(realHash) +
                                   ". Expected hash is " + HexEncode(tf.pieceHashes[pieceIndex]));
            throw std::runtime_error("Wrong piece hash");
        }
    }
    ThreadSafeIO::Print_Main_Info("All pieces had been correctly downloaded");
}

bool RunDownloadMultithread(PieceStorage& pieces, const TorrentFile& torrentFile, const std::string& ourId, const TorrentTracker& tracker) {
    using namespace std::chrono_literals;

    std::vector<std::thread> peerThreads;
    std::vector<std::shared_ptr<PeerConnect>> peerConnections;

    for (const Peer& peer : tracker.GetPeers()) {
        peerConnections.emplace_back(std::make_shared<PeerConnect>(
            globalPeersCounter, peer, torrentFile, ourId, pieces
        ));
    }

    peerThreads.reserve(peerConnections.size());

    for (auto& peerConnectPtr : peerConnections) {
        peerThreads.emplace_back(
            [peerConnectPtr]() {
                bool tryAgain = true;
                int attempts = 0;
                do {
                    try {
                        ++attempts;
                        peerConnectPtr->Run(globalConnectionsStarted, globalConnectionsEnded, globalConnectionAttempts);
                    } catch (const std::runtime_error& e) {
                        ThreadSafeIO::PrintError("Runtime error with peer " + peerConnectPtr->peerinfo.ip + 
                                               ": " + e.what());
                    } catch (const std::exception& e) {
                        ThreadSafeIO::PrintError("Exception with peer " + peerConnectPtr->peerinfo.ip + 
                                               ": " + e.what());
                    } catch (...) {
                        ThreadSafeIO::PrintError("Unknown error with peer " + peerConnectPtr->peerinfo.ip);
                    }
                    tryAgain = peerConnectPtr->Failed() && attempts < 3;
                    if (tryAgain) {
                        std::this_thread::sleep_for(1s);
                    }
                } while (tryAgain);
            }
        );
    }

    ThreadSafeIO::Print_Main_Info("Started " + std::to_string(peerThreads.size()) + " threads for peers");
    ThreadSafeIO::Print_Main_Info("Active peers: " + std::to_string(globalPeersCounter) + 
                       ", Started: " + std::to_string(globalConnectionsStarted) + 
                       ", Ended: " + std::to_string(globalConnectionsEnded) + 
                       ", Attempts: " + std::to_string(globalConnectionAttempts));

    auto startTime = std::chrono::steady_clock::now();
    const auto timeout = 12000s;
    auto lastProgressTime = std::chrono::steady_clock::now();
    size_t lastProgressCount = pieces.PiecesSavedToDiscCount();
    auto lastStatsTime = std::chrono::steady_clock::now();
    bool progressStalled = false;
        
    while (pieces.PiecesSavedToDiscCount() < pieces.TotalPiecesCount()) {
        auto currentTime = std::chrono::steady_clock::now();
        
        if (currentTime - startTime > timeout) {
            ThreadSafeIO::Print_Main_Info("Global timeout reached after " + 
                               std::to_string(std::chrono::duration_cast<std::chrono::seconds>(timeout).count()) + 
                               " seconds. Progress: " + std::to_string(pieces.PiecesSavedToDiscCount()) + "/" + 
                               std::to_string(pieces.TotalPiecesCount()) + " pieces");
            break;
        }
        
        if (pieces.PiecesSavedToDiscCount() > lastProgressCount) {
            lastProgressCount = pieces.PiecesSavedToDiscCount();
            lastProgressTime = currentTime;
            progressStalled = false;
        } else if (currentTime - lastProgressTime > 30s) {
            if (!progressStalled) {
                ThreadSafeIO::Print_Main_Info("Progress stalled for 30 seconds. Current progress: " + 
                                  std::to_string(pieces.PiecesSavedToDiscCount()) + "/" + 
                                  std::to_string(pieces.TotalPiecesCount()) + " pieces");
                progressStalled = true;
            }
            
            if ((globalPeersCounter <= 2 || pieces.PiecesInProgressCount() == 0) && 
                currentTime - lastProgressTime > 30s) {
                ThreadSafeIO::Print_Main_Info("Requesting new peers: progress stalled with " + 
                                  std::to_string(globalPeersCounter) + " active peers and " +
                                  std::to_string(pieces.PiecesInProgressCount()) + " pieces in progress");
                
                for (auto& peerConnectPtr : peerConnections) {
                    peerConnectPtr->Terminate();
                }
                
                for (std::thread& thread : peerThreads) {
                    if (thread.joinable()) {
                        thread.join();
                    }
                }

                ThreadSafeIO::Print_Main_Info("Session terminated - requesting new peers");
                return true;
            }
        }
        
        if (globalPeersCounter > 0 && pieces.PiecesInProgressCount() == 0 && 
            currentTime - lastProgressTime > 60s) {
            ThreadSafeIO::Print_Main_Info("Active peers but no progress for 60 seconds, requesting new peers. Active peers: " + std::to_string(globalPeersCounter) + 
                              ", Progress: " + std::to_string(pieces.PiecesSavedToDiscCount()) + "/" + 
                              std::to_string(pieces.TotalPiecesCount()) + " pieces");

            for (auto& peerConnectPtr : peerConnections) {
                peerConnectPtr->Terminate();
            }
            
            for (std::thread& thread : peerThreads) {
                if (thread.joinable()) {
                    thread.join();
                }
            }

            ThreadSafeIO::Print_Main_Info("Session terminated - no progress with active peers");
            return true;
        }
        
        if (pieces.PiecesInProgressCount() == 0 && globalPeersCounter == 0 && 
            currentTime - lastProgressTime > 20s) {
            ThreadSafeIO::Print_Main_Info("All peer connections dead, requesting new peers. Progress: " + 
                              std::to_string(pieces.PiecesSavedToDiscCount()) + "/" + 
                              std::to_string(pieces.TotalPiecesCount()) + " pieces");

            for (auto& peerConnectPtr : peerConnections) {
                peerConnectPtr->Terminate();
            }
            
            for (std::thread& thread : peerThreads) {
                if (thread.joinable()) {
                    thread.join();
                }
            }

            ThreadSafeIO::Print_Main_Info("Session terminated - all peers disconnected");
            return true;
        }
        
        if (currentTime - lastStatsTime > 5s) {
            auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(currentTime - startTime);
            double progressPercent = (static_cast<double>(pieces.PiecesSavedToDiscCount()) / pieces.TotalPiecesCount()) * 100.0;
            
            ThreadSafeIO::Print_Main_Info("Download progress: " + std::to_string(pieces.PiecesSavedToDiscCount()) + 
                               "/" + std::to_string(pieces.TotalPiecesCount()) + 
                               " pieces (" + std::to_string(static_cast<int>(progressPercent)) + "%), " +
                               "In progress: " + std::to_string(pieces.PiecesInProgressCount()) +
                               ", Active peers: " + std::to_string(globalPeersCounter) +
                               ", Time: " + std::to_string(elapsed.count()) + "s");
            lastStatsTime = currentTime;
        }
        
        std::this_thread::sleep_for(1s);
    }

    auto totalTime = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - startTime);
    double finalProgressPercent = (static_cast<double>(pieces.PiecesSavedToDiscCount()) / pieces.TotalPiecesCount()) * 100.0;
    
    if (pieces.PiecesSavedToDiscCount() == pieces.TotalPiecesCount()) {
        ThreadSafeIO::Print_Main_Info("Download completed successfully! Progress: " + std::to_string(pieces.PiecesSavedToDiscCount()) + "/" + 
                           std::to_string(pieces.TotalPiecesCount()) + " pieces (" + 
                           std::to_string(static_cast<int>(finalProgressPercent)) + "%), " +
                           "Time: " + std::to_string(totalTime.count()) + "s");
    } else {
        ThreadSafeIO::Print_Main_Info("Download terminated. Progress: " + std::to_string(pieces.PiecesSavedToDiscCount()) + "/" + 
                           std::to_string(pieces.TotalPiecesCount()) + " pieces (" + 
                           std::to_string(static_cast<int>(finalProgressPercent)) + "%), " +
                           "Time: " + std::to_string(totalTime.count()) + "s");
    }
    
    ThreadSafeIO::Print_Main_Info("Terminating all peer connections");
    
    for (auto& peerConnectPtr : peerConnections) {
        peerConnectPtr->Terminate();
    }

    for (std::thread& thread : peerThreads) {
        if (thread.joinable()) {
            thread.join();
        }
    }

    ThreadSafeIO::Print_Main_Info("Download session finished");
    return false;
}

void DownloadTorrentFile(const TorrentFile& torrentFile, PieceStorage& pieces, const std::string& ourId) {
    using namespace std::chrono_literals;
    ThreadSafeIO::Print("Connecting to tracker " + torrentFile.announce);
    TorrentTracker tracker(torrentFile.announce);
    bool requestMorePeers = false;
    int trackerAttempts = 0;
    const int maxTrackerAttempts = 5;
    
    do {
        trackerAttempts++;
        try {
            tracker.UpdatePeers(torrentFile, ourId, 12345);
        } catch (const std::exception& e) {
            ThreadSafeIO::PrintError("Tracker error (attempt " + std::to_string(trackerAttempts) + "): " + e.what());
            if (trackerAttempts >= maxTrackerAttempts) {
                ThreadSafeIO::Print_Main_Info("Maximum tracker attempts reached, giving up");
                throw std::runtime_error("Failed to connect to tracker after " + 
                                       std::to_string(maxTrackerAttempts) + " attempts");
            }
            std::this_thread::sleep_for(2s);
            continue;
        }

        if (tracker.GetPeers().empty()) {
            ThreadSafeIO::PrintError("No peers found (attempt " + std::to_string(trackerAttempts) + "). Cannot download a file");
            if (trackerAttempts >= maxTrackerAttempts) {
                ThreadSafeIO::Print_Main_Info("Maximum tracker attempts reached, giving up");
                throw std::runtime_error("No peers found after " + 
                                       std::to_string(maxTrackerAttempts) + " attempts");
            }
            std::this_thread::sleep_for(2s);
            continue;
        }

        if (tracker.GetPeers().size() < 2) {
            ThreadSafeIO::Print("Skipping torrent: only " + std::to_string(tracker.GetPeers().size()) + 
                              " peers found (minimum 3 required)");
            return;
        }

        ThreadSafeIO::Print("Found " + std::to_string(tracker.GetPeers().size()) + " peers");
        for (const Peer& peer : tracker.GetPeers()) {
            ThreadSafeIO::Debug("Download", "Found peer " + peer.ip + ":" + std::to_string(peer.port));
        }

        requestMorePeers = RunDownloadMultithread(pieces, torrentFile, ourId, tracker);
        
        if (requestMorePeers) {
            ThreadSafeIO::Print_Main_Info("Attempting to get new peers from tracker (attempt " + 
                              std::to_string(trackerAttempts) + "/" + std::to_string(maxTrackerAttempts) + ")");
        }
        
    } while (requestMorePeers && trackerAttempts < maxTrackerAttempts);
    
    if (trackerAttempts >= maxTrackerAttempts && requestMorePeers) {
        ThreadSafeIO::Print_Main_Info("Maximum tracker attempts reached, download failed");
        throw std::runtime_error("Maximum tracker attempts reached");
    }
}

// CLI functions
void print_usage(const char* program_name) {
    std::cout << "Usage: " << program_name << " [OPTIONS] <torrent-file>\n";
    std::cout << "Options:\n";
    std::cout << "  -h, --help           Show this help message\n";
    std::cout << "  -d, --directory DIR  Set download directory (default: ./downloads)\n";
    std::cout << "  -v, --verbose        Enable verbose output\n";
    std::cout << "  --version            Show version information\n";
    std::cout << "  --test-all           Test all torrent files in resources directory\n";
}

void print_version() {
    std::cout << "Torrent Client v1.0\n";
}

void show_torrent_info(const TorrentFile& torrentFile) {
    std::cout << "Torrent Information:\n";
    std::cout << "  Name: " << torrentFile.name << "\n";
    std::cout << "  Size: " << torrentFile.length << " bytes\n";
    std::cout << "  Pieces: " << torrentFile.pieceHashes.size() << "\n";
    std::cout << "  Piece length: " << torrentFile.pieceLength << " bytes\n";
    std::cout << "  Announce: " << torrentFile.announce << "\n";
    std::cout << "  Comment: " << torrentFile.comment << "\n";
}

void DownloadSingleTorrent(const std::string& torrent_path, const std::string& output_dir, bool verbose) {
    try {
        if (verbose) {
            std::cout << "Loading torrent file: " << torrent_path << "\n";
            std::cout << "Download directory: " << output_dir << "\n";
        }

        if (!std::filesystem::exists(torrent_path)) {
            throw std::runtime_error("Torrent file not found: " + torrent_path);
        }

        TorrentFile torrentFile = LoadTorrentFile(torrent_path);
        
        show_torrent_info(torrentFile);
        std::cout << "\nStarting download...\n";
        std::cout << "Download directory: " << output_dir << "\n\n";
        std::cout << "Download timeout: 12000 seconds (~3.3 hours)\n";
        std::cout << "Press Ctrl+C to stop download early\n\n";

        if (verbose) {
            ThreadSafeIO::SetLogLevel(LogLevel::DEBUG);
        } else {
            ThreadSafeIO::SetLogLevel(LogLevel::MAIN_INFO);
        }

        PieceStorage pieces(torrentFile, output_dir);
        DownloadTorrentFile(torrentFile, pieces, PeerId);
        
        std::string output_filename = output_dir + "/" + torrentFile.name;
        CheckDownloadedPiecesIntegrity(output_filename, torrentFile, pieces);
        
        std::cout << "\n=== DOWNLOAD COMPLETED SUCCESSFULLY ===\n";
        std::cout << "File saved to: " << output_filename << "\n";
        std::cout << "File size: " << torrentFile.length << " bytes\n";
        std::cout << "Pieces verified: " << torrentFile.pieceHashes.size() << "\n";
        
    } catch (const std::exception& e) {
        std::cerr << "\n=== DOWNLOAD FAILED ===\n";
        std::cerr << "Error: " << e.what() << "\n";
        throw;
    }
}

void TestAllTorrents() {
    ThreadSafeIO::SetLogLevel(LogLevel::MAIN_INFO);
    ThreadSafeIO::Print_Main_Info("Starting BitTorrent client with ID: " + PeerId);
    
    try {
        for (const auto& entry : fs::directory_iterator("resources")) {
            if (entry.path().extension() == ".torrent") {
                ThreadSafeIO::Print_Main_Info("\n=== Processing: " + entry.path().filename().string() + " ===");
                
                TorrentFile torrentFile = LoadTorrentFile(entry.path());
                std::string output_dir = "downloads/" + PeerId;
                fs::create_directories(output_dir);
                
                PieceStorage pieces(torrentFile, output_dir);
                DownloadTorrentFile(torrentFile, pieces, PeerId);
                
                std::string output_filename = output_dir + "/" + torrentFile.name;
                CheckDownloadedPiecesIntegrity(output_filename, torrentFile, pieces);
                
                ThreadSafeIO::Print_Main_Info("Successfully downloaded and verified: " + entry.path().filename().string());
            }
        }
        
        ThreadSafeIO::Print_Main_Info("\n=== DOWNLOAD SESSION COMPLETED ===\n");
        ThreadSafeIO::Print_Main_Info("Total connections started: " + std::to_string(globalConnectionsStarted));
        ThreadSafeIO::Print_Main_Info("Total connections ended: " + std::to_string(globalConnectionsEnded));
        ThreadSafeIO::Print_Main_Info("Total connection attempts: " + std::to_string(globalConnectionAttempts));
        
    } catch (const std::exception& e) {
        ThreadSafeIO::PrintError("Fatal error: " + std::string(e.what()));
        throw;
    }
}

int main(int argc, char* argv[]) {
    std::string torrent_file_path;
    std::string output_dir = "./downloads";
    bool verbose = false;
    bool test_all = false;

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            print_usage(argv[0]);
            return 0;
        }
        else if (strcmp(argv[i], "--version") == 0) {
            print_version();
            return 0;
        }
        else if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "--verbose") == 0) {
            verbose = true;
        }
        else if (strcmp(argv[i], "-d") == 0 || strcmp(argv[i], "--directory") == 0) {
            if (i + 1 < argc) {
                output_dir = argv[++i];
            } else {
                std::cerr << "Error: Download directory not specified\n";
                print_usage(argv[0]);
                return 1;
            }
        }
        else if (strcmp(argv[i], "--test-all") == 0) {
            test_all = true;
        }
        else {
            torrent_file_path = argv[i];
        }
    }

    try {
        if (test_all) {
            std::cout << "Testing all torrent files in resources directory...\n";
            TestAllTorrents();
            std::cout << "\n=== ALL TESTS COMPLETED ===\n";
        }
        else if (!torrent_file_path.empty()) {
            std::filesystem::create_directories(output_dir);
            DownloadSingleTorrent(torrent_file_path, output_dir, verbose);
            std::cout << "\n=== DOWNLOAD SESSION COMPLETED ===\n";
        }
        else {
            std::cerr << "Error: No torrent file specified\n";
            print_usage(argv[0]);
            return 1;
        }
    } catch (const std::exception& e) {
        std::cerr << "\n=== PROGRAM TERMINATED WITH ERROR ===\n";
        std::cerr << "Fatal error: " << e.what() << "\n";
        return 1;
    }

    std::cout << "Program finished successfully.\n";
    return 0;
}