#include "tcp_connect.h"
#include "byte_tools.h"

#include <poll.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <stdexcept>
#include <cstring>
#include <iostream>
#include <chrono>
#include <netinet/in.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/poll.h>
#include <limits>
#include <utility>

const std::string &TcpConnect::GetIp() const {
    return ip_;
}

int TcpConnect::GetPort() const {
    return port_;
}

TcpConnect::TcpConnect(std::string ip, int port, std::chrono::milliseconds connectTimeout, std::chrono::milliseconds readTimeout):
    ip_(ip),
    port_(port),
    connectTimeout_(connectTimeout),
    readTimeout_(readTimeout),
    sock_(-1),
    status_(SocketStatus::NotInitialized){}


void TcpConnect::setSocketNonBlocking(int sockfd, bool nonBlocking) const {
    int flags = fcntl(sockfd, F_GETFL, 0);
    if (flags == -1) {
        ThreadSafeIO::PrintError("fcntl F_GETFL failed for socket " + std::to_string(sockfd));

        throw std::runtime_error("fcntl F_GETFL failed");
    }
    
    if (nonBlocking) {
        flags |= O_NONBLOCK;
    } else {
        flags &= ~O_NONBLOCK;
    }
    
    if (fcntl(sockfd, F_SETFL, flags) == -1) {
        ThreadSafeIO::PrintError("fcntl F_SETFL failed for socket " + std::to_string(sockfd));
        throw std::runtime_error("fcntl F_SETFL failed");
    }
}

void TcpConnect::EstablishConnection(){
    ThreadSafeIO::Debug("TcpConnect", "Establishing connection to " + ip_ + ":" + std::to_string(port_));
    sock_ = socket(AF_INET, SOCK_STREAM, 0);
    if(sock_ == -1) {
        ThreadSafeIO::PrintError("Can't create socket for " + ip_ + ":" + std::to_string(port_));
        throw std::runtime_error("cant create socket in establish connection");
    }

    sockaddr_in peer_addr;
    memset(&peer_addr, 0, sizeof(peer_addr));
    peer_addr.sin_family = AF_INET;
    peer_addr.sin_port = htons(port_);
    if (inet_pton(AF_INET, ip_.c_str(), &peer_addr.sin_addr) <= 0) {
        close(sock_);
        sock_ = -1;
        ThreadSafeIO::PrintError("Invalid IP address: " + ip_);
        throw std::runtime_error("Invalid IP address: " + ip_);
    }
    setSocketNonBlocking(sock_, true);
    int connect_res = connect(sock_, (struct sockaddr*)&peer_addr, sizeof(peer_addr));
    if(!connect_res)
    {
        setSocketNonBlocking(sock_, false);
        status_ = SocketStatus::Connected;
        ThreadSafeIO::Debug("TcpConnect", "Successfully connected to " + ip_ + ":" + std::to_string(port_));
        return;
    }

    pollfd pfd;
    pfd.fd = sock_;
    pfd.events = POLLOUT;
    
    int ret = poll(&pfd, 1, connectTimeout_.count());
    if (ret == 0) {
        close(sock_);
        sock_ = -1;
        ThreadSafeIO::PrintError("Connection timeout to " + ip_ + ":" + std::to_string(port_) + 
                               " after " + std::to_string(connectTimeout_.count()) + "ms");
        throw std::runtime_error("Connection timeout after " + std::to_string(connectTimeout_.count()) + "ms");
    } else if (ret < 0) {
        close(sock_);
        sock_ = -1;
        ThreadSafeIO::PrintError("Poll error for " + ip_ + ":" + std::to_string(port_) + 
                               ": " + strerror(errno));
        throw std::runtime_error("Poll error: " + std::string(strerror(errno)));
    }

    if (pfd.revents & POLLOUT) {
        int error = 0;
        socklen_t error_len = sizeof(error);
        if (getsockopt(sock_, SOL_SOCKET, SO_ERROR, &error, &error_len) == -1) {
            close(sock_);
            sock_ = -1;
            ThreadSafeIO::PrintError("getsockopt failed for " + ip_ + ":" + std::to_string(port_) + 
                                   ": " + strerror(errno));
            throw std::runtime_error("getsockopt failed: " + std::string(strerror(errno)));
        }
        
        if (error != 0) {
            close(sock_);
            sock_ = -1;
            ThreadSafeIO::PrintError("Connection failed to " + ip_ + ":" + std::to_string(port_) + 
                                   ": " + strerror(error));
            throw std::runtime_error("Connection failed: " + std::string(strerror(error)));
        }
        setSocketNonBlocking(sock_, false);
        status_ = SocketStatus::Connected;
    } else {
        close(sock_);
        ThreadSafeIO::PrintError("Unexpected poll event for " + ip_ + ":" + std::to_string(port_) + 
                               ": " + std::to_string(pfd.revents));
        sock_ = -1;
        throw std::runtime_error("Unexpected poll event: " + std::to_string(pfd.revents));
    }

}

void TcpConnect::SendData(const std::string& data) const {
    if(status_ != SocketStatus::Connected)
    {
        ThreadSafeIO::PrintError("Attempt to send data on disconnected socket to " + ip_ + ":" + std::to_string(port_));
        throw std::runtime_error("Socket is not connected");
    }
    ThreadSafeIO::Debug("TcpConnect", "Sending " + std::to_string(data.size()) + 
                       " bytes to " + ip_ + ":" + std::to_string(port_));
    const char* buf = data.c_str();
    int left_data_size = data.size();
    while(left_data_size)
    {
        int sended = send(sock_, buf, left_data_size, 0);
        if(sended < 0){
            ThreadSafeIO::PrintError("Failed sending data to " + ip_ + ":" + std::to_string(port_) + 
                                   ": " + strerror(errno));
            throw std::runtime_error("Failed sending data");
        }
        left_data_size -= sended;
        buf += sended;
    }

    ThreadSafeIO::Debug("TcpConnect", "Successfully sent " + std::to_string(data.size()) + 
                       " bytes to " + ip_ + ":" + std::to_string(port_));
}

bool TcpConnect::recieveFullData(char* buf, size_t size) const
    {
        size_t total_received = 0;
    
        ThreadSafeIO::Debug("TcpConnect", "Receiving " + std::to_string(size) + 
                       " bytes from " + ip_ + ":" + std::to_string(port_));

        while (total_received < size) {
            pollfd pfd{};
            pfd.fd = sock_;
            pfd.events = POLLIN;
            
            int timeout_ms = static_cast<int>(readTimeout_.count());
            int ret = poll(&pfd, 1, timeout_ms);
            
            if (ret == 0) {
                ThreadSafeIO::PrintError("Read timeout from " + ip_ + ":" + std::to_string(port_) + 
                                   " after " + std::to_string(readTimeout_.count()) + "ms");
                throw std::runtime_error("Read timeout after " + std::to_string(readTimeout_.count()) + "ms");
            } else if (ret < 0) {
                ThreadSafeIO::PrintError("Poll error in receive from " + ip_ + ":" + std::to_string(port_) + 
                                   ": " + strerror(errno));
                throw std::runtime_error("Poll error in receive: " + std::string(strerror(errno)));
            }
            
            if (pfd.revents & POLLIN) {
                ssize_t received = recv(sock_, buf + total_received, size - total_received, 0);
                if (received < 0) {
                    ThreadSafeIO::PrintError("Receive error from " + ip_ + ":" + std::to_string(port_) + 
                                       ": " + strerror(errno));
                    throw std::runtime_error("Receive error: " + std::string(strerror(errno)));
                } else if (!received) {
                    ThreadSafeIO::Debug("TcpConnect", "Connection closed by peer " + ip_ + ":" + std::to_string(port_));
                    return false;
                }
                total_received += received;
            } else if (pfd.revents & (POLLERR | POLLHUP)) {
                ThreadSafeIO::PrintError("Socket error in receive from " + ip_ + ":" + std::to_string(port_));
                throw std::runtime_error("Socket error in receive");
            }
        }
        ThreadSafeIO::Debug("TcpConnect", "Successfully received " + std::to_string(size) + 
                       " bytes from " + ip_ + ":" + std::to_string(port_));
        return true;
    }

std::string TcpConnect::ReceiveData(size_t bufferSize) const {
    if(status_ != SocketStatus::Connected) {
        ThreadSafeIO::PrintError("Attempt to receive data on disconnected socket from " + ip_ + ":" + std::to_string(port_));
        throw std::runtime_error("Socket is not connected");
    }
    
    if(bufferSize == 0){
        ThreadSafeIO::Debug("TcpConnect", "Receiving variable-length data from " + ip_ + ":" + std::to_string(port_));
        char dataSizeBuf[4];
        if(!recieveFullData(dataSizeBuf, 4)) {
            ThreadSafeIO::PrintError("Failed to receive data size from " + ip_ + ":" + std::to_string(port_));
            throw std::runtime_error("Failed to receive data size");
        }
        
        uint32_t len = BytesToInt(std::string_view(dataSizeBuf, 4));
        
        if (len == 0) {
            ThreadSafeIO::Debug("TcpConnect", "Received keep-alive message from " + ip_ + ":" + std::to_string(port_));
            return "";  // Keep-alive
        }
        
        if (len > 100000000) {
            ThreadSafeIO::PrintError("Message too large from " + ip_ + ":" + std::to_string(port_) + 
                                   ": " + std::to_string(len) + " bytes");
            throw std::runtime_error("Message too large: " + std::to_string(len));
        }
        
        ThreadSafeIO::Debug("TcpConnect", "Receiving payload of " + std::to_string(len) + 
                           " bytes from " + ip_ + ":" + std::to_string(port_));

        std::string data(len, 0);
        if(!recieveFullData(&data[0], len)){
            ThreadSafeIO::PrintError("Failed to receive payload data from " + ip_ + ":" + std::to_string(port_));
            throw std::runtime_error("Failed to receive payload data");
        }
        ThreadSafeIO::Debug("TcpConnect", "Successfully received variable-length data (" + 
                           std::to_string(len) + " bytes) from " + ip_ + ":" + std::to_string(port_));
        return data;
    }


    ThreadSafeIO::Debug("TcpConnect", "Receiving fixed-size data (" + std::to_string(bufferSize) + 
                       " bytes) from " + ip_ + ":" + std::to_string(port_));
    std::string data(bufferSize, 0);
    if(!recieveFullData(&data[0], bufferSize)){
        ThreadSafeIO::PrintError("Failed to receive data with specified buffer size from " + 
                               ip_ + ":" + std::to_string(port_));
        throw std::runtime_error("Failed to receive data with specified buffer size");
    }

    ThreadSafeIO::Debug("TcpConnect", "Successfully received fixed-size data (" + 
                       std::to_string(bufferSize) + " bytes) from " + ip_ + ":" + std::to_string(port_));
    return data;
}

void TcpConnect::CloseConnection(){
    if (sock_ != -1) {
        ThreadSafeIO::Debug("TcpConnect", "Closing connection to " + ip_ + ":" + std::to_string(port_));
        close(sock_);
        sock_ = -1;
    }
    status_ = SocketStatus::Closed;
}

TcpConnect::~TcpConnect() {
    if(status_ != SocketStatus::Closed)
    {
        ThreadSafeIO::Debug("TcpConnect", "Auto-closing connection to " + ip_ + ":" + std::to_string(port_) + " in destructor");
        TcpConnect::CloseConnection();
    }
}

