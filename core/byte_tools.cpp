#include "byte_tools.h"
#include <string>
#include <openssl/sha.h>
#include <vector>

uint32_t BytesToInt(std::string_view bytes) {
    if (bytes.size() != 4) {
        throw std::runtime_error("BytesToInt requires exactly 4 bytes");
    }
    
    uint32_t result = 0;
    result = (static_cast<uint8_t>(bytes[0]) << 24) |
             (static_cast<uint8_t>(bytes[1]) << 16) |
             (static_cast<uint8_t>(bytes[2]) << 8) |
             (static_cast<uint8_t>(bytes[3]));
    return result;
}
std::string IntToBytes(int val)
{
    std::string ans;
    ans.resize(4);
    ans[0] = (val >> 24) & 0xFF;
    ans[1] = (val >> 16) & 0xFF;
    ans[2] = (val >> 8) & 0xFF;
    ans[3] = (val >> 0) & 0xFF;
    return ans;
}

std::string CalculateSHA1(const std::string& msg) {
    unsigned char hash[20];
    SHA1((const unsigned char *) msg.c_str(), msg.length(), hash);
    std::string result;
    for (int i = 0; i < 20; i++) {
        result += hash[i];
    }
    return result;
}

std::string HexEncode(const std::string& input) {
    std::string ans = "";
    for(int i = 0; i < input.size(); ++i) {
        uint8_t ch = static_cast<uint8_t> (input[i]);
        ans += (ch / 16 < 10 ? '0' + ch / 16 : 'a' + (ch / 16 - 10));
        ans += (ch % 16 < 10 ? '0' + ch % 16 : 'a' + (ch % 16 - 10));
    }
    return ans;
}