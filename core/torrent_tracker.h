#pragma once

#include <string>
#include "torrent_file.h"
#include "peer.h"

static std::string PercentEncodeBytes(const std::string &data);
static std::string UrlEncode(const std::string &value);

class TorrentTracker {
public:
    /*
     * url - адрес трекера, берется из поля announce в .torrent-файле
     */
    TorrentTracker(const std::string& url);

    /*
     * Получить список пиров у трекера и сохранить его для дальнейшей работы.
     * Запрос пиров происходит посредством HTTP GET запроса, данные передаются в формате bencode.
     * Такой же формат использовался в .torrent файле.
     * Подсказка: посмотрите, что было написано в main.cpp в домашнем задании torrent-file
     *
     * tf: структура с разобранными данными из .torrent файла из предыдущего домашнего задания.
     * peerId: id, под которым представляется наш клиент.
     * port: порт, на котором наш клиент будет слушать входящие соединения (пока что мы не слушаем и на этот порт никто
     *  не сможет подключиться).
     */
    void UpdatePeers(const TorrentFile& tf, std::string peerId, int port);

    /*
     * Отдает полученный ранее список пиров
     */
    const std::vector<Peer>& GetPeers() const;

    std::string get_str_peers_dlya_daunov(std::string ben_code_string);

private:
    std::string url_;
    std::vector<Peer> peers_;
};
