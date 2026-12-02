#include "SpotifyAuthInterceptor.h"

bool SpotifyAuthInterceptor::CopyValues(std::string& authorization, std::string& clientToken, std::string& mobileJsUrl)
{
    std::lock_guard<std::mutex> lock(_mutex);
    if (!_foundAll)
        return false;

    authorization = _authorization;
    clientToken = _clientToken;
    mobileJsUrl = _mobileJsUrl;
    return true;
}

void SpotifyAuthInterceptor::interceptRequest(QWebEngineUrlRequestInfo &info)
{
    bool shouldEmit = false;
    {
        std::lock_guard<std::mutex> lock(_mutex);
        if (_foundAll)
            return;

        QString requestUrl = info.requestUrl().toString();
        if (requestUrl.contains("api-partner.spotify.com")) {
            const QHash<QByteArray, QByteArray> httpHeaders = info.httpHeaders();
            if (httpHeaders.contains("authorization") && _authorization.empty())
                _authorization = httpHeaders.value("authorization").toStdString();
            if (httpHeaders.contains("client-token") && _clientToken.empty())
                _clientToken = httpHeaders.value("client-token").toStdString();
        }

        // Cant get response body, get the url and do another request for the js
        if (requestUrl.contains("open.spotifycdn.com/cdn/build/mobile-web-player/mobile-web-player."))
            _mobileJsUrl = requestUrl.toStdString();

        if (!_authorization.empty() &&
            !_clientToken.empty() &&
            !_mobileJsUrl.empty()) {
            _foundAll = true;
            shouldEmit = true;
        }
    }

    if (shouldEmit)
        emit ValuesRetrieved();
}
