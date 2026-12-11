# Playlist folder sync: keeps favorite playlists in sync with a folder of playlist files.
# Kept in its own file and included from CMakeLists.txt, so the upstream source lists stay untouched.

list(APPEND SOURCES
  src/playlist/playlistfoldersync.cpp
  src/settings/playlistfoldersyncsettingspage.cpp
)

list(APPEND HEADERS
  src/playlist/playlistfoldersync.h
  src/settings/playlistfoldersyncsettingspage.h
)

list(APPEND UI
  src/settings/playlistfoldersyncsettingspage.ui
)
