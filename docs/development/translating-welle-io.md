# Translating welle.io

welle.io uses the translation tools of Qt (Qt Linguist). The texts of each
language are in a `.ts` file in `src/welle-gui/i18n/` (e.g. `de_DE.ts`). The
build compiles them into `.qm` files and embeds those into welle-io; the
`.qm` files are not part of the repository.

The Qt Linguist tools are part of every Qt installation from the Qt online
installer. On Debian and Ubuntu they are in the packages `qt6-tools-dev` and
`qt6-l10n-tools`. See [Building](building.md) for how to build welle.io.

More about the tools: [Qt Linguist Manual](https://doc.qt.io/qt-6/qtlinguist-index.html).

## Improve an existing translation

1. Update the `.ts` files with the current texts of the source code
   (runs `lupdate`):

    ```sh
    cmake --build build --target update_translations
    ```

2. Open the `.ts` file of your language, e.g. `src/welle-gui/i18n/de_DE.ts`,
   in Qt Linguist and translate the unfinished texts.
3. Build welle.io again (`cmake --build build`) and start it. welle.io uses
   the language of the system or the one chosen in *Settings → General →
   Language*. To test another language without changing the settings, start
   welle.io with a different locale, e.g. `LC_ALL=de_DE.UTF-8 build/welle-io`
   on Linux.
4. Commit the `.ts` file and create a pull request.

## Add a new language

The example adds the language `xx_YY`.

1. Add `src/welle-gui/i18n/xx_YY.ts` to the list `welle_io_ts_files` in
   `CMakeLists.txt`.
2. Run the target `update_translations` as above. It creates the new file
   `src/welle-gui/i18n/xx_YY.ts` with all texts.
3. Add the language at the **end** of the language list in
   `src/welle-gui/QML/settings/GeneralSettings.qml`, e.g.
   `ListElement { label: "Name of the language"; langCode: "xx_YY" }`.
   The setting saves the position in this list, so entries in the middle
   would change the language of existing installations.
4. Translate the texts in Qt Linguist, build and test as above.
5. Commit `xx_YY.ts`, `CMakeLists.txt` and `GeneralSettings.qml` and create a
   pull request.
