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

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QLineEdit>
#include <QPushButton>
#include <QStringList>

#include "core/iconloader.h"
#include "core/settings.h"
#include "constants/playlistfoldersyncsettings.h"
#include "playlistparsers/playlistparser.h"
#include "settingsdialog.h"
#include "playlistfoldersyncsettingspage.h"
#include "ui_playlistfoldersyncsettingspage.h"

using namespace Qt::Literals::StringLiterals;
using namespace PlaylistFolderSyncSettings;

PlaylistFolderSyncSettingsPage::PlaylistFolderSyncSettingsPage(SettingsDialog *dialog, QWidget *parent)
    : SettingsPage(dialog, parent),
      ui_(new Ui_PlaylistFolderSyncSettingsPage) {

  ui_->setupUi(this);
  setWindowIcon(IconLoader::Load(u"document-open-folder"_s, true, 0, 32));
  ui_->select_folder->setIcon(IconLoader::Load(u"document-open-folder"_s));

  // Only the formats which can be saved are offered, the parser isn't used for loading here.
  const PlaylistParser parser(nullptr);
  const QStringList extensions = parser.file_extensions(PlaylistParser::Type::Save);
  for (const QString &extension : extensions) {
    ui_->format->addItem(extension, extension);
  }

  ui_->path_type->addItem(tr("Automatic"), static_cast<int>(PlaylistSettings::PathType::Automatic));
  ui_->path_type->addItem(tr("Absolute"), static_cast<int>(PlaylistSettings::PathType::Absolute));
  ui_->path_type->addItem(tr("Relative"), static_cast<int>(PlaylistSettings::PathType::Relative));

  QObject::connect(ui_->enabled, &QCheckBox::toggled, this, &PlaylistFolderSyncSettingsPage::EnabledToggled);
  QObject::connect(ui_->select_folder, &QPushButton::clicked, this, &PlaylistFolderSyncSettingsPage::SelectFolder);

  PlaylistFolderSyncSettingsPage::Load();

}

PlaylistFolderSyncSettingsPage::~PlaylistFolderSyncSettingsPage() { delete ui_; }

void PlaylistFolderSyncSettingsPage::Load() {

  Settings s;
  s.beginGroup(kSettingsGroup);
  ui_->enabled->setChecked(s.value(kEnabled, kDefaultEnabled).toBool());
  ui_->folder->setText(QDir::toNativeSeparators(s.value(kFolder).toString()));
  const int format_index = ui_->format->findData(s.value(kExtension, QLatin1String(kDefaultExtension)).toString().toLower());
  ui_->format->setCurrentIndex(format_index == -1 ? ui_->format->findData(QLatin1String(kDefaultExtension)) : format_index);
  const int path_type_index = ui_->path_type->findData(s.value(kPathType, static_cast<int>(kDefaultPathType)).toInt());
  ui_->path_type->setCurrentIndex(path_type_index == -1 ? 0 : path_type_index);
  s.endGroup();

  EnabledToggled(ui_->enabled->isChecked());

  Init(ui_->layout_playlistfoldersyncsettingspage->parentWidget());

}

void PlaylistFolderSyncSettingsPage::Save() {

  Settings s;
  s.beginGroup(kSettingsGroup);
  s.setValue(kEnabled, ui_->enabled->isChecked());
  s.setValue(kFolder, QDir::fromNativeSeparators(ui_->folder->text().trimmed()));
  s.setValue(kExtension, ui_->format->currentData().toString());
  s.setValue(kPathType, ui_->path_type->currentData().toInt());
  s.endGroup();

}

void PlaylistFolderSyncSettingsPage::EnabledToggled(const bool enabled) {

  ui_->options->setEnabled(enabled);

}

void PlaylistFolderSyncSettingsPage::SelectFolder() {

  const QString start = ui_->folder->text().isEmpty() ? QDir::homePath() : ui_->folder->text();
  const QString folder = QFileDialog::getExistingDirectory(this, tr("Select playlist folder"), start);
  if (!folder.isEmpty()) {
    ui_->folder->setText(QDir::toNativeSeparators(folder));
  }

}
