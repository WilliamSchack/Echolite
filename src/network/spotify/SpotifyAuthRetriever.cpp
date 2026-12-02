#include "SpotifyAuthRetriever.h"

SpotifyAuth SpotifyAuthRetriever::GetAuth(const std::string& url)
{
    QCoreApplication* app = QCoreApplication::instance();
    if (app == nullptr || QCoreApplication::closingDown()) {
        Logger::Warning("Could not retrieve spotify auth: QCoreApplication is not running");
        return SpotifyAuth();
    }

    SpotifyAuth auth;
    bool foundAll = false;
    std::string mobileJsUrl = "";

    auto retrieveOnMainThread = [&]() {
        if (QCoreApplication::closingDown())
            return;

        std::unique_ptr<QWebEngineProfile> webProfile = std::make_unique<QWebEngineProfile>();
        webProfile->setHttpUserAgent(QString::fromStdString(USER_AGENT));

        std::unique_ptr<SpotifyAuthInterceptor> interceptor = std::make_unique<SpotifyAuthInterceptor>();
        webProfile->setUrlRequestInterceptor(interceptor.get());

        std::unique_ptr<QWebEnginePage> webPage = std::make_unique<QWebEnginePage>(webProfile.get());

        // Connect before loading so we cannot miss ValuesRetrieved
        QEventLoop loop;
        QObject::connect(interceptor.get(), &SpotifyAuthInterceptor::ValuesRetrieved, &loop, &QEventLoop::quit, Qt::QueuedConnection);
        QObject::connect(app, &QCoreApplication::aboutToQuit, &loop, &QEventLoop::quit);
        QTimer::singleShot(TIMEOUT_MS, &loop, &QEventLoop::quit);

        webPage->load(QUrl(QString::fromStdString(url)));
        loop.exec();

        // Stop page and detach interceptor before tearing down QWebEngine objects
        webPage->triggerAction(QWebEnginePage::Stop);
        webProfile->setUrlRequestInterceptor(nullptr);
        foundAll = interceptor->CopyValues(auth.Authorization, auth.ClientToken, mobileJsUrl);

        webPage.reset();
        webProfile.reset();
        interceptor.reset();
    };

    if (QThread::currentThread() != app->thread()) {
        QMetaObject::invokeMethod(app, retrieveOnMainThread, Qt::BlockingQueuedConnection);
    } else {
        retrieveOnMainThread();
    }

    if (!foundAll || mobileJsUrl.empty()) {
        Logger::Warning("Could not retrieve spotify auth");
        return SpotifyAuth();
    }

    // Get mobile js for playlist query sha256Hash, cannot get response body from QWebEnginePage so this is the next best thing
    NetworkRequest mobileJsRequest;
    mobileJsRequest.Url = mobileJsUrl;
    mobileJsRequest.SetHeader("User-Agent", USER_AGENT);
    mobileJsRequest.SetHeader("Accept-Encoding", "gzip");

    NetworkResponse mobileJsResponse = mobileJsRequest.Get();
    std::string mobileJs = mobileJsResponse.Body;
    if (mobileJs.empty()) {
        Logger::Warning("Could not retrieve spotify auth: mobile js response was empty");
        return SpotifyAuth();
    }

    std::smatch matches;
    if (!std::regex_search(mobileJs, matches, std::regex(PLAYLIST_QUERY_REGEX))) {
        Logger::Warning("Could not retrieve spotify auth: playlist query hash not found");
        return SpotifyAuth();
    }
    auth.PlaylistQueryHash = matches[1];

    return auth;
}
