#include "SpotifyAPI.h"

NetworkRequest SpotifyAPI::GetRequest(const std::string& endpoint, const std::string& id)
{
    WaitForRateLimit();

    std::string url = BASE_URL + endpoint + "/" + id;
    
    NetworkRequest request;
    request.Url = url;
    request.SetHeader("User-Agent", USER_AGENT);
	request.SetHeader("Accept", "*/*");
	request.SetHeader("Referer", "https://open.spotify.com");
	request.SetHeader("DNT", "1");
    return request;
}

nlohmann::json SpotifyAPI::GetPageJson(const std::string& endpoint, const std::string& id)
{
    // Get page
    NetworkRequest request = GetRequest(endpoint, id);
    NetworkResponse response = request.Get();
    std::string responseHtml = response.Body;

    // Get json
    HtmlParser parser(responseHtml);
    std::string jsonString64 = parser.Select(R"(script[id="initialState"])").GetText();
    if (jsonString64.empty()) return nlohmann::json::object();

    // Decode json from base64
    std::string jsonString = base64_decode(jsonString64);
    nlohmann::json json = nlohmann::json::parse(jsonString, {}, false);
    if (json.empty()) return nlohmann::json::object(); 

    return json["entities"]["items"].front();
}

void SpotifyAPI::WaitForRateLimit()
{
    std::chrono::time_point currentTime = std::chrono::system_clock::now();
    std::chrono::milliseconds msSinceLastRequest = std::chrono::duration_cast<std::chrono::milliseconds>(currentTime - _lastRequestTime);
    if (msSinceLastRequest < RATE_LIMIT_MS)
        std::this_thread::sleep_for(RATE_LIMIT_MS - msSinceLastRequest);

    _lastRequestTime = std::chrono::system_clock::now();
}

TrackData SpotifyAPI::GetTrack(const std::string& id)
{
    nlohmann::json json = GetPageJson("track", id);
    if (json.empty()) return TrackData(EPlatform::Unknown);

    return ParseTrack(json);
}

TrackData SpotifyAPI::GetEpisode(const std::string& id)
{
    nlohmann::json json = GetPageJson("episode", id);
    if (json.empty()) return TrackData(EPlatform::Unknown);

    return ParseTrack(json);
}

TrackData SpotifyAPI::GetShow(const std::string& id)
{
    nlohmann::json json = GetPageJson("show", id);
    if (json.empty()) return TrackData(EPlatform::Unknown);

    return ParseTrack(json);
}

AlbumTracks SpotifyAPI::GetAlbum(const std::string& id)
{
    nlohmann::json json = GetPageJson("album", id);
    if (json.empty()) return AlbumTracks();

    return ParseAlbum(json);
}

PlaylistTracks SpotifyAPI::GetPlaylist(const std::string& id)
{
    if (_spotifyAuth.Authorization.empty())
        _spotifyAuth = SpotifyAuthRetriever::GetAuth(GetRequest("playlist", id).Url);
    
    if (_spotifyAuth.Authorization.empty()) {
        // Could not get auth, return first 30 tracks
        Logger::Info("Failed to get spotify auth. Getting the first 30 tracks...");
        
        nlohmann::json json = GetPageJson("playlist", id);
        if (json.empty() || json.is_null()) return {};
        
        return ParsePlaylist(json);
    }

    // Get playlist tracks in blocks of 100 until we get all the tracks
    nlohmann::json json;
    unsigned int totalTracks = 1;
    unsigned int retrievedTracks = 0;

    while (retrievedTracks < totalTracks) {
        WaitForRateLimit();

        NetworkRequest request;
        request.Url = "https://api-partner.spotify.com/pathfinder/v2/query";
        request.SetHeader("User-Agent", USER_AGENT);
        request.SetHeader("Authorization", _spotifyAuth.Authorization);
        request.SetHeader("Client-Token", _spotifyAuth.ClientToken);

        nlohmann::json postData {
            {"variables", {
                {"uri", "spotify:playlist:" + id},
                {"limit", PLAYLIST_REQUEST_TRACK_LIMIT},
                {"offset", retrievedTracks},
                {"includeEpisodeContentRatingsV2", true},
                {"enableWatchFeedEntrypoint", false}
            }},
            {"operationName", "fetchPlaylist"},
            {"extensions", {
                {"persistedQuery", {
                    {"version", 1},
                    {"sha256Hash", _spotifyAuth.PlaylistQueryHash}
                }}
            }}
        };

        NetworkResponse response = request.Post(postData);
        if (response.Body.empty()) break;

        nlohmann::json currentJson = nlohmann::json::parse(response.Body, {}, false);
        if (currentJson.empty()) {
            Logger::Warning("Failed to parse playlist response: " + response.Body);
            continue;
        }

        if (json.empty()) {
            json = currentJson;
            totalTracks = json["data"]["playlistV2"]["content"]["totalCount"];
            retrievedTracks = json["data"]["playlistV2"]["content"]["items"].size();
            continue;
        }
        
        // Add new tracks to json
        JsonUtils::ExtendArray(json["data"]["playlistV2"]["content"]["items"], currentJson["data"]["playlistV2"]["content"]["items"]);
        retrievedTracks = json["data"]["playlistV2"]["content"]["items"].size();
    }

    // Incase of any error in the loop
    if (json.empty()) return {};

    return ParsePlaylist(json);
}

TrackData SpotifyAPI::ParseTrack(nlohmann::json json)
{
    // New playlists contain both itemV2 & itemV3, prefer itemV2 as it has more data

    if (json.contains("track"))       json = json["track"];
    else if (json.contains("itemV2")) json = json["itemV2"]["data"];
    else if (json.contains("itemV3")) return ParseTrackV3(json);

    std::string type = json.value("__typename", "");
    if (type.empty())
        type = json.contains("showOrAudiobook") ? "Episode" : "Track";

    std::string baseUrl = TRACK_URL;
    if      (type == "Episode")    baseUrl = EPISODE_URL;
    else if (type == "Audiobook")  baseUrl = SHOW_URL;
    else if (type == "LocalTrack") return TrackData(EPlatform::Spotify);

    TrackData track(EPlatform::Spotify);
    track.Id = StringUtils::Split(json["uri"], ":").back();
    track.Url = baseUrl + track.Id;
    track.Name = json["name"];
    track.Description = json.value("description", "");
    track.DiscNumber = json.value("discNumber", 0);
    track.TrackNumber = json.value("trackNumber", 0);

    // Duration
    nlohmann::json durationJson;
    if (json.contains("trackDuration"))
        durationJson = json["trackDuration"];
    else if (json.contains("duration"))
        durationJson = json["duration"];
    else if (json.contains("episodeDuration"))
        durationJson = json["episodeDuration"];
    else if (json.contains("audiobookDuration"))
        durationJson = json["audiobookDuration"];

    track.SetDuration(durationJson.value("totalMilliseconds", 0));

    // Explicit
    nlohmann::json contentRatings = {};
    if      (json.contains("contentRatingsV2")) contentRatings = json["contentRatingsV2"];
    else if (json.contains("contentRatingV2"))  contentRatings = json["contentRatingV2"];

    if (!contentRatings.empty()) {
        for (std::string value : contentRatings["labels"]) {
            if (value == "EXPLICIT") {
                track.Explicit = true;
                break;
            }
        }
    } else if (json.contains("contentRating")) {
        track.Explicit = json["contentRating"]["label"] == "EXPLICIT";
    }

    // Artists
    if (json.contains("firstArtist")) {
        nlohmann::json artistsJson = json["firstArtist"]["items"];
        JsonUtils::ExtendArray(artistsJson, json["otherArtists"]["items"]);
        track.Artists = ParseArtists(artistsJson);
    } else if (json.contains("authorsV2")) {
        track.Artists = ParseArtists(json["authorsV2"]);
    } else {
        track.Artists = ParseArtists(json["artists"]["items"]);
    }

    // Album
    nlohmann::json albumJson;
    if      (json.contains("albumOfTrack"))    albumJson = json["albumOfTrack"];
    else if (json.contains("showOrAudiobook")) albumJson = json["showOrAudiobook"]["data"];
    else if (type == "Episode")                albumJson = JsonUtils::SafelyNavigate(json, { "podcastV2", "data" });
    else if (type == "Audiobook")              albumJson = json;
    if (!albumJson.empty()) {
        track.Album = ParseAlbum(albumJson).Data;
        
        if (track.Album.Artists.empty() && !track.Artists.empty()) {
            ArtistData firstTrackArtist = track.GetMainArtist();
            track.Album.Artists.push_back(firstTrackArtist);
        } else if (!track.Album.Artists.empty() && track.Artists.empty()) {
            track.Artists = track.Album.Artists;
        }

        track.ReleaseDate = track.Album.ReleaseDate;
        track.ReleaseYear = track.Album.ReleaseYear;
    }

    // Release date
    if (json.contains("releaseDate")) {
        nlohmann::json dateJson = json["releaseDate"];
        track.ReleaseDate = ParseDate(dateJson);
        track.ReleaseYear = StringUtils::Split(track.ReleaseDate, "-").front();

        if (track.Album.ReleaseDate == "") {
            track.Album.ReleaseDate = track.ReleaseDate;
            track.Album.ReleaseYear = StringUtils::Split(track.ReleaseDate, "-")[0];
        }
    }

    return track;
}

TrackData SpotifyAPI::ParseTrackV3(nlohmann::json json)
{
    // These do not return the track number or disc number

    json = json["itemV3"]["data"];
    const nlohmann::json& identityTrait = json["identityTrait"];
    const nlohmann::json& consumptionExperienceTrait = json["consumptionExperienceTrait"];

    std::string type = identityTrait["type"];
    std::string baseUrl = TRACK_URL;
    if      (type == "Episode")   baseUrl = EPISODE_URL;
    else if (type == "Audiobook") baseUrl = SHOW_URL;

    TrackData track(EPlatform::Spotify);
    track.Id = StringUtils::Split(json["uri"], ":").back();
    track.Url = baseUrl + track.Id;
    track.Name = JsonUtils::SafelyNavigate<std::string>(identityTrait, { "contentHierarchyParent", "identityTrait", "name" }, "");
    track.Description = identityTrait.value("description", "");

    // Duration
    const nlohmann::json& durationJson = JsonUtils::SafelyNavigate(consumptionExperienceTrait, { "duration" });
    if (!durationJson.empty()) {
        int durationSeconds = durationJson.value("seconds", 0);
        int durationNanoseconds = durationJson.value("nanoSeconds", 0);
        int durationMs = durationSeconds * 1000 + durationNanoseconds / 1000000;
        
        track.SetDuration(durationMs);
    }

    // Explicit
    const nlohmann::json& contentRatings = JsonUtils::SafelyNavigate(consumptionExperienceTrait, { "contentRatings" });
    if (contentRatings.is_array()) {
        for (std::string value : contentRatings) {
            if (value == "CONTENT_RATING_EXPLICIT") {
                track.Explicit = true;
                break;
            }
        }
    }

    // Artists
    const nlohmann::json& artistsJson = identityTrait["contributors"]["items"];
    track.Artists = ParseArtists(artistsJson);

    // Album
    const nlohmann::json& albumJson = identityTrait["contentHierarchyParent"];

    AlbumData album(EPlatform::Spotify);
    album.Id = StringUtils::Split(json["uri"], ":").back();
    album.Url = ALBUM_URL + album.Id;
    album.Name = JsonUtils::SafelyNavigate<std::string>(albumJson, { "identityTrait", "name" }, "");

    nlohmann::json publishedAtJson = JsonUtils::SafelyNavigate(albumJson, { "publishingMetadataTrait", "firstPublishedAt" });
    if (!publishedAtJson.empty()) {
        album.ReleaseDate = ParseDate(publishedAtJson);
        album.ReleaseYear = StringUtils::Split(album.ReleaseDate, "-").front();
    }

    album.SetMainArtist(track.GetMainArtist());

    nlohmann::json coverArtJson = JsonUtils::SafelyNavigate(json, { "visualIdentityTrait", "squareCoverImage", "image", "data", "sources" });
    album.ImageUrl = GetLargestImageUrl(coverArtJson);

    track.Album = album;
    track.ReleaseYear = album.ReleaseYear;
    track.ReleaseDate = album.ReleaseDate;

    return track;
}

std::vector<TrackData> SpotifyAPI::ParseTracks(const nlohmann::json& json, const bool& addPlaylistNumbers)
{
    std::vector<TrackData> tracks;
    if (!json.is_array()) return tracks;

    for (int i = 0; i < tracks.size(); i++) {
        const nlohmann::json& trackJson = json[i];

        TrackData track = ParseTrack(trackJson);
        if (track.Id.empty()) continue;

        if (addPlaylistNumbers)
            track.PlaylistTrackNumber = i + 1;

        tracks.push_back(track);
    }

    return tracks;
}

ArtistData SpotifyAPI::ParseArtist(const nlohmann::json& json)
{
    ArtistData artist(EPlatform::Spotify);
    artist.Name = json.contains("name") ? json["name"] : json["profile"]["name"];
    if (json.contains("uri")) {
        artist.Id = StringUtils::Split(json["uri"], ":").back();
        artist.Url = ARTIST_URL + artist.Id;
    }

    return artist;
}

std::vector<ArtistData> SpotifyAPI::ParseArtists(const nlohmann::json& json)
{
    std::vector<ArtistData> artists;
    if (!json.is_array()) return artists;

    for (const nlohmann::json& artistJson : json) {
        artists.push_back(ParseArtist(artistJson));
    }

    return artists;
}

AlbumTracks SpotifyAPI::ParseAlbum(const nlohmann::json& json)
{
    AlbumTracks albumTracks;

    AlbumData album(EPlatform::Spotify);
    album.Id = StringUtils::Split(json["uri"], ":").back();
    album.Url = ALBUM_URL + album.Id;
    album.Name = json["name"];
    album.Description = json.value("description", "");
    
    // Type
    album.Type = EAlbumType::Album;
    if (json.contains("type")) {
        if      (json["type"] == "SINGLE")      album.Type = EAlbumType::Single;
        else if (json["type"] == "COMPILATION") album.Type = EAlbumType::Compilation;
    }

    // Cover Art
    album.ImageUrl = GetLargestImageUrl(json["coverArt"]["sources"]);

    // Release Date
    if (json.contains("date")) {
        nlohmann::json dateJson = json["date"];
        album.ReleaseDate = ParseDate(dateJson);
        album.ReleaseYear = StringUtils::Split(album.ReleaseDate, "-").front();
    }

    // Main Artist
    if (json.contains("artists")) {
        album.SetMainArtist(ParseArtist(json["artists"]["items"][0]));
    } else if (json.contains("publisher")) {
        album.SetMainArtist(ArtistData(EPlatform::Spotify));
        album.Artists[0].Name = json["publisher"]["name"];
    }

    // Tracks
    nlohmann::json tracksJson;
    if      (json.contains("tracks"))   tracksJson = json["tracks"];
    else if (json.contains("tracksV2")) tracksJson = json["tracksV2"];
    if (!tracksJson.empty()) {
        tracksJson = tracksJson["items"];
        album.TotalTracks = tracksJson.size();
        albumTracks.Tracks = ParseTracks(tracksJson);

        // Add album & release date
        for (TrackData& track : albumTracks.Tracks) {
            track.Album = album;

            if (track.ReleaseDate == "") {
                track.ReleaseDate = album.ReleaseDate;
                track.ReleaseYear = album.ReleaseYear;
            }
        }
    }

    albumTracks.Data = album;

    return albumTracks;
}

PlaylistTracks SpotifyAPI::ParsePlaylist(const nlohmann::json& json)
{
    PlaylistTracks playlistTracks;

    const nlohmann::json& playlistJson = json.contains("data") ? json["data"]["playlistV2"] : json;

    PlaylistData playlist(EPlatform::Spotify);
    playlist.Id = StringUtils::Split(playlistJson["uri"], ":").back();
    playlist.Url = PLAYLIST_URL + playlist.Id;
    playlist.Name = playlistJson["name"];
    playlist.Description = playlistJson["description"];
    playlist.ImageUrl = GetLargestImageUrl(playlistJson["images"]["items"][0]["sources"]);
    playlist.TotalTracks = playlistJson["content"]["totalCount"];

    // Owner
    const nlohmann::json& ownerJson = playlistJson["ownerV2"]["data"];
    ArtistData owner(EPlatform::Spotify);
    owner.Id = ownerJson["username"];
    owner.Url = USER_URL + owner.Id;
    owner.Name = ownerJson["name"];

    playlist.Owner = owner;

    // Tracks
    std::vector<TrackData> tracks = ParseTracks(playlistJson["content"]["items"], true);

    playlistTracks.Data = playlist;
    playlistTracks.Tracks = tracks;

    return playlistTracks;
}

std::string SpotifyAPI::ParseDate(const nlohmann::json& json)
{
    std::string releaseDate = "";
    if (json.contains("isoString")) {
        releaseDate = json.value("isoString", "");
        releaseDate = StringUtils::Split(releaseDate, "T").front();

        return releaseDate;
    }

    releaseDate = std::to_string(json["year"].get<int>());
    if (json.contains("month")) releaseDate += "-" + std::to_string(json["month"].get<int>());
    if (json.contains("day"))   releaseDate += "-" + std::to_string(json["day"].get<int>());

    return releaseDate;
}

std::string SpotifyAPI::GetLargestImageUrl(const nlohmann::json& json)
{
    std::string imageUrl = "";
    unsigned int highestResolution = 0;
    for (nlohmann::json coverArtDetails : json) {
        if (coverArtDetails.empty() || coverArtDetails.is_null())
            continue;

        int resolution = 0;
        nlohmann::json widthJsonObject = coverArtDetails["width"];
        if (!widthJsonObject.is_null())
            resolution = widthJsonObject.get<int>();

        if (resolution < highestResolution)
            continue;
        
        highestResolution = resolution;
        imageUrl = coverArtDetails["url"];
    }

    return imageUrl;
}