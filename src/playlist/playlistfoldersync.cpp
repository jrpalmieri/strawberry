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

#include "config.h"

#include <QObject>
#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFuture>
#include <QFutureWatcher>
#include <QMap>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QString>
#include <QTemporaryFile>
#include <QTimer>
#include <QVariantMap>
#include <QtConcurrentRun>

#include "core/logging.h"
#include "core/settings.h"
#include "constants/filenameconstants.h"
#include "constants/playlistfoldersyncsettings.h"
#include "playlist.h"
#include "playlistbackend.h"
#include "playlistmanager.h"
#include "playlistfoldersync.h"
#include "playlistparsers/parserbase.h"
#include "playlistparsers/playlistparser.h"
#include "smartplaylists/playlistgenerator.h"

using namespace Qt::Literals::StringLiterals;
using namespace PlaylistFolderSyncSettings;

namespace {

// Most filesystems limit a filename to 255 bytes, room is left for the extension and a " (n)" suffix making it unique.
constexpr qsizetype kMaxFilenameBytes = 255;
constexpr qsizetype kUniqueSuffixBytes = 8;

// Filenames are compared case and normalization insensitive, since the filesystem might be, for example "é" can be one or two characters.
QString FilenameKey(const QString &filename) {
  return filename.normalized(QString::NormalizationForm_C).toCaseFolded();
}

bool IsSyncable(const PlaylistBackend::Playlist &playlist) {
  return playlist.id != -1 && playlist.favorite && playlist.special_type.isEmpty() && playlist.dynamic_type == PlaylistGenerator::Type::None;
}

}  // namespace

PlaylistFolderSync::PlaylistFolderSync(const SharedPtr<PlaylistManager> playlist_manager, const SharedPtr<PlaylistBackend> playlist_backend, QObject *parent)
    : QObject(parent),
      playlist_manager_(playlist_manager),
      playlist_backend_(playlist_backend),
      timer_export_(new QTimer(this)),
      settings_loaded_(false),
      exiting_(false),
      enabled_(false),
      extension_(QLatin1String(kDefaultExtension)),
      path_type_(kDefaultPathType) {

  timer_export_->setSingleShot(true);
  timer_export_->setInterval(kDefaultExportDelayMs);
  QObject::connect(timer_export_, &QTimer::timeout, this, &PlaylistFolderSync::ExportPending);

  QObject::connect(&*playlist_manager_, &PlaylistManager::PlaylistChanged, this, &PlaylistFolderSync::PlaylistChanged);
  QObject::connect(&*playlist_manager_, &PlaylistManager::PlaylistItemMetadataChanged, this, &PlaylistFolderSync::PlaylistItemMetadataChanged);
  QObject::connect(&*playlist_manager_, &PlaylistManager::PlaylistRenamed, this, &PlaylistFolderSync::PlaylistRenamed);
  QObject::connect(&*playlist_manager_, &PlaylistManager::PlaylistFavorited, this, &PlaylistFolderSync::PlaylistFavorited);
  QObject::connect(&*playlist_manager_, &PlaylistManager::PlaylistDeleted, this, &PlaylistFolderSync::PlaylistDeleted);
  // A closed favorite playlist is saved to the database after it's closed, it's exported again when the save is done.
  QObject::connect(&*playlist_backend_, &PlaylistBackend::PlaylistSaved, this, &PlaylistFolderSync::PlaylistSaved);

}

PlaylistFolderSync::~PlaylistFolderSync() {

  // Write the changes which are still waiting for the delay, the playlists of the manager are still there, since it's shared.
  // Closed playlists are skipped, they're loaded from the database, which can already be closing.
  exiting_ = true;
  if (enabled_) ExportPending();

}

void PlaylistFolderSync::set_export_delay(const int msec) {
  timer_export_->setInterval(msec);
}

void PlaylistFolderSync::ReloadSettings() {

  Settings s;
  s.beginGroup(kSettingsGroup);
  bool enabled = s.value(kEnabled, kDefaultEnabled).toBool();
  QString folder = s.value(kFolder).toString();
  QString extension = s.value(kExtension, QLatin1String(kDefaultExtension)).toString().toLower();
  PlaylistSettings::PathType path_type = static_cast<PlaylistSettings::PathType>(s.value(kPathType, static_cast<int>(kDefaultPathType)).toInt());
  s.endGroup();

  if (folder.isEmpty()) {
    enabled = false;
  }
  else {
    folder = QDir::cleanPath(QDir(folder).absolutePath());
  }
  if (!playlist_manager_->parser() || !playlist_manager_->parser()->ParserForExtension(PlaylistParser::Type::Save, extension)) {
    extension = QLatin1String(kDefaultExtension);
  }
  if (path_type == PlaylistSettings::PathType::Ask_User) {
    path_type = kDefaultPathType;
  }

  const bool changed = !settings_loaded_ || enabled != enabled_ || folder != folder_ || extension != extension_ || path_type != path_type_;
  settings_loaded_ = true;
  enabled_ = enabled;
  folder_ = folder;
  extension_ = extension;
  path_type_ = path_type;

  if (!changed) return;

  if (!enabled_) {
    // The files are kept as they are, nothing in the folder is touched while the sync is disabled.
    timer_export_->stop();
    pending_.clear();
    return;
  }

  if (!QDir().mkpath(folder_)) {
    qLog(Error) << "Could not create playlist folder" << folder_;
    Q_EMIT Error(tr("Could not create the playlist folder %1.").arg(folder_));
    enabled_ = false;
    return;
  }

  LoadFiles();

  // Files which are already up to date aren't written again, so exporting everything also catches up with changes made while disabled.
  ScheduleExportAll();

}

QString PlaylistFolderSync::FilePath(const int id) const {

  const QString filename = files_.value(id);
  return filename.isEmpty() ? QString() : QDir(folder_).filePath(filename);

}

QString PlaylistFolderSync::SafeFilename(const QString &name, const QString &extension) {

  static const QRegularExpression regex_invalid_dir_characters(QString::fromLatin1(kInvalidDirCharactersRegex));
  static const QRegularExpression regex_problematic_characters(QLatin1String(kProblematicCharactersRegex), QRegularExpression::CaseInsensitiveOption);
  static const QRegularExpression regex_control_characters(u"[\\x00-\\x1F]"_s);
  // Windows doesn't allow these device names as filenames, also not with an extension, so "CON.m3u" can't be created.
  // This includes the superscript digits ¹, ² and ³ (U+00B9, U+00B2, U+00B3) after COM and LPT.
  static const QRegularExpression regex_windows_reserved_names(u"^(CON|PRN|AUX|NUL|COM[0-9\\x{00B9}\\x{00B2}\\x{00B3}]|LPT[0-9\\x{00B9}\\x{00B2}\\x{00B3}])(\\.|$)"_s, QRegularExpression::CaseInsensitiveOption);

  QString filename = name;
  filename.remove(regex_invalid_dir_characters).remove(regex_problematic_characters).remove(regex_control_characters);
  filename = filename.trimmed();
  while (filename.startsWith(QLatin1String(kInvalidPrefixCharacters))) {
    filename = filename.mid(1).trimmed();
  }
  if (filename.isEmpty()) {
    filename = tr("Playlist");
  }
  // Done on all platforms, since the playlists can be copied to Windows.
  filename.replace(regex_windows_reserved_names, u"\\1_\\2"_s);

  // Shorten the name without splitting a surrogate pair.
  const qsizetype max_bytes = kMaxFilenameBytes - 1 - extension.toUtf8().size() - kUniqueSuffixBytes;
  qsizetype bytes = 0;
  qsizetype i = 0;
  while (i < filename.size()) {
    const char16_t c = filename.at(i).unicode();
    const bool surrogate_pair = QChar::isHighSurrogate(c) && i + 1 < filename.size() && filename.at(i + 1).isLowSurrogate();
    const qsizetype char_bytes = surrogate_pair ? 4 : c < 0x80 ? 1 : c < 0x800 ? 2 : 3;
    if (bytes + char_bytes > max_bytes) break;
    bytes += char_bytes;
    i += surrogate_pair ? 2 : 1;
  }

  return filename.left(i).trimmed();

}

void PlaylistFolderSync::PlaylistChanged(Playlist *playlist) {

  if (playlist && playlist->is_favorite()) {
    ScheduleExport(playlist->id());
  }

}

void PlaylistFolderSync::PlaylistItemMetadataChanged(const int id, const QUuid &track_id) {

  Q_UNUSED(track_id)

  if (playlist_manager_->IsPlaylistOpen(id) && playlist_manager_->playlist(id)->is_favorite()) {
    ScheduleExport(id);
  }

}

void PlaylistFolderSync::PlaylistRenamed(const int id, const QString &name) {

  Q_UNUSED(name)

  ScheduleExport(id);

}

void PlaylistFolderSync::PlaylistFavorited(const int id, const bool favorite) {

  if (favorite) {
    ScheduleExport(id);
  }
  else {
    RemoveFile(id);
  }

}

void PlaylistFolderSync::PlaylistDeleted(const int id) {

  RemoveFile(id);

}

void PlaylistFolderSync::PlaylistSaved(const int id, const quint64 sequence) {

  Q_UNUSED(sequence)

  ScheduleExport(id);

}

void PlaylistFolderSync::ScheduleExportAll() {

  if (!enabled_) return;

  QSet<int> favorite_ids;
  const PlaylistBackend::PlaylistList playlists = playlist_backend_->GetAllFavoritePlaylists();
  for (const PlaylistBackend::Playlist &playlist : playlists) {
    if (IsSyncable(playlist)) {
      favorite_ids << playlist.id;
      ScheduleExport(playlist.id);
    }
  }

  // Remove the files of playlists which were deleted or unstarred while the sync was disabled.
  const QList<int> ids = files_.keys();
  for (const int id : ids) {
    if (!favorite_ids.contains(id)) {
      RemoveFile(id);
    }
  }

}

void PlaylistFolderSync::ScheduleExport(const int id) {

  if (!enabled_) return;

  pending_ << id;
  timer_export_->start();

}

void PlaylistFolderSync::ExportPending() {

  timer_export_->stop();

  const QSet<int> ids = pending_;
  pending_.clear();
  for (const int id : ids) {
    Export(id);
  }

}

void PlaylistFolderSync::Export(const int id) {

  if (!enabled_) return;

  if (playlist_manager_->IsPlaylistOpen(id)) {
    Playlist *playlist = playlist_manager_->playlist(id);
    if (!playlist->is_favorite() || playlist->is_dynamic() || !playlist->special_type().isEmpty()) return;
    // The songs aren't there until the playlist is restored, exporting now would empty the file.
    if (playlist->is_restoring()) {
      if (!waiting_for_restore_.contains(id)) {
        waiting_for_restore_ << id;
        QObject::connect(playlist, &Playlist::RestoreDone, this, [this, id]() {
          waiting_for_restore_.remove(id);
          ScheduleExport(id);
        }, Qt::SingleShotConnection);
        QObject::connect(playlist, &QObject::destroyed, this, [this, id]() { waiting_for_restore_.remove(id); }, Qt::SingleShotConnection);
      }
      return;
    }
    WriteFile(id, playlist_manager_->playlist_name(id), playlist->GetAllSongs());
    return;
  }

  if (exiting_) return;

  // The playlist is closed, but it can still be a favorite, then the songs are loaded from the database.
  const PlaylistBackend::Playlist playlist = playlist_backend_->GetPlaylist(id);
  if (!IsSyncable(playlist)) return;

  QFuture<SongList> future = QtConcurrent::run(&PlaylistBackend::GetPlaylistSongs, playlist_backend_, id);
  QFutureWatcher<SongList> *watcher = new QFutureWatcher<SongList>(this);
  QObject::connect(watcher, &QFutureWatcher<SongList>::finished, this, [this, watcher, id, name = playlist.name]() {
    watcher->deleteLater();
    // It could have been opened since, then it's exported from the open playlist, which can have newer changes.
    if (enabled_ && !playlist_manager_->IsPlaylistOpen(id)) {
      WriteFile(id, name, watcher->result());
    }
  });
  watcher->setFuture(future);

}

void PlaylistFolderSync::WriteFile(const int id, const QString &name, const SongList &songs) {

  ParserBase *parser = playlist_manager_->parser()->ParserForExtension(PlaylistParser::Type::Save, extension_);
  if (!parser) return;

  const QString old_filename = files_.value(id);
  const QString filename = AssignFilename(id, name);
  const QString filepath = QDir(folder_).filePath(filename);

  // Paths are written relative to the folder the same way as saving a playlist.
  QDir dir(folder_);
  if (path_type_ == PlaylistSettings::PathType::Absolute) {
    dir.setPath(dir.absolutePath());
  }
  else if (!dir.canonicalPath().isEmpty()) {
    dir.setPath(dir.canonicalPath());
  }

  // The playlist is written to a temporary file with the same extension first, some parsers choose the encoding from it.
  // Then the file is only replaced when the content changed, so a file which is up to date keeps its modification time.
  QTemporaryFile temporary_file(QDir::temp().filePath(u"strawberry-playlistfoldersync-XXXXXX."_s + extension_));
  if (!temporary_file.open()) {
    qLog(Error) << "Could not create temporary file for playlist" << name << temporary_file.errorString();
    Q_EMIT Error(tr("Could not write the playlist %1: %2").arg(filepath, temporary_file.errorString()));
    return;
  }
  parser->Save(name, songs, &temporary_file, dir, path_type_);
  temporary_file.flush();
  temporary_file.seek(0);
  const QByteArray data = temporary_file.readAll();
  temporary_file.close();

  // When only the case of the name changed, the file is renamed, on a case insensitive filesystem removing the old file afterwards would remove the new one.
  if (!old_filename.isEmpty() && old_filename != filename && FilenameKey(old_filename) == FilenameKey(filename)) {
    QFile::rename(QDir(folder_).filePath(old_filename), filepath);
  }

  bool unchanged = false;
  QFile existing_file(filepath);
  if (existing_file.open(QIODevice::ReadOnly)) {
    unchanged = existing_file.readAll() == data;
    existing_file.close();
  }

  if (!unchanged) {
    QSaveFile file(filepath);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
      qLog(Error) << "Could not write playlist" << filepath << file.errorString();
      Q_EMIT Error(tr("Could not write the playlist %1: %2").arg(filepath, file.errorString()));
      return;
    }
  }

  files_.insert(id, filename);
  SaveFiles();

  // The playlist was renamed, or the format changed.
  if (!old_filename.isEmpty() && FilenameKey(old_filename) != FilenameKey(filename)) {
    RemoveManagedFile(old_filename);
  }

  Q_EMIT PlaylistExported(id, filepath);

}

void PlaylistFolderSync::RemoveFile(const int id) {

  if (!enabled_) return;

  pending_.remove(id);

  const QString filename = files_.take(id);
  if (filename.isEmpty()) return;
  SaveFiles();

  if (RemoveManagedFile(filename)) {
    Q_EMIT PlaylistFileRemoved(id, QDir(folder_).filePath(filename));
  }

}

bool PlaylistFolderSync::RemoveManagedFile(const QString &filename) {

  const QString filepath = QDir(folder_).filePath(filename);
  if (!QFileInfo::exists(filepath)) return true;

  // The file is moved to the trash when possible, so a playlist which was deleted by mistake can still be recovered.
  if (QFile::moveToTrash(filepath)) return true;

  qLog(Warning) << "Could not move" << filepath << "to the trash, removing it";
  if (QFile::remove(filepath)) return true;

  qLog(Error) << "Could not remove playlist file" << filepath;
  Q_EMIT Error(tr("Could not remove the playlist file %1.").arg(filepath));
  return false;

}

QString PlaylistFolderSync::AssignFilename(const int id, const QString &name) const {

  const QString base = SafeFilename(name, extension_);
  const QString current = files_.value(id);

  QSet<QString> taken;
  for (QMap<int, QString>::const_iterator it = files_.constBegin(); it != files_.constEnd(); ++it) {
    if (it.key() != id) taken << FilenameKey(it.value());
  }

  for (int i = 1;; ++i) {
    const QString candidate = (i == 1 ? base : QStringLiteral("%1 (%2)").arg(base).arg(i)) + u'.' + extension_;
    // The file it already has, or the same name in another case.
    if (!current.isEmpty() && FilenameKey(candidate) == FilenameKey(current)) return candidate;
    if (taken.contains(FilenameKey(candidate))) continue;
    // A file which wasn't written by the sync is never replaced.
    if (QFileInfo::exists(QDir(folder_).filePath(candidate))) continue;
    return candidate;
  }

}

void PlaylistFolderSync::LoadFiles() {

  files_.clear();

  Settings s;
  s.beginGroup(kSettingsGroup);
  const QString files_folder = s.value(kFilesFolder).toString();
  const QVariantMap files = s.value(kFiles).toMap();
  s.endGroup();

  // The files in another folder are not managed anymore, they're left as they are.
  if (files_folder != folder_) return;

  for (QVariantMap::const_iterator it = files.constBegin(); it != files.constEnd(); ++it) {
    bool ok = false;
    const int id = it.key().toInt(&ok);
    const QString filename = it.value().toString();
    if (ok && !filename.isEmpty()) {
      files_.insert(id, filename);
    }
  }

}

void PlaylistFolderSync::SaveFiles() const {

  QVariantMap files;
  for (QMap<int, QString>::const_iterator it = files_.constBegin(); it != files_.constEnd(); ++it) {
    files.insert(QString::number(it.key()), it.value());
  }

  Settings s;
  s.beginGroup(kSettingsGroup);
  s.setValue(kFilesFolder, folder_);
  s.setValue(kFiles, files);
  s.endGroup();

}
