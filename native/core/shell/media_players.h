// Player identification for Windows media session metadata formatting.
#pragma once

#include <windows.h>

#include <string>
#include <string_view>

namespace vitro {

enum class MediaPlayer { Other, Spotify, AppleMusic };

inline MediaPlayer PlayerOf(std::wstring appId)
{
    if (!appId.empty())
        CharLowerBuffW(appId.data(), DWORD(appId.size()));
    const std::wstring_view id = appId, file = id.substr(id.find_last_of(L"\\/") == std::wstring_view::npos ? 0 : id.find_last_of(L"\\/") + 1);
    if (file == L"spotify.exe" || file == L"spotify" || file.starts_with(L"spotifyab.spotifymusic_"))
        return MediaPlayer::Spotify;
    if (file == L"applemusic.exe" || file.starts_with(L"appleinc.applemusicwin"))
        return MediaPlayer::AppleMusic;
    return MediaPlayer::Other;
}

// Apple Music's "Artist — Album" in the artist: the artist alone, and the album when it has none.
inline void SplitAppleArtist(std::wstring& artist, std::wstring& album)
{
    constexpr std::wstring_view kDash = L" — ";
    const size_t at = artist.find(kDash);
    if (at == std::wstring::npos || at == 0 || at + kDash.size() >= artist.size())
        return;
    const std::wstring record = artist.substr(at + kDash.size());
    if (!album.empty() && album != record)
        return; // an artist with a dash in the name
    album = record;
    artist.resize(at);
}

} // namespace vitro
