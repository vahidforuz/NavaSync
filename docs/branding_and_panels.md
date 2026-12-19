# Collapsible side panels and NavaSync branding

Status: implemented and statically verified (`flutter analyze`, pure Dart
tests, and a `-Wall -Werror` syntax check of the GTK runner). **Not visually
verified.** The application was not launched and not rebuilt.

## Side panels

- **Desktop.**
  - Each side panel has a collapse button (« or ») at the right end of its
    tab header, next to Pipeline and next to Overlays. Tooltips: "Hide left
    panel" and "Hide right panel".
  - Hiding and showing slide the panel over 160 ms (instant with reduced
    motion), and the score takes the space.
  - Once closed, a panel is removed from the tree.
  - The toolbar toggles (`tb-left-panel`, `tb-right-panel`) and the View
    menu (Left panel, Right panel) restore it. Their tooltips read "Show
    left panel (…)" or "Hide left panel (…)", and likewise for the right
    panel.
  - Every control uses the existing `AppState.leftVisible` and
    `rightVisible`, so they stay in step. The two panels are independent,
    which allows all four configurations.
- **Restoring.**
  - A panel reopens at its previous width (`leftWidth` and `rightWidth`,
    unchanged by hiding) and on its previous tab (`AppState.leftPanelTab`
    and `rightPanelTab`).
  - Filters, the selection and the inspector settings already live in
    `AppState`, so they are unaffected.
- **No reloading.** Hiding a panel only changes the width of the score area:
  - no score regeneration, no recognition restart;
  - metronome playback and the Follow Score cursor continue;
  - zoom and scroll positions are kept.
- **Tablets.**
  - Landscape: the inline panels have the same header button, which closes
    the panel; the rail's Pages and Inspector buttons reopen it ("Show left
    panel" or "Show right panel").
  - Portrait: the drawers have the button too, and it closes the drawer.
- **Phones.** No permanent panels. Pages, Inspector, Properties and Overlays
  stay in bottom sheets, without a collapse button.
- **Persistence.** Panel visibility is saved in each project's workspace
  settings, as before. There is no application-wide preference store for
  layout, so none was added.

## Branding

- **Original icon:** `/home/vahid/NavaSync/Nava_Sync_Waveform_Icon.png`,
  1254 × 1254 RGBA, left unchanged.
- **Copies:**
  - `app/assets/icons/source/Nava_Sync_Waveform_Icon.png`: the original,
    kept as the master and not bundled;
  - `app/assets/icons/navasync_icon.png`: 256 × 256, a bundled Flutter
    asset (`pubspec.yaml`).
- **Window title:** the runner (`linux/runner/my_application.cc`) uses
  "NavaSync" for the header bar or title and for `g_set_application_name`.
- **Window icon:**
  - loaded at start-up from `<bundle>/data/flutter_assets/assets/icons/navasync_icon.png`,
    found from `/proc/self/exe` (no absolute source path);
  - set on the window and as the default for dialogs;
  - icon-theme name `dev.navasync.navasync_app` as a fallback.
- **Launcher entry:**
  - `linux/packaging/dev.navasync.navasync_app.desktop` (passes
    `desktop-file-validate`): `Name=NavaSync`, `Icon=` and `StartupWMClass=`
    set to the application ID;
  - icon theme PNGs at 16–512 px in `linux/packaging/icons/hicolor/`;
  - `linux/packaging/install_desktop_entry.sh` installs both for the current
    user;
  - CMake copies all of them into `bundle/share/navasync/`.
- **In-app logo:** `NavaLogo` (home screen) shows the bundled icon instead of
  a drawn mark.
- **Names left as they were:** the executable `navasync_app`, the
  application ID `dev.navasync.navasync_app`, the package `navasync_app` and
  the directories.
- **Other platforms:** this repository has no Android, iOS, Windows or macOS
  runner, so there was nothing to configure. No runner was created.

## Limitations

- **Visual verification:** neither the panels nor the icon have been seen
  running.
- **Taskbar and dock (GNOME, KDE, Wayland):** shells match the window to a
  launcher entry by application ID. Without the installed `.desktop` entry,
  some docks show a generic icon even though the window icon is set. Run
  the install script once.
- **WSLg:** Windows shows the window icon of the X11/XWayland window. Start
  menu entries come from `.desktop` files in system locations (for example
  `/usr/share/applications`). The per-user entry may not appear there, and
  WSLg may cache icons until `wsl --shutdown`.
- **The icon's look:** it has a translucent glow on a transparent
  background, so at 16–24 px it may look faint. It was used unchanged, as
  requested.

## Manual verification

1. Desktop (at least 1280 px wide):
   - hide the left panel with «, then the right with »;
   - restore each from the toolbar and from View;
   - check the four combinations;
   - check the tabs come back as they were left;
   - while doing this, with a note selected, annotations on screen and the
     metronome playing in Follow Score, nothing should reset.
2. Resize a panel, hide it, show it again: the same width.
3. Tablet, 1024 × 768: the header button closes the inline panel; the rail
   reopens it. At 768 × 1024 the drawer's button closes the drawer.
4. Phone, 390 × 844: Pages and Inspector stay sheets, without a collapse
   button.
5. Window title "NavaSync"; the NavaSync icon in the title bar, taskbar and
   Alt+Tab switcher; after the install script, in the launcher too.

## Commands

```bash
cd /home/vahid/NavaSync/app
flutter analyze
flutter test $(grep -L testWidgets test/*_test.dart)
rm -f .dart_tool/flutter_build/*/release_bundle_linux-x64_assets.stamp   # new icons and assets
flutter build linux --release
./build/linux/x64/release/bundle/share/navasync/install_desktop_entry.sh   # launcher entry and icons
./build/linux/x64/release/bundle/navasync_app
# Undo the launcher entry: linux/packaging/install_desktop_entry.sh --uninstall
```
