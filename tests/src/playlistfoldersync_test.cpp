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

#include <memory>

#include "gtest_include.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QSignalSpy>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QUrl>

#include "includes/shared_ptr.h"
#include "core/database.h"
#include "core/settings.h"
#include "core/song.h"
#include "core/taskmanager.h"
#include "core/urlhandlers.h"
#include "collection/collectionbackend.h"
#include "collection/collectionmanager.h"
#include "covermanager/albumcoverloader.h"
#include "covermanager/currentalbumcoverloader.h"
#include "constants/playlistfoldersyncsettings.h"
#include "playlist/playlist.h"
#include "playlist/playlistbackend.h"
#include "playlist/playlistcontainer.h"
#include "playlist/playlistfoldersync.h"
#include "playlist/playlistitem.h"
#include "playlist/playlistmanager.h"
#include "playlist/playlistsequence.h"
#include "tagger/taggerclient.h"
#include "mock_settingsprovider.h"

using std::make_shared;
using namespace Qt::Literals::StringLiterals;

namespace {

class PlaylistFolderSyncTest : public ::testing::Test {
 protected:
  PlaylistFolderSyncTest()
      : tagger_client_(new TaggerClient()),
        tagger_client_thread_(new QThread()),
        sequence_(nullptr, new DummySettingsProvider) {
    tagger_client_->moveToThread(tagger_client_thread_);
    tagger_client_thread_->start();
  }

  ~PlaylistFolderSyncTest() override {
    tagger_client_thread_->exit();
    tagger_client_thread_->wait(5000);
    delete tagger_client_thread_;
  }

  void SetUp() override {

    ASSERT_TRUE(temp_dir_.isValid());
    folder_ = temp_dir_.filePath(u"playlists"_s);

    // Every test starts with the sync disabled and no files written before.
    Settings().remove(QLatin1String(PlaylistFolderSyncSettings::kSettingsGroup));

    task_manager_ = make_shared<TaskManager>();
    database_ = make_shared<Database>(nullptr, nullptr, temp_dir_.filePath(u"strawberry.db"_s));
    collection_backend_ = make_shared<CollectionBackend>();
    collection_backend_->Init(database_, task_manager_, Song::Source::Collection, QLatin1String(CollectionManager::kSongsTable), QLatin1String(CollectionManager::kDirsTable), QLatin1String(CollectionManager::kSubdirsTable));
    playlist_backend_ = make_shared<PlaylistBackend>(database_, tagger_client_, collection_backend_);
    current_albumcover_loader_ = make_shared<CurrentAlbumCoverLoader>(make_shared<AlbumCoverLoader>(tagger_client_));

    playlist_manager_ = make_shared<PlaylistManager>(task_manager_, tagger_client_, make_shared<UrlHandlers>(), playlist_backend_, collection_backend_, current_albumcover_loader_);
    playlist_manager_->Init(&sequence_, &playlist_container_);

    sync_ = std::make_unique<PlaylistFolderSync>(playlist_manager_, playlist_backend_);
    sync_->ReloadSettings();

  }

  void TearDown() override {
    sync_.reset();
    playlist_manager_.reset();
    QCoreApplication::processEvents();
    database_->Close();
  }

  void SetSyncSettings(const bool enabled, const QString &extension = u"m3u8"_s, const PlaylistSettings::PathType path_type = PlaylistSettings::PathType::Automatic) const {
    Settings s;
    s.beginGroup(QLatin1String(PlaylistFolderSyncSettings::kSettingsGroup));
    s.setValue(PlaylistFolderSyncSettings::kEnabled, enabled);
    s.setValue(PlaylistFolderSyncSettings::kFolder, folder_);
    s.setValue(PlaylistFolderSyncSettings::kExtension, extension);
    s.setValue(PlaylistFolderSyncSettings::kPathType, static_cast<int>(path_type));
    s.endGroup();
    sync_->ReloadSettings();
  }

  static void WaitForRestoreFinished(Playlist *playlist) {
    if (!playlist->is_restoring()) return;
    QEventLoop loop;
    QObject::connect(playlist, &Playlist::RestoreFinished, &loop, &QEventLoop::quit);
    QTimer::singleShot(5000, &loop, &QEventLoop::quit);
    loop.exec();
    ASSERT_FALSE(playlist->is_restoring());
  }

  static PlaylistItemPtr MakeStreamItem(const QString &title) {
    Song song(Song::Source::Stream);
    song.Init(title, u"Artist"_s, u"Album"_s, 123);
    song.set_url(QUrl(u"http://example.com/"_s + title));
    return PlaylistItem::NewFromSong(song);
  }

  // Adds an open playlist with stream items, starred or not.
  int AddPlaylist(const QString &name, const QStringList &titles, const bool favorite = true) {
    playlist_manager_->New(name);
    const int id = playlist_manager_->current_id();
    Playlist *playlist = playlist_manager_->playlist(id);
    WaitForRestoreFinished(playlist);
    if (favorite) playlist_manager_->Favorite(id, true);
    PlaylistItemPtrList items;
    for (const QString &title : titles) items << MakeStreamItem(title);
    playlist->InsertItems(items);
    return id;
  }

  QString FilePath(const QString &filename) const { return QDir(folder_).filePath(filename); }

  static QString ReadFile(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return QString();
    return QString::fromUtf8(file.readAll());
  }

  QStringList FolderEntries() const {
    return QDir(folder_).entryList(QDir::Files | QDir::Hidden, QDir::Name);
  }

  QTemporaryDir temp_dir_;
  QString folder_;
  SharedPtr<TaggerClient> tagger_client_;
  QThread *tagger_client_thread_;
  PlaylistSequence sequence_;
  PlaylistContainer playlist_container_;
  SharedPtr<TaskManager> task_manager_;
  SharedPtr<Database> database_;
  SharedPtr<CollectionBackend> collection_backend_;
  SharedPtr<PlaylistBackend> playlist_backend_;
  SharedPtr<CurrentAlbumCoverLoader> current_albumcover_loader_;
  SharedPtr<PlaylistManager> playlist_manager_;
  std::unique_ptr<PlaylistFolderSync> sync_;
};

TEST_F(PlaylistFolderSyncTest, DisabledByDefaultWritesNothing) {

  EXPECT_FALSE(sync_->enabled());
  AddPlaylist(u"Rock"_s, { u"One"_s });
  sync_->ExportPending();
  EXPECT_FALSE(QDir(folder_).exists());

}

TEST_F(PlaylistFolderSyncTest, EnabledWithoutFolderStaysDisabled) {

  Settings s;
  s.beginGroup(QLatin1String(PlaylistFolderSyncSettings::kSettingsGroup));
  s.setValue(PlaylistFolderSyncSettings::kEnabled, true);
  s.endGroup();
  sync_->ReloadSettings();
  EXPECT_FALSE(sync_->enabled());

}

TEST_F(PlaylistFolderSyncTest, FavoritePlaylistIsExported) {

  SetSyncSettings(true);
  const int id = AddPlaylist(u"Rock"_s, { u"One"_s, u"Two"_s });
  sync_->ExportPending();

  ASSERT_EQ(QStringList() << u"Rock.m3u8"_s, FolderEntries());
  EXPECT_EQ(FilePath(u"Rock.m3u8"_s), sync_->FilePath(id));
  const QString content = ReadFile(FilePath(u"Rock.m3u8"_s));
  EXPECT_TRUE(content.startsWith(u"#EXTM3U\n"_s));
  EXPECT_TRUE(content.contains(u"http://example.com/One\n"_s));
  EXPECT_TRUE(content.contains(u"http://example.com/Two\n"_s));
  EXPECT_LT(content.indexOf(u"/One"_s), content.indexOf(u"/Two"_s));

}

TEST_F(PlaylistFolderSyncTest, ChangesAreExportedAfterTheDelay) {

  sync_->set_export_delay(50);
  SetSyncSettings(true);
  const int id = AddPlaylist(u"Rock"_s, { u"One"_s });
  QSignalSpy spy(&*sync_, &PlaylistFolderSync::PlaylistExported);
  ASSERT_TRUE(spy.wait(5000));
  EXPECT_EQ(id, spy.last().at(0).toInt());

  playlist_manager_->playlist(id)->InsertItems(PlaylistItemPtrList() << MakeStreamItem(u"Two"_s));
  ASSERT_TRUE(spy.wait(5000));
  EXPECT_TRUE(ReadFile(FilePath(u"Rock.m3u8"_s)).contains(u"http://example.com/Two\n"_s));

}

TEST_F(PlaylistFolderSyncTest, NonFavoritePlaylistIsNotExported) {

  SetSyncSettings(true);
  AddPlaylist(u"Scratch"_s, { u"One"_s }, false);
  sync_->ExportPending();
  EXPECT_TRUE(FolderEntries().isEmpty());

}

TEST_F(PlaylistFolderSyncTest, FormatAndPathSettingsAreUsed) {

  // A local file next to the playlist folder is written relative to it.
  const QString song_path = temp_dir_.filePath(u"music/song.mp3"_s);
  ASSERT_TRUE(QDir().mkpath(QFileInfo(song_path).path()));
  Song song(Song::Source::LocalFile);
  song.Init(u"Title"_s, u"Artist"_s, u"Album"_s, 100);
  song.set_url(QUrl::fromLocalFile(song_path));

  SetSyncSettings(true, u"xspf"_s, PlaylistSettings::PathType::Relative);
  playlist_manager_->New(u"Local"_s);
  const int id = playlist_manager_->current_id();
  WaitForRestoreFinished(playlist_manager_->playlist(id));
  playlist_manager_->Favorite(id, true);
  playlist_manager_->playlist(id)->InsertItems(PlaylistItemPtrList() << PlaylistItem::NewFromSong(song));
  sync_->ExportPending();

  ASSERT_EQ(QStringList() << u"Local.xspf"_s, FolderEntries());
  EXPECT_TRUE(ReadFile(FilePath(u"Local.xspf"_s)).contains(u"../music/song.mp3"_s));

  // Changing the format replaces the file.
  SetSyncSettings(true, u"m3u8"_s, PlaylistSettings::PathType::Absolute);
  sync_->ExportPending();
  ASSERT_EQ(QStringList() << u"Local.m3u8"_s, FolderEntries());
  EXPECT_TRUE(ReadFile(FilePath(u"Local.m3u8"_s)).contains(song_path + u'\n'));

}

TEST_F(PlaylistFolderSyncTest, RenameRenamesFile) {

  SetSyncSettings(true);
  const int id = AddPlaylist(u"Rock"_s, { u"One"_s });
  sync_->ExportPending();
  ASSERT_EQ(QStringList() << u"Rock.m3u8"_s, FolderEntries());

  playlist_manager_->Rename(id, u"Classic Rock"_s);
  sync_->ExportPending();
  EXPECT_EQ(QStringList() << u"Classic Rock.m3u8"_s, FolderEntries());
  EXPECT_EQ(FilePath(u"Classic Rock.m3u8"_s), sync_->FilePath(id));

  // A change of case only renames the file.
  playlist_manager_->Rename(id, u"classic rock"_s);
  sync_->ExportPending();
  EXPECT_EQ(QStringList() << u"classic rock.m3u8"_s, FolderEntries());

}

TEST_F(PlaylistFolderSyncTest, UnfavoriteRemovesFile) {

  SetSyncSettings(true);
  const int id = AddPlaylist(u"Rock"_s, { u"One"_s });
  sync_->ExportPending();
  ASSERT_FALSE(FolderEntries().isEmpty());

  QSignalSpy spy(&*sync_, &PlaylistFolderSync::PlaylistFileRemoved);
  playlist_manager_->Favorite(id, false);
  EXPECT_EQ(1, spy.count());
  EXPECT_TRUE(FolderEntries().isEmpty());
  EXPECT_TRUE(sync_->FilePath(id).isEmpty());

  // Changes to the playlist aren't exported anymore.
  playlist_manager_->playlist(id)->InsertItems(PlaylistItemPtrList() << MakeStreamItem(u"Two"_s));
  sync_->ExportPending();
  EXPECT_TRUE(FolderEntries().isEmpty());

}

TEST_F(PlaylistFolderSyncTest, DeleteRemovesFile) {

  SetSyncSettings(true);
  const int id = AddPlaylist(u"Rock"_s, { u"One"_s });
  sync_->ExportPending();
  ASSERT_FALSE(FolderEntries().isEmpty());

  playlist_manager_->Delete(id);
  sync_->ExportPending();
  EXPECT_TRUE(FolderEntries().isEmpty());

}

TEST_F(PlaylistFolderSyncTest, ClosingFavoriteKeepsFile) {

  SetSyncSettings(true);
  const int id = AddPlaylist(u"Rock"_s, { u"One"_s });
  sync_->ExportPending();

  ASSERT_TRUE(playlist_manager_->Close(id));
  sync_->ExportPending();
  QCoreApplication::processEvents();
  EXPECT_EQ(QStringList() << u"Rock.m3u8"_s, FolderEntries());

}

TEST_F(PlaylistFolderSyncTest, FileNotWrittenBySyncIsNeverReplaced) {

  ASSERT_TRUE(QDir().mkpath(folder_));
  {
    QFile file(FilePath(u"Rock.m3u8"_s));
    ASSERT_TRUE(file.open(QIODevice::WriteOnly));
    file.write("mine\n");
  }

  SetSyncSettings(true);
  const int id = AddPlaylist(u"Rock"_s, { u"One"_s });
  sync_->ExportPending();

  EXPECT_EQ(u"mine\n"_s, ReadFile(FilePath(u"Rock.m3u8"_s)));
  EXPECT_EQ(FilePath(u"Rock (2).m3u8"_s), sync_->FilePath(id));
  EXPECT_TRUE(ReadFile(FilePath(u"Rock (2).m3u8"_s)).contains(u"http://example.com/One\n"_s));

  // Deleting the playlist only removes its own file.
  playlist_manager_->Delete(id);
  EXPECT_EQ(QStringList() << u"Rock.m3u8"_s, FolderEntries());

}

TEST_F(PlaylistFolderSyncTest, PlaylistsWithTheSameNameGetUniqueFiles) {

  SetSyncSettings(true);
  const int id1 = AddPlaylist(u"Mix"_s, { u"One"_s });
  const int id2 = AddPlaylist(u"Mix"_s, { u"Two"_s });
  sync_->ExportPending();

  EXPECT_EQ(QStringList() << u"Mix (2).m3u8"_s << u"Mix.m3u8"_s, FolderEntries());
  EXPECT_NE(sync_->FilePath(id1), sync_->FilePath(id2));
  EXPECT_TRUE(ReadFile(sync_->FilePath(id1)).contains(u"/One"_s));
  EXPECT_TRUE(ReadFile(sync_->FilePath(id2)).contains(u"/Two"_s));

}

TEST_F(PlaylistFolderSyncTest, UnchangedFileIsNotRewritten) {

  SetSyncSettings(true);
  const int id = AddPlaylist(u"Rock"_s, { u"One"_s });
  sync_->ExportPending();

  const QDateTime old_time = QDateTime::currentDateTime().addDays(-10);
  {
    QFile file(sync_->FilePath(id));
    ASSERT_TRUE(file.open(QIODevice::ReadWrite));
    ASSERT_TRUE(file.setFileTime(old_time, QFileDevice::FileModificationTime));
  }

  // Disabling and enabling again exports all playlists.
  SetSyncSettings(false);
  SetSyncSettings(true);
  sync_->ExportPending();
  EXPECT_EQ(old_time.toSecsSinceEpoch(), QFileInfo(sync_->FilePath(id)).lastModified().toSecsSinceEpoch());

}

TEST_F(PlaylistFolderSyncTest, DisabledSyncLeavesFilesAlone) {

  SetSyncSettings(true);
  const int id = AddPlaylist(u"Rock"_s, { u"One"_s });
  sync_->ExportPending();
  const QString content = ReadFile(FilePath(u"Rock.m3u8"_s));

  SetSyncSettings(false);
  playlist_manager_->playlist(id)->InsertItems(PlaylistItemPtrList() << MakeStreamItem(u"Two"_s));
  playlist_manager_->Rename(id, u"Renamed"_s);
  sync_->ExportPending();
  EXPECT_EQ(QStringList() << u"Rock.m3u8"_s, FolderEntries());
  EXPECT_EQ(content, ReadFile(FilePath(u"Rock.m3u8"_s)));

  // Enabling again catches up with the changes.
  SetSyncSettings(true);
  sync_->ExportPending();
  EXPECT_EQ(QStringList() << u"Renamed.m3u8"_s, FolderEntries());
  EXPECT_TRUE(ReadFile(FilePath(u"Renamed.m3u8"_s)).contains(u"/Two"_s));

}

TEST_F(PlaylistFolderSyncTest, PlaylistDeletedWhileDisabledIsRemovedWhenEnabled) {

  SetSyncSettings(true);
  const int id = AddPlaylist(u"Rock"_s, { u"One"_s });
  sync_->ExportPending();

  SetSyncSettings(false);
  playlist_manager_->Delete(id);
  QCoreApplication::processEvents();
  EXPECT_EQ(QStringList() << u"Rock.m3u8"_s, FolderEntries());

  SetSyncSettings(true);
  sync_->ExportPending();
  EXPECT_TRUE(FolderEntries().isEmpty());

}

TEST_F(PlaylistFolderSyncTest, ClosedFavoriteIsExportedFromDatabase) {

  // The playlist is saved to the database and closed while the sync is disabled.
  const int id = AddPlaylist(u"Closed"_s, { u"One"_s, u"Two"_s });
  playlist_manager_->playlist(id)->SavePending();
  ASSERT_TRUE(playlist_manager_->Close(id));
  QSignalSpy saved(&*playlist_backend_, &PlaylistBackend::PlaylistSaved);
  ASSERT_TRUE(saved.count() > 0 || saved.wait(5000));

  QSignalSpy spy(&*sync_, &PlaylistFolderSync::PlaylistExported);
  SetSyncSettings(true);
  sync_->ExportPending();
  ASSERT_TRUE(spy.count() > 0 || spy.wait(5000));

  const QString content = ReadFile(FilePath(u"Closed.m3u8"_s));
  EXPECT_TRUE(content.contains(u"http://example.com/One\n"_s));
  EXPECT_TRUE(content.contains(u"http://example.com/Two\n"_s));

}

TEST_F(PlaylistFolderSyncTest, FileMapSurvivesRestart) {

  ASSERT_TRUE(QDir().mkpath(folder_));
  {
    QFile file(FilePath(u"Rock.m3u8"_s));
    ASSERT_TRUE(file.open(QIODevice::WriteOnly));
    file.write("mine\n");
  }
  SetSyncSettings(true);
  const int id = AddPlaylist(u"Rock"_s, { u"One"_s });
  sync_->ExportPending();
  ASSERT_EQ(FilePath(u"Rock (2).m3u8"_s), sync_->FilePath(id));

  // A new sync, like when starting again, keeps writing to the same file rather than another one.
  sync_ = std::make_unique<PlaylistFolderSync>(playlist_manager_, playlist_backend_);
  sync_->ReloadSettings();
  sync_->ExportPending();
  EXPECT_EQ(FilePath(u"Rock (2).m3u8"_s), sync_->FilePath(id));
  EXPECT_EQ(QStringList() << u"Rock (2).m3u8"_s << u"Rock.m3u8"_s, FolderEntries());

}

TEST(PlaylistFolderSyncFilenameTest, SafeFilename) {

  EXPECT_EQ(u"Rock"_s, PlaylistFolderSync::SafeFilename(u"Rock"_s, u"m3u8"_s));
  EXPECT_EQ(u"ACDC Live"_s, PlaylistFolderSync::SafeFilename(u"AC/DC: Live?"_s, u"m3u8"_s));
  EXPECT_EQ(u"hidden"_s, PlaylistFolderSync::SafeFilename(u"..hidden"_s, u"m3u8"_s));
  EXPECT_EQ(u"CON_"_s, PlaylistFolderSync::SafeFilename(u"CON"_s, u"m3u8"_s));
  EXPECT_EQ(u"Playlist"_s, PlaylistFolderSync::SafeFilename(u"  /?  "_s, u"m3u8"_s));
  EXPECT_EQ(u"Café ☕"_s, PlaylistFolderSync::SafeFilename(u"Café ☕"_s, u"m3u8"_s));

  // Long names fit with the extension and a suffix within 255 bytes, multibyte characters are not split.
  const QString shortened = PlaylistFolderSync::SafeFilename(QString(300, QChar(0x00E9)), u"m3u8"_s);
  EXPECT_LE(shortened.toUtf8().size() + 5 + 8, 255);
  EXPECT_EQ(shortened, QString(shortened.size(), QChar(0x00E9)));

}

}  // namespace
