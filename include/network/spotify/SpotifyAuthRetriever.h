#ifndef SPOTIFYAUTHRETRIEVER_H
#define SPOTIFYAUTHRETRIEVER_H

#include "Logger.h"
#include "SpotifyAuth.h"
#include "SpotifyAuthInterceptor.h"
#include "NetworkRequest.h"

#include <QUrl>
#include <QEventLoop>
#include <QtWebEngineCore>

#include <iostream>
#include <regex>

class SpotifyAuthRetriever
{
    public:
        static SpotifyAuth GetAuth(const std::string& url);
    private:
        static inline const std::string USER_AGENT = "Mozilla/5.0 (Linux x86_64; rv:149.0) Firefox/149.0";
        static inline const std::string PLAYLIST_QUERY_REGEX = "\"fetchPlaylist\",\"query\",\"(.*?)\"";
        static inline const unsigned int TIMEOUT_MS = 20000;
};

#endif