#include "torrent_file.h"
#include "bencode.h"
#include <vector>
#include <openssl/sha.h>
#include <fstream>
#include <variant>
#include <sstream>
#include <iostream>
#include "thread_safe_io.h"

TorrentFile LoadTorrentFile(const std::string& filename) {
    ThreadSafeIO::Print("start load torrent file");
    std::ifstream file(filename, std::ios::binary);
    std::stringstream buf;
    buf << file.rdbuf();
    std::string data = buf.str();
    file.close();

    TorrentFile TrFile;
    size_t position = 0;
    ThreadSafeIO::Print("data size = " + std::to_string(data.size()));
    ThreadSafeIO::Print("first 200 letters " + data.substr(0, std::min(200, (int)data.size())));

    auto root_dict = Bencode::BenCode_Dictionary::parse(data.c_str(), data.size(), position);
    ThreadSafeIO::Print("Created root_dict");

    // announce
    if (auto a = std::dynamic_pointer_cast<Bencode::BenCode_String>(root_dict->getValue("announce")))
        TrFile.announce = a->getData();
    ThreadSafeIO::Print("Succesfully get announce from root_dict");

    // comment
    try {
        TrFile.comment = std::dynamic_pointer_cast<Bencode::BenCode_String>(root_dict->getValue("comment"))->getData();
        ThreadSafeIO::Print("Succesfully get comment from root_dict");
    } catch (...) {
        ThreadSafeIO::Print("No comment in torrent (not critical)");
    }

    // info
    auto info_dict = std::dynamic_pointer_cast<Bencode::BenCode_Dictionary>(root_dict->getValue("info"));
    ThreadSafeIO::Print("Got info dict");

    // piece length
    TrFile.pieceLength = std::dynamic_pointer_cast<Bencode::BenCode_Integer>(info_dict->getValue("piece length"))->getData();
    ThreadSafeIO::Print("Succesfully get pieceLength");

    // name
    try {
        TrFile.name = std::dynamic_pointer_cast<Bencode::BenCode_String>(info_dict->getValue("name"))->getData();
        ThreadSafeIO::Print("Succesfully get name: " + TrFile.name);
    } catch (...) {
        ThreadSafeIO::Print("No name field found");
    }

    // pieces
    TrFile.pieceHashes = Bencode::GetPieceHashes(root_dict);
    ThreadSafeIO::Print("Succesfully get pieceHashes");

    // length
    try {
        TrFile.length = std::dynamic_pointer_cast<Bencode::BenCode_Integer>(
            info_dict->getValue("length"))->getData();
        ThreadSafeIO::Print("Single-file torrent, length=" + std::to_string(TrFile.length));
    } catch (...) {
        try {
            auto files_list = std::dynamic_pointer_cast<Bencode::BenCode_List>(
                info_dict->getValue("files"));
            if (files_list && files_list->getSize() > 0) {
                auto first_file_dict = std::dynamic_pointer_cast<Bencode::BenCode_Dictionary>(
                    files_list->getValue(0));
                TrFile.length = std::dynamic_pointer_cast<Bencode::BenCode_Integer>(
                    first_file_dict->getValue("length"))->getData();
                ThreadSafeIO::Print("Multi-file torrent, first file length=" + std::to_string(TrFile.length));
            } else {
                ThreadSafeIO::Print("Files list empty");
            }
        } catch (...) {
            ThreadSafeIO::Print("No length or files info found");
        }
    }

    // info hash
    TrFile.infoHash = Bencode::GetInfoHash(*root_dict);
    ThreadSafeIO::Print("Succesfully get infoHash");

    return TrFile;
}