#include "byte_tools.h"
#include "piece.h"
#include <iostream>
#include <algorithm>
#include <cmath>

Piece::Piece(size_t index, size_t length, std::string hash):
    index_(index),
    length_(length),
    hash_(std::move(hash)),
    blocks_(){
        Block block;
        block.piece = index_;
        block.length = length_;
        block.status = Block::Status::Missing;
        block.data = "";
        size_t cur_offset = 0;
        while(cur_offset < length) {
            block.offset = cur_offset;
            block.length = block.offset + BLOCK_SIZE <= length ? BLOCK_SIZE : length_ - block.offset;
            blocks_.emplace_back(block);
            cur_offset += BLOCK_SIZE;
        }

        ThreadSafeIO::Debug("Piece", "Created piece " + std::to_string(index_) + 
                           " with " + std::to_string(blocks_.size()) + " blocks, total length: " + 
                           std::to_string(length_));
    }

bool Piece::HashMatches() const {
    bool matches = Piece::GetDataHash() == hash_;
    if(matches) {
        ThreadSafeIO::Debug("Piece", "Hash verified for piece " + std::to_string(index_));
    }
    else {
        ThreadSafeIO::Debug("Piece", "Hash mismatch for piece " + std::to_string(index_) + 
                           " - expected: " + hash_.substr(0, 8) + "...");
    }
    return matches;
}


Block* Piece::FirstMissingBlock() {
    for(auto& block : blocks_) {
        if(block.status == Block::Status::Missing) {
            block.status = Block::Status::Pending;
            ThreadSafeIO::Debug("Piece", "First missing block found for piece " + 
                               std::to_string(index_) + " at offset " + std::to_string(block.offset) +
                               ", length: " + std::to_string(block.length));
            return &block;
        }
    }
    ThreadSafeIO::Debug("Piece", "No missing blocks found for piece " + std::to_string(index_));
    return NULL;
}

size_t Piece::GetIndex() const {
    return index_;
}

void Piece::SaveBlock(size_t blockOffset, std::string data) {
    ThreadSafeIO::Debug("Piece", "Saving block for piece " + std::to_string(index_) + 
                       " at offset " + std::to_string(blockOffset) + 
                       ", data size: " + std::to_string(data.size()));
    for(auto& block : blocks_) {
        if(block.offset == blockOffset) {
            if (block.status != Block::Status::Pending) {
                ThreadSafeIO::PrintError("Block at offset " + std::to_string(blockOffset) + 
                                       " has unexpected status: " + std::to_string(static_cast<int>(block.status)));
                }
                block.data = std::move(data);
                block.status = Block::Status::Retrieved;
                ThreadSafeIO::Debug("Piece", "Block saved for piece " + std::to_string(index_) + 
                                " at offset " + std::to_string(blockOffset));
                return;
            }
    }
    ThreadSafeIO::PrintError("Cannot find block in piece " + std::to_string(index_) + 
                            " with offset " + std::to_string(blockOffset));
    throw std::runtime_error("Cant find block in arr with such offset");
}

bool Piece::AllBlocksRetrieved() const {
    for(size_t i = 0; i < blocks_.size(); ++i) {
        if(blocks_[i].status != Block::Status::Retrieved) {
            ThreadSafeIO::Debug("Piece", "Piece " + std::to_string(index_) + 
                               " - Block " + std::to_string(i) + 
                               " at offset " + std::to_string(blocks_[i].offset) + 
                               " not retrieved. Status: " + 
                               std::to_string(static_cast<int>(blocks_[i].status)));
            return false;
        }
    }
    if(HashMatches()) {
        ThreadSafeIO::Debug("Piece", "All " + std::to_string(blocks_.size()) + 
                           " blocks retrieved for piece " + std::to_string(index_) + 
                           ", hash verified");
        return true;
    }
    else {
        ThreadSafeIO::PrintError("Piece " + std::to_string(index_) + 
                                " - HASH MISMATCH! Expected: " + hash_.substr(0, 16) + 
                                ", Got: " + GetDataHash().substr(0, 16));
        return false;
    }
}

std::string Piece::GetData() const {
    std::string res;
    for(const auto& block : blocks_) {
        res += block.data;
    }
    ThreadSafeIO::Debug("Piece", "GetData for piece " + std::to_string(index_) + 
                       " returning " + std::to_string(res.size()) + " bytes");
    return res;
}

std::string Piece::GetDataHash() const {
    ThreadSafeIO::Debug("Piece", "Calculated hash for piece " + std::to_string(index_));
    return CalculateSHA1(GetData());
}

const std::string& Piece::GetHash() const {
    return hash_;
}

void Piece::Reset() {
    ThreadSafeIO::Debug("Piece", "Resetting piece " + std::to_string(index_));
    for(auto& block : blocks_) {
        block.data.clear();
        block.status = Block::Status::Missing;
    }
    ThreadSafeIO::Debug("Piece", "Piece " + std::to_string(index_) + " reset completed");
}
