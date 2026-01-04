#include "message.h"
#include "byte_tools.h"
#include <iostream>

Message Message::Init(MessageId id, const std::string& payload) {
    return Message(id, payload.size(), payload);
}

Message::Message(MessageId id, size_t payload_size, const std::string& payload)
    : id(id), payload(payload) {
    this->messageLength = 1 + payload_size;
}

Message Message::Parse(const std::string& messageString) {
    if (messageString.empty()) {
        return Message(MessageId::KeepAlive, 0, "");
    }
    
    if (messageString.size() < 1) {
        throw std::runtime_error("Message too short: no message ID");
    }
    
    uint8_t message_id_byte = static_cast<uint8_t>(messageString[0]);
    MessageId id = static_cast<MessageId>(message_id_byte);
    
    if (message_id_byte > 20) {
        throw std::runtime_error("Invalid message ID: " + std::to_string(message_id_byte));
    }
    
    std::string payload = messageString.substr(1);
    size_t payload_size = payload.size();
    
    switch (id) {
        case MessageId::Choke:
        case MessageId::Unchoke:
        case MessageId::Interested:
        case MessageId::NotInterested:
            if (payload_size != 0) {
                throw std::runtime_error("Message " + std::to_string(message_id_byte) + 
                                       " should not have payload, but got " + 
                                       std::to_string(payload_size) + " bytes");
            }
            break;
            
        case MessageId::Have:
            if (payload_size != 4) {
                throw std::runtime_error("Have message should have 4 bytes payload, but got " + 
                                       std::to_string(payload_size));
            }
            break;
            
        case MessageId::BitField:
            if (payload_size < 1) {
                throw std::runtime_error("BitField message payload too short: " + 
                                       std::to_string(payload_size));
            }
            break;
            
        case MessageId::Request:
        case MessageId::Cancel:
            if (payload_size != 12) {
                throw std::runtime_error("Request/Cancel message should have 12 bytes payload, but got " + 
                                       std::to_string(payload_size));
            }
            break;
            
        case MessageId::Piece:
            if (payload_size < 8) {
                throw std::runtime_error("Piece message payload too short: " + 
                                       std::to_string(payload_size));
            }
            break;
            
        case MessageId::Port:
            if (payload_size != 2) {
                throw std::runtime_error("Port message should have 2 bytes payload, but got " + 
                                       std::to_string(payload_size));
            }
            break;
            
        default:
            break;
    }
    
    const size_t MAX_PAYLOAD_SIZE = 16 * 1024 * 1024;
    if (payload_size > MAX_PAYLOAD_SIZE) {
        throw std::runtime_error("Payload too large: " + std::to_string(payload_size) + 
                               " bytes (max: " + std::to_string(MAX_PAYLOAD_SIZE) + ")");
    }
    
    return Message(id, payload_size, payload);
}

std::string Message::ToString() const {
    if (this->id == MessageId::KeepAlive) {
        return IntToBytes(0);
    }
    uint32_t length = 1 + this->payload.size();
    return IntToBytes(length) + static_cast<char>(this->id) + this->payload;
}