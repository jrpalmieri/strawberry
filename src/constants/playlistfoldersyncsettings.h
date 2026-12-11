/*
 * Strawberry Music Player
 * Copyright 2026, jrpalmieri
 *
 * Strawberry is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * Strawberry is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with Strawberry.  If not, see <http://www.gnu.org/licenses/>.
 *
 */

#ifndef PLAYLISTFOLDERSYNCSETTINGS_H
#define PLAYLISTFOLDERSYNCSETTINGS_H

#include "constants/playlistsettings.h"

namespace PlaylistFolderSyncSettings {

constexpr char kSettingsGroup[] = "PlaylistFolderSync";

constexpr char kEnabled[] = "enabled";
constexpr char kFolder[] = "folder";
constexpr char kExtension[] = "extension";
constexpr char kPathType[] = "path_type";

// The files written by the sync, as playlist ID to filename, and the folder they were written to.
// Only these files are ever replaced or removed, other files in the folder are left alone.
constexpr char kFiles[] = "files";
constexpr char kFilesFolder[] = "files_folder";

constexpr bool kDefaultEnabled = false;
constexpr char kDefaultExtension[] = "m3u8";
constexpr PlaylistSettings::PathType kDefaultPathType = PlaylistSettings::PathType::Automatic;

}  // namespace PlaylistFolderSyncSettings

#endif  // PLAYLISTFOLDERSYNCSETTINGS_H
