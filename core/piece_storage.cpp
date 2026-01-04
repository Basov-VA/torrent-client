#include "piece_storage.h"
#include "piece.h"
#include <filesystem>

PieceStorage::PieceStorage(const TorrentFile& tf, const std::filesystem::path& outputDirectory):
    remainPieces_(),
    tf_(tf),
    outputDirectory_(outputDirectory),
    out_(),
    isOutputFileOpen_(false),
    piecesSavedToDiscIndicesSet_(),
    piecesSavedToDiscIndicesVector_(),
    mutex_(),
    totalPiecesCnt_(tf.pieceHashes.size()),
    piecesInProgressCnt_(0)
{
    std::filesystem::create_directories(outputDirectory);

    std::filesystem::path filePath = outputDirectory / tf_.name;
    out_.open(filePath, std::ios::binary | std::ios::out);
    if(!out_.is_open()) {
        throw std::runtime_error("can't open output file: " + filePath.string());
    }

    out_.seekp(tf.length - 1);
    out_.put(0);
    out_.flush();
    out_.seekp(0);

    isOutputFileOpen_ = true;

    size_t cnt_pieces = tf.pieceHashes.size();
    for(size_t i = 0; i < cnt_pieces; ++i)
    {
        size_t cur_length = (i == cnt_pieces - 1) ? tf.length % tf.pieceLength : tf.pieceLength;
        if (i == cnt_pieces - 1 && tf.length % tf.pieceLength == 0) {
            cur_length = tf.pieceLength;
        }
        remainPieces_.push(std::make_shared<Piece>(i, cur_length, tf.pieceHashes[i]));
    }
    
    ThreadSafeIO::Print("PieceStorage initialized. Total pieces: " + std::to_string(totalPiecesCnt_) +
                       ", File: " + filePath.string());
}

PiecePtr PieceStorage::GetNextPieceToDownload() {
    std::lock_guard<std::mutex> lock(mutex_);
    if(remainPieces_.empty()) return nullptr;
    PiecePtr piece = remainPieces_.front();
    remainPieces_.pop();
    ++piecesInProgressCnt_;
    return piece;
}

void PieceStorage::PieceProcessed(const PiecePtr& piece) {
    if(!piece->HashMatches()){
        ThreadSafeIO::PrintError("Different hashes in piece " + std::to_string(piece->GetIndex()) + ", re-queueing for download");
        AddPieceToQueue(piece);
        return;
    }
    SavePieceToDisk(piece);
}

bool PieceStorage::QueueIsEmpty() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return remainPieces_.empty();
}

size_t PieceStorage::TotalPiecesCount() const {
    return totalPiecesCnt_;
}

void PieceStorage::AddPieceToQueue(const PiecePtr& ptr) {
    std::lock_guard<std::mutex> lock(mutex_);
    ptr->Reset();
    remainPieces_.push(ptr);
    if (piecesInProgressCnt_ > 0) {
        --piecesInProgressCnt_;
    } else {
        piecesInProgressCnt_ = 0;
    }
}

void PieceStorage::SavePieceToDisk(const PiecePtr& piece) {
    std::lock_guard<std::mutex> lock(mutex_);

    if (!isOutputFileOpen_ || !out_.is_open()) {
        ThreadSafeIO::PrintError("Output file is not open, cannot save piece " + std::to_string(piece->GetIndex()));
        piece->Reset();
        remainPieces_.push(piece);
        if (piecesInProgressCnt_ > 0) --piecesInProgressCnt_;
        return;
    }

    try {
        size_t pieceIndex = piece->GetIndex();
        size_t filePosition = pieceIndex * tf_.pieceLength;
        const auto& pieceData = piece->GetData();

        out_.seekp(filePosition);
        out_.write(reinterpret_cast<const char*>(pieceData.data()), pieceData.size());

        if (!out_.good()) {
            throw std::runtime_error("Write operation failed");
        }

        out_.flush();

        piecesSavedToDiscIndicesSet_.insert(pieceIndex);
        piecesSavedToDiscIndicesVector_.push_back(pieceIndex);

        if (piecesInProgressCnt_ > 0) {
            --piecesInProgressCnt_;
        } else {
            piecesInProgressCnt_ = 0;
        }

        ThreadSafeIO::Print("Piece " + std::to_string(pieceIndex) + " successfully saved to disk. " +
                           "Position: " + std::to_string(filePosition) + ", Size: " + std::to_string(pieceData.size()) + " bytes");

    } catch (const std::exception& e) {
        ThreadSafeIO::PrintError("Error saving piece " + std::to_string(piece->GetIndex()) + ": " + e.what());
        piece->Reset();
        remainPieces_.push(piece);
        if (piecesInProgressCnt_ > 0) --piecesInProgressCnt_;
    }
}

void PieceStorage::CloseOutputFile() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (out_.is_open()) {
        out_.close();
        isOutputFileOpen_ = false;
        ThreadSafeIO::Print("Output file closed");
    }
}

std::vector<size_t> PieceStorage::GetPiecesSavedToDiscIndices() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return piecesSavedToDiscIndicesVector_;
}

size_t PieceStorage::PiecesInProgressCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return piecesInProgressCnt_;
}

size_t PieceStorage::PiecesSavedToDiscCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return piecesSavedToDiscIndicesSet_.size();
}

bool PieceStorage::IsPieceNeeded(size_t pieceIndex) const {
    std::lock_guard<std::mutex> lock(mutex_);
    
    if (piecesSavedToDiscIndicesSet_.count(pieceIndex) > 0) {
        return false; // Уже скачан
    }
    
    std::queue<PiecePtr> tempQueue = remainPieces_;
    while (!tempQueue.empty()) {
        if (tempQueue.front()->GetIndex() == pieceIndex) {
            return true;
        }
        tempQueue.pop();
    }
    
    return true;
}

PieceStorage::~PieceStorage() {
    CloseOutputFile();
    ThreadSafeIO::Print("PieceStorage destroyed");
}