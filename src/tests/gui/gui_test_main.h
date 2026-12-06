/*
 *    This file is part of the welle.io.
 *    This file was generated with the help of an AI assistant (Claude Code).
 *
 *    welle.io is free software; you can redistribute it and/or modify
 *    it under the terms of the GNU General Public License as published by
 *    the Free Software Foundation; either version 2 of the License, or
 *    (at your option) any later version.
 *
 *    welle.io is distributed in the hope that it will be useful,
 *    but WITHOUT ANY WARRANTY; without even the implied warranty of
 *    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *    GNU General Public License for more details.
 *
 *    You should have received a copy of the GNU General Public License
 *    along with welle.io; if not, write to the Free Software
 *    Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 *
 */

#ifndef GUI_TEST_MAIN_H
#define GUI_TEST_MAIN_H

#include <QApplication>
#include <QDir>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QQuickWindow>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

// The tests render with OpenGL like welle-io on a desktop, so that shadows
// and other shader effects are drawn. Without OpenGL (or with
// QT_QUICK_BACKEND set) Qt Quick uses its software renderer.
inline void selectGraphicsApi()
{
    if (!qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND"))
        return;
    QOpenGLContext context;
    QOffscreenSurface surface;
    surface.create();
    if (context.create() && context.makeCurrent(&surface)) {
        context.doneCurrent();
        // The offscreen platform reports no OpenGL support, Qt Quick would
        // choose the software renderer without the explicit backend
        qputenv("QT_QUICK_BACKEND", "rhi");
        qputenv("QSG_RHI_BACKEND", "opengl");
    } else {
        qputenv("QT_QUICK_BACKEND", "software");
    }
}

// The offscreen platform (no display) with a large screen. Its default
// screen is 800 x 600, OpenGL doesn't draw outside of it.
inline void useOffscreenPlatform(const QString& configDir)
{
    const QByteArray platform = qgetenv("QT_QPA_PLATFORM");
    if (!platform.isEmpty() && platform != "offscreen")
        return;
    QString config = configDir + "/offscreen.json";
    QFile file(config);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(R"({"screens": [{"name": "test", "x": 0, "y": 0, "width": 2560, "height": 1600,
                        "logicalDpi": 96, "logicalBaseDpi": 96, "dpr": 1}]})");
        file.close();
#ifdef Q_OS_WIN
        // Qt splits the platform options at ':', so "C:/..." would end the
        // file name after the drive letter. configDir is below the current
        // directory, the relative path has no drive.
        config = QDir::current().relativeFilePath(config);
#endif
        qputenv("QT_QPA_PLATFORM", ("offscreen:configfile=" + config).toUtf8());
    } else {
        qputenv("QT_QPA_PLATFORM", "offscreen");
    }
}

// Every test process gets its own, empty settings and data folder, so that
// the tests neither depend on each other nor touch an installed welle.io.
// Call after the application name is set and before QApplication.
inline void isolateUserData(const QString& configDir, const QString& dataDir)
{
    // QSettings and the QML Settings: an INI file in configDir. Without it
    // they would use the registry (Windows) and ~/Library/Preferences (macOS).
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, configDir);
    QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, configDir + "/system");

#if defined(Q_OS_UNIX) && !defined(Q_OS_DARWIN)
    // QStandardPaths (e.g. the station logos) follows the XDG variables
    qputenv("XDG_CONFIG_HOME", QFile::encodeName(configDir));
    qputenv("XDG_DATA_HOME", QFile::encodeName(dataDir));
#else
    // QStandardPaths ignores the XDG variables here. Its test mode uses
    // folders of its own (~/.qttest on macOS, below the home folder, which
    // follows HOME; AppData\...\qttest on Windows, shared by all test
    // processes: the tests that store logos lock the resource
    // "station_logos", see CMakeLists.txt). Start without logos.
    QStandardPaths::setTestModeEnabled(true);
#ifdef Q_OS_DARWIN
    qputenv("HOME", QFile::encodeName(dataDir));
#endif
    QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/logos").removeRecursively();
#endif
}

// main() for the GUI tests. The tests run without a display and with
// their own, empty settings and data directory, so they neither need nor
// change the settings of an installed welle.io. The user interface is
// English, unless WELLE_TEST_LANGUAGE sets a locale (e.g. de_DE.UTF-8).
#ifdef Q_OS_WIN
/* Below the current directory, see useOffscreenPlatform() */
#define WELLE_PLATFORM_DIR QTemporaryDir platformDir(QDir::currentPath() + "/offscreen-XXXXXX")
#else
#define WELLE_PLATFORM_DIR QTemporaryDir platformDir
#endif

#define WELLE_GUI_TEST_MAIN(TestClass) \
int main(int argc, char** argv) \
{ \
    WELLE_PLATFORM_DIR; \
    useOffscreenPlatform(platformDir.path()); \
    qputenv("LC_ALL", qEnvironmentVariableIsEmpty("WELLE_TEST_LANGUAGE") \
                      ? QByteArray("C.UTF-8") : qgetenv("WELLE_TEST_LANGUAGE")); \
    QCoreApplication::setOrganizationName("welle.io"); \
    QCoreApplication::setOrganizationDomain("welle.io"); \
    QCoreApplication::setApplicationName("welle.io"); \
    QTemporaryDir configDir; \
    QTemporaryDir dataDir; /* e.g. the station logos */ \
    isolateUserData(configDir.path(), dataDir.path()); \
    QApplication app(argc, argv); \
    selectGraphicsApi(); \
    TestClass test; \
    return QTest::qExec(&test, argc, argv); \
}

#endif // GUI_TEST_MAIN_H
