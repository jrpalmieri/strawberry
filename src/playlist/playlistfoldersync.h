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

#ifndef PLAYLISTFOLDERSYNC_H
#define PLAYLISTFOLDERSYNC_H

#include <QObject>
#include <QMap>
#include <QSet>
#include <QString>
#include <QUuid>

#include "includes/shared_ptr.h"
#include "core/song.h"
#include "constants/playlistsettings.h"

class QTimer;
class Playlist;
class PlaylistBackend;
class PlaylistManager;

// Keeps a folder of playlist files in step with the favorite playlists, so they can be used by other players, synced to devices or backed up.
// Optional and off by default: when disabled, playlists only live in the database, as before.
// The database stays the source of truth, a favorite playlist is written to its file whenever it changes, renamed with it, and moved to the trash when it's deleted or unstarred.
// Only files written by the sync are ever replaced or removed, a file of the same name that was already in the folder is left alone.
class PlaylistFolderSync : public QObject {
  Q_OBJECT

 public:
  explicit PlaylistFolderSync(const SharedPtr<PlaylistManager> playlist_manager, const SharedPtr<PlaylistBackend> playlist_backend, QObject *parent = nullptr);
  ~PlaylistFolderSync() override;

  static constexpr int kDefaultExportDelayMs = 1000;

  void ReloadSettings();

  // Changes are batched, and written when no change was made for this long.
  void set_export_delay(const int msec);

  bool enabled() const { return enabled_; }
  QString folder() const { return folder_; }

  // The file the playlist is synced to, or an empty string if it has none.
  QString FilePath(const int id) const;

  // Writes the changes that are waiting for the export delay now.
  void ExportPending();

  // Returns the playlist name with the characters which are invalid in a filename removed, shortened to fit the extension and a " (n)" suffix.
  static QString SafeFilename(const QString &name, const QString &extension);

 Q_SIGNALS:
  void PlaylistExported(const int id, const QString &filename);
  void PlaylistFileRemoved(const int id, const QString &filename);
  void Error(const QString &message);

 private Q_SLOTS:
  void PlaylistChanged(Playlist *playlist);
  void PlaylistItemMetadataChanged(const int id, const QUuid &track_id);
  void PlaylistRenamed(const int id, const QString &name);
  void PlaylistFavorited(const int id, const bool favorite);
  void PlaylistDeleted(const int id);
  void PlaylistSaved(const int id, const quint64 sequence);

 private:
  // Exports every favorite playlist, and removes the files of playlists which aren't favorites anymore.
  void ScheduleExportAll();
  void ScheduleExport(const int id);
  void Export(const int id);
  void WriteFile(const int id, const QString &name, const SongList &songs);
  void RemoveFile(const int id);
  bool RemoveManagedFile(const QString &filename);
  QString AssignFilename(const int id, const QString &name) const;
  void LoadFiles();
  void SaveFiles() const;

 private:
  const SharedPtr<PlaylistManager> playlist_manager_;
  const SharedPtr<PlaylistBackend> playlist_backend_;
  QTimer *timer_export_;

  bool settings_loaded_;
  bool exiting_;
  bool enabled_;
  QString folder_;
  QString extension_;
  PlaylistSettings::PathType path_type_;

  // Playlist ID to the filename in the folder.
  QMap<int, QString> files_;
  QSet<int> pending_;
  QSet<int> waiting_for_restore_;
};

#endif  // PLAYLISTFOLDERSYNC_H
