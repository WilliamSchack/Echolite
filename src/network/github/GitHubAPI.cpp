#include "GitHubAPI.h"

NetworkRequest GitHubAPI::GetRequest(const std::string& endpoint)
{
    NetworkRequest request;
    request.Url = "https://api.github.com/" + endpoint;
    request.SetHeader("User-Agent", "tylerchambliss/Echolite");
    request.SetHeader("Content-Type", "application/json");

    return request;
}

std::string GitHubAPI::GetLatestTag(const std::string& repoOwner, const std::string& repoName)
{
    return GetRecentTag(repoOwner, repoName, 0);
}

std::string GitHubAPI::GetRecentTag(const std::string& repoOwner, const std::string& repoName, const int& index)
{
    NetworkRequest request = GetRequest("repos/" + repoOwner + "/" + repoName + "/tags");
    NetworkResponse response = request.Get();

    if (response.CurlCode != CURLE_OK) {
        Logger::Warning("Failed to get the latest version for " + repoOwner + "/" + repoName + ": " + std::string(curl_easy_strerror(response.CurlCode)));
        return "";
    }

    nlohmann::json responseJson;
    try {
        responseJson = nlohmann::json::parse(response.Body);
    } catch (const std::exception& e) {
        Logger::Warning("Failed to parse tags JSON for " + repoOwner + "/" + repoName + ": " + std::string(e.what()));
        return "";
    }

    if (!responseJson.is_array()) {
        Logger::Warning("Failed to get the latest version for " + repoOwner + "/" + repoName + ": " + responseJson.dump());
        return "";
    }

    if (index < 0 || static_cast<size_t>(index) >= responseJson.size() || !responseJson[index].is_object() ||
        !responseJson[index].contains("name") || !responseJson[index]["name"].is_string()) {
        return "";
    }

    return responseJson[index]["name"].get<std::string>();
}

std::vector<GitHubRelease> GitHubAPI::GetReleases(const std::string& repoOwner, const std::string& repoName, const int& resultsPerPage, const int& page)
{
    NetworkRequest request = GetRequest("repos/" + repoOwner + "/" + repoName + "/releases");
    NetworkResponse response = request.Get();

    if (response.CurlCode != CURLE_OK) {
        Logger::Warning("Failed to get releases for " + repoOwner + "/" + repoName + ": " + std::string(curl_easy_strerror(response.CurlCode)));
        return {};
    }

    nlohmann::json responseJson;
    try {
        responseJson = nlohmann::json::parse(response.Body);
    } catch (const std::exception& e) {
        Logger::Warning("Failed to parse releases JSON for " + repoOwner + "/" + repoName + ": " + std::string(e.what()));
        return {};
    }

    if (!responseJson.is_array()) {
        Logger::Warning("Failed to get releases for " + repoOwner + "/" + repoName + ": " + responseJson.dump());
        return {};
    }

    std::vector<GitHubRelease> releases;
    for (const nlohmann::json& releaseJson : responseJson) {
        if (!releaseJson.is_object())
            continue;

        GitHubRelease release;
        if (releaseJson.contains("name") && releaseJson["name"].is_string())
            release.Name = releaseJson["name"].get<std::string>();
        else if (releaseJson.contains("tag_name") && releaseJson["tag_name"].is_string())
            release.Name = releaseJson["tag_name"].get<std::string>();

        if (releaseJson.contains("body") && releaseJson["body"].is_string())
            release.Body = releaseJson["body"].get<std::string>();

        releases.push_back(release);
    }

    return releases;
}