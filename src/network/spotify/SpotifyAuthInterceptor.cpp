#include "SpotifyAuthInterceptor.h"

#include "Logger.h"

void SpotifyAuthInterceptor::interceptRequest(QWebEngineUrlRequestInfo &info)
{
    if (FoundAll)
        return;

    QString url = info.requestUrl().toString();

    if (url.contains("api-partner.spotify.com")) {
        const QHash<QByteArray, QByteArray>& httpHeaders = info.httpHeaders();
        if (httpHeaders.contains("authorization") && Authorization.empty())
            Authorization = info.httpHeaders()["authorization"];
        if (httpHeaders.contains("client-token") && ClientToken.empty())
            ClientToken = info.httpHeaders()["client-token"];
    }

    // Cant get response body, get the url and do another request for the js
    if (url.contains("open.spotifycdn.com/cdn/build/web-player/web-player.") && url.endsWith(".js"))
        MobileJsUrl = info.requestUrl().toString().toStdString();

    if (!Authorization.empty() &&
        !ClientToken.empty() &&
        !MobileJsUrl.empty()) {
        FoundAll = true;
        emit ValuesRetrieved();
    }
}