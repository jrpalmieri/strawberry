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

#ifndef PLAYLISTFOLDERSYNCSETTINGSPAGE_H
#define PLAYLISTFOLDERSYNCSETTINGSPAGE_H

#include <QObject>

#include "settingspage.h"

class SettingsDialog;
class Ui_PlaylistFolderSyncSettingsPage;

class PlaylistFolderSyncSettingsPage : public SettingsPage {
  Q_OBJECT

 public:
  explicit PlaylistFolderSyncSettingsPage(SettingsDialog *dialog, QWidget *parent = nullptr);
  ~PlaylistFolderSyncSettingsPage() override;

  void Load() override;
  void Save() override;

 private Q_SLOTS:
  void EnabledToggled(const bool enabled);
  void SelectFolder();

 private:
  Ui_PlaylistFolderSyncSettingsPage *ui_;
};

#endif  // PLAYLISTFOLDERSYNCSETTINGSPAGE_H
