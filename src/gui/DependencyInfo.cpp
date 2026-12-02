#include "DependencyInfo.h"

DependencyInfo::DependencyInfo(std::function<bool()> installedFunction, std::function<bool()> installedOnSystemFunction, std::function<std::string()> getVersionFunction, std::function<bool()> updateAvailableFunction, std::function<std::string()> updateFunction, std::function<std::string()> downloadFunction, std::function<QList<GUIReleaseInfo>(int, int)> getReleasesFunction, QObject* parent)
    : QObject(parent), _installedFunction(installedFunction), _installedOnSystemFunction(installedOnSystemFunction), _getVersionFunction(getVersionFunction), _updateAvailableFunction(updateAvailableFunction), _updateFunction(updateFunction), _downloadFunction(downloadFunction), _getReleasesFunction(getReleasesFunction)
{
    CheckInstalled();
    UpdateVersion();

    if (Config::AutoCheckForUpdates)
        CheckForUpdate();
}

QList<GUIReleaseInfo> DependencyInfo::GetReleases()
{
    return _releases;
}

void DependencyInfo::UpdateReleases(const int& resultsPerPage, const int& page, const bool& useCache)
{
    // TODO: Add view more button
    SetFailedToGetReleases(false);
    SetLoadingReleases(true);

    std::thread([this, resultsPerPage, page, useCache]() {
        QList<GUIReleaseInfo> releases;
        try {
            if (useCache) {
                releases = LoadReleasesCache();
                
                if (releases.size() == 0)
                    releases = _getReleasesFunction(resultsPerPage, page);
            } else {
                releases = _getReleasesFunction(resultsPerPage, page);
            }

            if (releases.size() != 0)
                UpdateReleasesCache(releases);

            for (GUIReleaseInfo& release : releases) {
                std::string body = release.Body.toStdString();

                // Size down headers, they get too big in the gui otherwise
                body = StringUtils::ReplaceAll(release.Body.toStdString(), "# ", "## ");
                body = StringUtils::ReplaceAll(release.Body.toStdString(), "## ", "### ");

                // Angle brackets remove all following text, fix those
                body = StringUtils::ReplaceAll(release.Body.toStdString(), "<", "&lt;");
                body = StringUtils::ReplaceAll(release.Body.toStdString(), ">", "&gt;");

                release.Body = QString::fromStdString(body);
            }
        } catch (const std::exception& e) {
            Logger::Error("Exception while fetching releases for " + _name.toStdString() + ": " + std::string(e.what()));
            releases.clear();
        } catch (...) {
            Logger::Error("Unknown exception while fetching releases for " + _name.toStdString());
            releases.clear();
        }

        // Call gui stuff on the main thread
        QMetaObject::invokeMethod(this, [this, releases]() {
            SetLoadingReleases(false);

            if (releases.size() == 0) {
                SetFailedToGetReleases(true);
            } else {
                _releases = releases;
                emit ReleasesChanged();
            }
        }, Qt::QueuedConnection);
    }).detach();
}

void DependencyInfo::UpdateReleasesCache(const QList<GUIReleaseInfo>& releases)
{
    std::filesystem::path filePath = GetReleasesCachePath();
    if (filePath.empty()) {
        Logger::Warning("Could not load releases cache for " + _name.toStdString() + ", the file path was not found");
        return;
    }

    nlohmann::json json = nlohmann::json::array();
    for (GUIReleaseInfo release : releases) {
        nlohmann::json releaseJson = {
            { "name", release.Name.toStdString() },
            { "body", release.Body.toStdString() }
        };

        json.push_back(releaseJson);
    };

    std::ofstream file(filePath);
    std::string contents = json.dump(4);
    file << contents;
    file.close();
}

QList<GUIReleaseInfo> DependencyInfo::LoadReleasesCache()
{
    std::filesystem::path filePath = GetReleasesCachePath();
    if (filePath.empty()) {
        Logger::Warning("Could not load releases cache for " + _name.toStdString() + ", the file path was not found");
        return {};
    }

    std::ifstream file(filePath);
    if (!file.is_open()) {
        Logger::Warning("Could not open releases cache file at " + FileUtils::PathToUtf8(filePath));
        return {};
    }

    std::string contents = std::string((std::istreambuf_iterator<char>(file)), (std::istreambuf_iterator<char>()));
    file.close();

    if (contents.empty())
        return {};

    // Parse file
    nlohmann::json json;
    try {
        json = nlohmann::json::parse(contents);
    } catch (const std::exception& e) {
        Logger::Warning("Could not parse releases cache for " + _name.toStdString() + ": " + std::string(e.what()));
        return {};
    }

    if (!json.is_array()) {
        Logger::Warning("Could not read releases json for " + _name.toStdString());
        return {};
    }

    QList<GUIReleaseInfo> releases;
    for (const nlohmann::json& releaseJson : json) {
        if (!releaseJson.is_object())
            continue;

        GUIReleaseInfo release;
        std::string name = (releaseJson.contains("name") && releaseJson["name"].is_string()) ? releaseJson["name"].get<std::string>() : "";
        std::string body = (releaseJson.contains("body") && releaseJson["body"].is_string()) ? releaseJson["body"].get<std::string>() : "";
        release.Name = QString::fromStdString(name);
        release.Body = QString::fromStdString(body);

        releases.push_back(release);
    }

    return releases;
}

std::filesystem::path DependencyInfo::GetReleasesCachePath()
{
    if (!_releasesFilePathCache.empty())
        return _releasesFilePathCache;

    std::filesystem::path cachePath = Paths::GetCacheDir();
    if (cachePath.empty())
        return "";

    _releasesFilePathCache = cachePath / (_name.toStdString() + "_Releases.json");
    return _releasesFilePathCache;
}

void DependencyInfo::CheckInstalled()
{
    SetInstalled(_installedFunction());
    SetInstalledOnSystem(_installedOnSystemFunction());
}

void DependencyInfo::CheckForUpdate()
{
    CheckInstalled();
    if (!_installed || _installedOnSystem) {
        UpdateReleases();
        return;
    }

    SetCheckingForUpdates(true);

    std::thread([this]() {
        bool updateAvailable = false;
        try {
            updateAvailable = _updateAvailableFunction();
        } catch (const std::exception& e) {
            Logger::Error("Exception while checking updates for " + _name.toStdString() + ": " + std::string(e.what()));
        } catch (...) {
            Logger::Error("Unknown exception while checking updates for " + _name.toStdString());
        }

        // Call gui stuff on the main thread
        QMetaObject::invokeMethod(this, [this, updateAvailable]() {
            SetUpdateAvailable(updateAvailable);
            SetCheckingForUpdates(false);
            UpdateVersion();

            if (_updateAvailable)
                UpdateReleases(30, 1, false);
            else
                UpdateReleases();
        }, Qt::QueuedConnection);
    }).detach();
}   

void DependencyInfo::DownloadUpdate()
{
    CheckInstalled();
    if (!_installed || _installedOnSystem)
        return;

    SetUpdating(true);

    std::thread([this]() {
        std::string updateErrorString;
        try {
            updateErrorString = _updateFunction();
        } catch (const std::exception& e) {
            updateErrorString = "Unexpected error: " + std::string(e.what());
        } catch (...) {
            updateErrorString = "Unexpected error while updating";
        }

        // Call gui stuff on the main thread
        QMetaObject::invokeMethod(this, [this, updateErrorString]() {
            SetUpdating(false);

            if (updateErrorString.empty()) {
                Logger::Info("Successfully updated " + _name.toStdString());
                SetUpdateAvailable(false);
                UpdateVersion();
            } else {
                Logger::Warning("Failed to update " + _name.toStdString() + ": " + updateErrorString);
                SetUpdateAvailable(true);

                emit updateError(QString::fromStdString(updateErrorString));
            }
        }, Qt::QueuedConnection);
    }).detach();
}

void DependencyInfo::Download()
{
    CheckInstalled();
    if (_installed)
        return;

    SetDownloading(true);

    std::thread([this]() {
        std::string downloadErrorString;
        try {
            downloadErrorString = _downloadFunction();
        } catch (const std::exception& e) {
            downloadErrorString = "Unexpected error: " + std::string(e.what());
        } catch (...) {
            downloadErrorString = "Unexpected error while downloading";
        }

        // Call gui stuff on the main thread
        QMetaObject::invokeMethod(this, [this, downloadErrorString]() {
            SetDownloading(false);

            if (downloadErrorString.empty()) {
                Logger::Info("Successfully downloaded " + _name.toStdString());
                CheckInstalled();
                UpdateVersion();
                SetUpdateAvailable(false);
            } else {
                Logger::Warning("Failed to download " + _name.toStdString() + ": " + downloadErrorString);

                emit downloadError(QString::fromStdString(downloadErrorString));
            }
        }, Qt::QueuedConnection);
    }).detach();
}

void DependencyInfo::UpdateVersion()
{
    SetVersion(QString::fromStdString(_getVersionFunction()));
}
