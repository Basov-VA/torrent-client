#include "byte_tools.h"
#include "peer_connect.h"
#include "message.h"
#include "thread_safe_io.h"
#include <iostream>
#include <sstream>
#include <utility>
#include <cassert>
#include <thread>

using namespace std::chrono_literals;

PeerConnect::PeerConnect(std::atomic<int>& peerscounter, const Peer& peer, const TorrentFile &tf, std::string selfPeerId, PieceStorage& pieceStorage):
    peerscounter_(peerscounter),
    tf_(tf),
    socket_(peer.ip, peer.port, 15000ms, 15000ms),
    selfPeerId_(std::move(selfPeerId)),
    peerinfo(peer),
    piecesAvailability_(""),
    terminated_(false),
    choked_(true),
    pieceStorage_(pieceStorage),
    pendingBlock_(false),
    failed_(false) {}

void PeerConnect::Run(std::atomic<int>& cntstart, std::atomic<int>& cntend, std::atomic<int>& cntbegin) {
    bool shouldTerminate = true;
    bool connectionEstablished;
    try {
        ++cntbegin;
        ThreadSafeIO::Print("Trying to establish connection to peer " + peerinfo.ip + ":" + std::to_string(peerinfo.port));
        connectionEstablished = EstablishConnection(cntstart);
        if (connectionEstablished) {
            ThreadSafeIO::Print("Connection established to peer");
            ThreadSafeIO::Print("Starting Main Loop");
            ++peerscounter_;
            MainLoop();
            shouldTerminate = false;
        } else {
            failed_ = true;
            ThreadSafeIO::PrintError("Failed to establish connection to peer");
        }
        
    } catch (const std::exception& e) {
        ThreadSafeIO::PrintError("Error in PeerConnect::Run: " + std::string(e.what()));
        failed_ = true;
    }
    
    if (connectionEstablished) {
        --peerscounter_;
    }
    ++cntend;
    
    if (shouldTerminate) {
        Terminate();
    }
}

bool PeerConnect::EstablishConnection(std::atomic<int>& check) {
    try {
        PerformHandshake();
        ReceiveBitfield();
        SendInterested();
        
        ++check;
        return true;
        
    } catch (const std::exception& e) {
        ThreadSafeIO::PrintError("EstablishConnection failed: " + std::string(e.what()));
        failed_ = true;
        return false;
    }
}

void PeerConnect::PerformHandshake() {
    this->socket_.EstablishConnection();
    std::string pstr = "BitTorrent protocol";
    std::string reserved = "00000000";
    std::string infohash_ = this->tf_.infoHash;
    std::string peerId = this->selfPeerId_;
    std::string handshake = std::string(1, '\x13') + pstr + reserved + infohash_ + peerId;

    this->socket_.SendData(handshake);
    std::string ans_from_another = this->socket_.ReceiveData(68);  // 1 + 19 + 8 + 20 + 20 = 68
    
    if (ans_from_another.size() < 68) {
        throw std::runtime_error("Handshake response too short");
    }
    
    if (ans_from_another[0] != '\x13') {
        throw std::runtime_error("Invalid protocol string length");
    }
    
    if (ans_from_another.substr(1, 19) != "BitTorrent protocol") {
        throw std::runtime_error("Invalid protocol string");
    }
    
    std::string received_info_hash = ans_from_another.substr(28, 20);
    if (received_info_hash != this->tf_.infoHash) {
        throw std::runtime_error("InfoHashes don't match");
    }
    peerId_ = ans_from_another.substr(48, 20);
}

void PeerConnect::ReceiveBitfield() {    
    auto startTime = std::chrono::steady_clock::now();
    auto timeout = 10s;
    while (std::chrono::steady_clock::now() - startTime < timeout) {
        std::string header = this->socket_.ReceiveData(5);
        
        if (header.size() < 5) {
            continue;
        }
        
        uint32_t length = BytesToInt(header.substr(0, 4));
        MessageId id = static_cast<MessageId>(static_cast<unsigned char>(header[4]));
        
        ThreadSafeIO::Debug("PeerConnect", "Message length: " + std::to_string(length) + ", ID: " + std::to_string(static_cast<int>(id)));
        
        if (length == 0) {
            continue;
        }
        
        std::string payload;
        if (length > 1) {
            payload = this->socket_.ReceiveData(length - 1);
        }
        
        switch (id) {
            case MessageId::BitField:
            ThreadSafeIO::Debug("PeerConnect", "Bitfield received, size: " + std::to_string(payload.size()) + " bytes");
                this->piecesAvailability_ = PeerPiecesAvailability(payload);
                return;
                
            case MessageId::Unchoke:
                this->choked_ = false;
                ThreadSafeIO::Debug("PeerConnect", "Unchoke received");
                break;
                
            case MessageId::Choke:
                this->choked_ = true;
                break;
                
            case MessageId::Have:
                if (payload.size() >= 4) {
                    uint32_t piece_index = BytesToInt(payload.substr(0, 4));
                    piecesAvailability_.SetPieceAvailability(piece_index);
                }
                break;
                
            default:
                break;
        }

        if (id == MessageId::BitField) {
            this->piecesAvailability_ = PeerPiecesAvailability(payload);
            ThreadSafeIO::Debug("PeerConnect", "Bitfield received, size: " + std::to_string(payload.size()) + " bytes");
            return;
        } else if (id == MessageId::Unchoke) {
            this->choked_ = false;
            ThreadSafeIO::Debug("PeerConnect", "Unchoke received");
        } else if (static_cast<uint8_t>(id) == 20) {
            ThreadSafeIO::Debug("PeerConnect", "Extended message received and ignored, length: " + std::to_string(length));
        } else {
            ThreadSafeIO::Debug("PeerConnect", "Unexpected message ID: " + std::to_string(static_cast<int>(id)) + ", continuing...");
        }
    }
    
    throw std::runtime_error("Failed to receive bitfield after multiple attempts");
}

void PeerConnect::Terminate() {
    if (terminated_.load()) return;
    ThreadSafeIO::Debug("PeerConnect", "Terminate connection to " + peerinfo.ip + ":" + std::to_string(peerinfo.port));
    terminated_.store(true);
    if (pieceInProgress_ != nullptr) {
        pieceStorage_.AddPieceToQueue(pieceInProgress_);
        pieceInProgress_ = nullptr;
    }
}

void PeerConnect::SendInterested() {
    ThreadSafeIO::Debug("PeerConnect", "Sending INTERESTED message");
    std::string ans = IntToBytes(1) + static_cast<char>(MessageId::Interested);
    this->socket_.SendData(ans);
}

void PeerConnect::SendKeepAlive() {
    try {
        std::string keepAlive = IntToBytes(0); // Keep-alive
        this->socket_.SendData(keepAlive);
    } catch (const std::exception& e) {
        ThreadSafeIO::Debug("PeerConnect", "Failed to send keep-alive: " + std::string(e.what()));
    }
}

void PeerConnect::MainLoop() {
    auto lastKeepAlive = std::chrono::steady_clock::now();
    auto lastActivity = std::chrono::steady_clock::now();    
    while (!terminated_.load()) {
        try {

            if (std::chrono::steady_clock::now() - lastKeepAlive > 120s) {
                SendKeepAlive();
                lastKeepAlive = std::chrono::steady_clock::now();
            }
            
            if (std::chrono::steady_clock::now() - lastActivity > 60s) {
                ThreadSafeIO::Debug("PeerConnect", "Connection timeout - no activity");
                break;
            }
            std::string message = this->socket_.ReceiveData();
            lastActivity = std::chrono::steady_clock::now();
            Message parsed_msg = Message::Parse(message);
            
            switch (parsed_msg.id) {
                case MessageId::Unchoke:
                    ThreadSafeIO::Debug("PeerConnect", "Received MessageID Unchoke");
                    choked_ = false;
                    break;
                    
                case MessageId::Choke:
                    ThreadSafeIO::Debug("PeerConnect", "Received MessageID Choke");
                    choked_ = true;
                    break;
                    
                case MessageId::Have: {
                    ThreadSafeIO::Debug("PeerConnect", "Received Have message");
                    if (parsed_msg.payload.size() >= 4) {
                        uint32_t piece_index = BytesToInt(parsed_msg.payload.substr(0, 4));
                        piecesAvailability_.SetPieceAvailability(piece_index);
                        if (pieceStorage_.IsPieceNeeded(piece_index) && !choked_ && !pendingBlock_) {
                            RequestSpecificPiece(piece_index);
                        }
                    }
                    break;
                }
                    
                case MessageId::Piece: {
                    ThreadSafeIO::Debug("PeerConnect", "Received Piece message");
                    if (parsed_msg.payload.size() >= 8) {
                        uint32_t piece_index = BytesToInt(parsed_msg.payload.substr(0, 4));
                        uint32_t offset = BytesToInt(parsed_msg.payload.substr(4, 4));
                        std::string block_data = parsed_msg.payload.substr(8);
                        
                        ThreadSafeIO::Debug("PeerConnect", "Piece " + std::to_string(piece_index) + " offset " + std::to_string(offset) + " size " + std::to_string(block_data.size()));
                        
                        if (pieceInProgress_ && pieceInProgress_->GetIndex() == piece_index) {
                            pieceInProgress_->SaveBlock(offset, block_data);
                            if (pieceInProgress_->AllBlocksRetrieved()) {
                                ThreadSafeIO::Print("Piece " + std::to_string(piece_index) + " fully downloaded!");
                                pieceStorage_.PieceProcessed(pieceInProgress_);
                                pieceInProgress_ = nullptr;
                            }
                        }
                        pendingBlock_ = false;
                    }
                    break;
                }

                default:
                    if (static_cast<uint8_t>(parsed_msg.id) == 20) {
                        ThreadSafeIO::Debug("PeerConnect", "Extended message received and ignored");
                    } else {
                        ThreadSafeIO::Debug("PeerConnect", "Received unhandled message type: " + std::to_string(static_cast<int>(parsed_msg.id)));
                    }
                    break;
            }

            if (!choked_ && !pendingBlock_) {
                RequestPiece();
            }
            
        } catch (const std::exception& e) {
            if (pieceInProgress_ != nullptr) {
                pieceStorage_.AddPieceToQueue(pieceInProgress_);
                pieceInProgress_ = nullptr;
            }
            pendingBlock_ = false;
            ThreadSafeIO::PrintError("Error in MainLoop: " + std::string(e.what()));
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }
}

void PeerConnect::RequestPiece() {
    if (pieceInProgress_ == nullptr) {
        PiecePtr piece = pieceStorage_.GetNextPieceToDownload();
        
        while (piece != nullptr && !piecesAvailability_.IsPieceAvailable(piece->GetIndex())) {
            pieceStorage_.AddPieceToQueue(piece);
            piece = pieceStorage_.GetNextPieceToDownload();
        }
        
        pieceInProgress_ = piece;
        if (pieceInProgress_ == nullptr) {
            Terminate();
            return;
        }
    }

    Block* block = pieceInProgress_->FirstMissingBlock();
    if (block == nullptr) {
        pieceInProgress_ = nullptr;
        return;
    }
    
    pendingBlock_ = true;
    
    std::string payload = IntToBytes(block->piece) +
                         IntToBytes(block->offset) + 
                         IntToBytes(block->length);
    
    std::string message = IntToBytes(1 + payload.size()) + 
                         static_cast<char>(MessageId::Request) + 
                         payload;
    
    socket_.SendData(message);
}

void PeerConnect::RequestSpecificPiece(size_t pieceIndex) {
    if (pieceInProgress_ != nullptr) {
        return;
    }
    
    size_t pieceLength = (pieceIndex == tf_.pieceHashes.size() - 1) 
                        ? tf_.length % tf_.pieceLength 
                        : tf_.pieceLength;
    
    PiecePtr piece = std::make_shared<Piece>(pieceIndex, pieceLength, tf_.pieceHashes[pieceIndex]);
    pieceInProgress_ = piece;
    
    Block* block = pieceInProgress_->FirstMissingBlock();
    if (block == nullptr) {
        pieceInProgress_ = nullptr;
        return;
    }
    
    pendingBlock_ = true;
    
    std::string payload = IntToBytes(block->piece) +
                         IntToBytes(block->offset) + 
                         IntToBytes(block->length);
    
    std::string message = IntToBytes(1 + payload.size()) + 
                         static_cast<char>(MessageId::Request) + 
                         payload;
    
    socket_.SendData(message);
    
    ThreadSafeIO::Debug("PeerConnect", "Requested specific piece " + std::to_string(pieceIndex) + 
                       " from peer " + peerinfo.ip);
}



PeerPiecesAvailability::PeerPiecesAvailability(){};

PeerPiecesAvailability::PeerPiecesAvailability(std::string bitfield):
    bitfield_(bitfield){}

bool PeerPiecesAvailability::IsPieceAvailable(size_t pieceIndex) const {
    return this->bitfield_[pieceIndex / 8] & (1 << (7 - (pieceIndex % 8)));
}

void PeerPiecesAvailability::SetPieceAvailability(size_t pieceIndex) {
    this->bitfield_[pieceIndex / 8] = this->bitfield_[pieceIndex / 8] | (1 << (7 - (pieceIndex % 8)));
}

size_t PeerPiecesAvailability::Size() const {
    size_t ans = 0;
    for(size_t i = 0; i < this->bitfield_.size(); ++i)
    {
        uint8_t byte = bitfield_[i];
        for(size_t j = 0; j < 8; ++j)
        {
            ans += (byte >> j) & 1;
        }
    }
    return ans;
}

bool PeerConnect::Failed() const {
    return failed_;
}