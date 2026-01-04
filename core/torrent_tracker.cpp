// torrent_tracker.cpp
#include "torrent_tracker.h"
#include "bencode.h"
#include "byte_tools.h"
#include <cpr/cpr.h>
#include "thread_safe_io.h"

#include <iostream>
#include <sstream>
#include <iomanip>
#include <stdexcept>
#include <chrono>
#include <algorithm>


static std::string PercentEncodeBytes(const std::string &data) {
    std::ostringstream out;
    out << std::uppercase << std::hex;
    for (unsigned char c : data) {
        out << '%' << std::setw(2) << std::setfill('0') << static_cast<int>(c);
    }
    return out.str();
}

static std::string UrlEncode(const std::string &value) {
    std::ostringstream escaped;
    escaped << std::uppercase << std::hex;
    for (unsigned char c : value) {
        if ((c >= 'A' && c <= 'Z') ||
            (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') {
            escaped << c;
        } else {
            escaped << '%' << std::setw(2) << std::setfill('0') << static_cast<int>(c);
        }
    }
    return escaped.str();
}

TorrentTracker::TorrentTracker(const std::string &url): url_(url) {}

void TorrentTracker::UpdatePeers(const TorrentFile &tf, std::string peerId, int port) {
    ThreadSafeIO::Print("Connecting to tracker: " + url_);
    std::string infoHashHex;
    for (unsigned char c : tf.infoHash) {
        char buf[3];
        snprintf(buf, sizeof(buf), "%02x", c);
        infoHashHex += buf;
    }
    ThreadSafeIO::Print("Info hash (hex): " + infoHashHex);
    ThreadSafeIO::Print("Peer ID: " + peerId);
    ThreadSafeIO::Print("File length: " + std::to_string(tf.length) + " bytes");

    try {
        const std::string encodedInfoHash = PercentEncodeBytes(tf.infoHash);
        const std::string encodedPeerId = UrlEncode(peerId);
        const std::string encodedPort = UrlEncode(std::to_string(port));
        const std::string encodedUploaded = UrlEncode("0");
        const std::string encodedDownloaded = UrlEncode("0");
        const std::string encodedLeft = UrlEncode(std::to_string(tf.length));
        const std::string encodedCompact = UrlEncode("1");
        const std::string encodedEvent = UrlEncode("started");

        std::ostringstream qs;
        qs << (url_.find('?') == std::string::npos ? "?" : "&");
        qs << "info_hash=" << encodedInfoHash;
        qs << "&peer_id=" << encodedPeerId;
        qs << "&port=" << encodedPort;
        qs << "&uploaded=" << encodedUploaded;
        qs << "&downloaded=" << encodedDownloaded;
        qs << "&left=" << encodedLeft;
        qs << "&compact=" << encodedCompact;
        qs << "&event=" << encodedEvent;

        const std::string fullUrl = url_ + qs.str();
        ThreadSafeIO::Print("Tracker request URL (preview): " + (fullUrl.size() > 200 ? fullUrl.substr(0,200) + "..." : fullUrl));

        cpr::Response res = cpr::Get(
            cpr::Url{fullUrl},
            cpr::Header{{"User-Agent", "MyTorrentClient/0.1"}}
        );

        ThreadSafeIO::Print("Tracker response status: " + std::to_string(res.status_code));
        ThreadSafeIO::Print("Response text length: " + std::to_string(res.text.length()));

        if (res.status_code != 200) {
            ThreadSafeIO::Print("Tracker returned HTTP " + std::to_string(res.status_code));
            if (!res.text.empty()) {
                ThreadSafeIO::Print("Response preview: " + res.text.substr(0, std::min(res.text.size(), size_t(200))));
            }
            peers_.clear();
            return;
        }

        if (res.text.empty()) {
            ThreadSafeIO::Print("Empty response from tracker");
            peers_.clear();
            return;
        }

        size_t pos = 0;
        auto response_dict = Bencode::BenCode_Dictionary::parse(res.text.c_str(), res.text.size(), pos);
        if (!response_dict) {
            ThreadSafeIO::Print("Failed to parse tracker response as bencoded dictionary");
            peers_.clear();
            return;
        }

        if (auto peers_val = response_dict->getValue("peers")) {
            peers_ = std::move(Bencode::ParsePeers(res.text));
            ThreadSafeIO::Print("Successfully parsed " + std::to_string(peers_.size()) + " peers");

            for (const auto& peer : peers_) {
                ThreadSafeIO::Print("Peer: " + peer.ip + ":" + std::to_string(peer.port));
            }
        } else {
            ThreadSafeIO::PrintError("No peers field in tracker response");
            peers_.clear();
        }

    } catch (const std::exception &e) {
        ThreadSafeIO::PrintError("Error in tracker request: " + std::string(e.what()));
        peers_.clear();
    } catch (...) {
        ThreadSafeIO::PrintError("Unknown error in tracker request");
        peers_.clear();
    }
}

const std::vector<Peer> &TorrentTracker::GetPeers() const {
    return peers_;
}
