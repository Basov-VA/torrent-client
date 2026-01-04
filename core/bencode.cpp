#include "bencode.h"
#include "thread_safe_io.h"
#include <string>
#include <unordered_map>
#include <utility>
#include <openssl/sha.h>
#include <iostream>
#include <sstream>
#include <cctype>

// ===========================================================
// SHA1 utility
// ===========================================================
void sha1(const char *data, size_t length, unsigned char *hash) {
    SHA1((const unsigned char *) data, length, hash);
}

// ===========================================================
// Helper: skip non-bencode bytes (for dirty .torrent files)
// ===========================================================
inline void skip_invalid_bytes(const char* data, size_t length, size_t& pos) {
    while (pos < length) {
        unsigned char c = data[pos];
        if (std::isdigit(c) || c == 'i' || c == 'l' || c == 'd' || c == 'e')
            break;
        pos++;
    }
}

namespace Bencode {

// ===========================================================
// Base BenCode class
// ===========================================================
std::shared_ptr<BenCode> BenCode::parse(const char* data, size_t length, size_t& pos) {
    skip_invalid_bytes(data, length, pos);

    if (pos >= length)
        throw std::runtime_error("Unexpected end of input at position " + std::to_string(pos));

    char current = data[pos];

    switch (current) {
        case 'i': return BenCode_Integer::parse(data, length, pos);
        case 'l': return BenCode_List::parse(data, length, pos);
        case 'd': return BenCode_Dictionary::parse(data, length, pos);
        default:
            if (std::isdigit(current))
                return BenCode_String::parse(data, length, pos);
            throw std::runtime_error(
                std::string("Unexpected character '") + current + "' at position " + std::to_string(pos));
    }
}

// ===========================================================
// Integer
// ===========================================================
BenCode_Integer::BenCode_Integer(int64_t data): data_(data) {}

int64_t BenCode_Integer::getData() const { return data_; }

std::string BenCode_Integer::getStr() const {
    return "i" + std::to_string(data_) + "e";
}

std::shared_ptr<BenCode_Integer> BenCode_Integer::parse(const char* data, size_t length, size_t& pos) {
    skip_invalid_bytes(data, length, pos);
    if (pos >= length || data[pos] != 'i')
        throw std::runtime_error("Expected integer at pos " + std::to_string(pos));
    pos++;

    size_t start = pos;
    while (pos < length && data[pos] != 'e') pos++;
    if (pos >= length) throw std::runtime_error("Unterminated integer");

    std::string num_str(data + start, pos - start);
    pos++;

    if (num_str.empty()) num_str = "0";
    return std::make_shared<BenCode_Integer>(std::stoll(num_str));
}

// ===========================================================
// String
// ===========================================================
BenCode_String::BenCode_String(std::string data): data_(std::move(data)) {}

std::string BenCode_String::getData() const { return data_; }

std::string BenCode_String::getStr() const {
    return std::to_string(data_.length()) + ":" + data_;
}

std::shared_ptr<BenCode_String> BenCode_String::parse(const char* data, size_t length, size_t& pos) {
    skip_invalid_bytes(data, length, pos);

    while (pos < length && !std::isdigit(data[pos])) {
        pos++;
    }

    if (pos >= length || !std::isdigit(data[pos])) {
        throw std::runtime_error("No key length");
    }

    size_t start = pos;
    while (pos < length && data[pos] != ':') {
        if (!std::isdigit(data[pos])) {
            throw std::runtime_error("Invalid string length at pos " + std::to_string(pos));
        }
        pos++;
    }

    if (pos >= length)
        throw std::runtime_error("Unterminated string length");

    std::string len_str(data + start, pos - start);
    size_t str_len = 0;
    try {
        str_len = std::stoull(len_str);
    } catch (...) {
        str_len = 0;
    }

    pos++;

    if (pos + str_len > length)
        str_len = length - pos;

    std::string val(data + pos, str_len);
    pos += str_len;

    return std::make_shared<BenCode_String>(val);
}


// ===========================================================
// List
// ===========================================================
uint64_t BenCode_List::getSize() const { return list_data_.size(); }

std::shared_ptr<BenCode> BenCode_List::getValue(size_t index) const {
    if (index >= list_data_.size())
        throw std::runtime_error("Index out of range");
    return list_data_[index];
}

void BenCode_List::addValue(std::shared_ptr<BenCode> el) {
    list_data_.push_back(std::move(el));
}

std::string BenCode_List::getStr() const {
    std::string s = "l";
    for (auto &x : list_data_)
        s += x->getStr();
    return s + "e";
}

std::shared_ptr<BenCode_List> BenCode_List::parse(const char* data, size_t length, size_t& pos) {
    skip_invalid_bytes(data, length, pos);
    if (pos >= length || data[pos] != 'l')
        throw std::runtime_error("Expected list at pos " + std::to_string(pos));
    pos++;

    auto lst = std::make_shared<BenCode_List>();
    while (pos < length && data[pos] != 'e') {
        auto val = BenCode::parse(data, length, pos);
        lst->addValue(val);
    }
    if (pos < length) pos++;
    return lst;
}

// ===========================================================
// Dictionary
// ===========================================================
uint64_t BenCode_Dictionary::getSize() const { return dict_data_.size(); }

std::shared_ptr<BenCode> BenCode_Dictionary::getValue(const std::string &key) const {
    auto it = dict_data_.find(key);
    if (it == dict_data_.end())
        throw std::runtime_error("No key " + key);
    return it->second;
}

std::string BenCode_Dictionary::getStr() const {
    std::string res = "d";
    for (const auto &el : dict_data_) {
        res += BenCode_String(el.first).getStr();
        res += el.second->getStr();
    }
    res += "e";
    return res;
}

void BenCode_Dictionary::setValue(const std::string &key, std::shared_ptr<BenCode> val) {
    dict_data_[key] = std::move(val);
}

std::shared_ptr<BenCode_Dictionary> BenCode_Dictionary::parse(const char* data, size_t length, size_t& pos) {
    skip_invalid_bytes(data, length, pos);
    if (pos >= length || data[pos] != 'd')
        throw std::runtime_error("Expected dict at pos " + std::to_string(pos));
    pos++;

    auto dict = std::make_shared<BenCode_Dictionary>();
    while (pos < length && data[pos] != 'e') {
        skip_invalid_bytes(data, length, pos);
        if (pos >= length) break;

        std::shared_ptr<BenCode_String> key;
        try {
            key = BenCode_String::parse(data, length, pos);
        } catch (...) {
            // пропускаем некорректный ключ
            skip_invalid_bytes(data, length, pos);
            continue;
        }

        if (!key) break;
        std::string key_str = key->getData();

        skip_invalid_bytes(data, length, pos);
        auto val = BenCode::parse(data, length, pos);
        dict->setValue(key_str, val);
    }

    if (pos < length && data[pos] == 'e')
        pos++;

    return dict;
}

// ===========================================================
// Extra functions
// ===========================================================
std::vector<Peer> ParsePeers(std::string ben_code_string) {
    ThreadSafeIO::Print("Start to parse peers");
    //std::cout << "Start to parse peers" << std::endl;
    size_t pos = 0;

    try {
        auto dict = BenCode_Dictionary::parse(ben_code_string.c_str(), ben_code_string.size(), pos);
        auto peers_value = dict->getValue("peers");
        auto peers_string = std::dynamic_pointer_cast<BenCode_String>(peers_value);
        if (!peers_string) return {};

        std::string peersStr = peers_string->getData();
        std::vector<Peer> res;
        for (size_t i = 0; i + 5 < peersStr.size(); i += 6) {
            std::string ip =
                std::to_string((uint8_t)peersStr[i]) + "." +
                std::to_string((uint8_t)peersStr[i+1]) + "." +
                std::to_string((uint8_t)peersStr[i+2]) + "." +
                std::to_string((uint8_t)peersStr[i+3]);
            int port = ((uint8_t)peersStr[i+4] << 8) | (uint8_t)peersStr[i+5];
            res.emplace_back(ip, port);
        }
        return res;
    } catch (const std::exception &e) {
        std::cout << "Error parsing peers: " << e.what() << std::endl;
        return {};
    }
}

std::vector<std::string> GetPieceHashes(const std::shared_ptr<BenCode_Dictionary> &dict) {
    std::string s = std::dynamic_pointer_cast<BenCode_String>(
        std::dynamic_pointer_cast<BenCode_Dictionary>(
            dict->getValue("info"))->getValue("pieces"))->getData();
    std::vector<std::string> res;
    for (size_t i = 0; i + 20 <= s.size(); i += 20)
        res.emplace_back(s.substr(i, 20));
    return res;
}

std::string GetInfoHash(const BenCode_Dictionary &FullInfo) {
    auto info_value = FullInfo.getValue("info");
    std::string encoded = info_value->getStr();

    unsigned char hash_arr[20];
    SHA1((const unsigned char*)encoded.c_str(), encoded.size(), hash_arr);

    std::string res;
    for (int i = 0; i < 20; i++) res += hash_arr[i];
    ThreadSafeIO::Print("Info hash (hex): ");
    //std::cout << "Info hash (hex): ";
    // for (int i = 0; i < 20; i++)
    //     printf("%02x", (unsigned char)res[i]);
    // std::cout << std::endl;
    std::string infoHashHex;
    for (int i = 0; i < 20; i++) {
        char buf[3];
        snprintf(buf, sizeof(buf), "%02x", (unsigned char)res[i]);
        infoHashHex += buf;
    }
    ThreadSafeIO::Print("Info hash (hex): " + infoHashHex);


    return res;
}

} // namespace Bencode
