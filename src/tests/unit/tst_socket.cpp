/*
 * Socket ownership transfer regression tests.
 * This file is part of welle.io.
 * This file was generated with the help of an AI assistant (OpenAI Codex).
 *
 * welle.io is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * welle.io is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with welle.io; if not, write to the Free Software Foundation,
 * Inc., 59 Temple Place, Suite 330, Boston, MA 02111-1307 USA.
 */

#include <QtTest>
#include <limits>
#include <iostream>
#include <sstream>
#include <utility>
#include <vector>
#ifdef Q_OS_LINUX
#include <dirent.h>
#include <cerrno>
#endif
#include "various/Socket.h"

namespace {
#ifdef Q_OS_LINUX
int descriptorCount()
{
    DIR* directory = opendir("/proc/self/fd");
    if (!directory) return -1;
    int count = 0;
    errno = 0;
    while (const auto* entry = readdir(directory)) {
        if (entry->d_name[0] != '.') ++count;
    }
    const bool complete = errno == 0;
    closedir(directory);
    return complete ? count : -1;
}
#endif

// Use the same Socket listener API as tst_rtl_tcp, without Qt Network.
// Blocking peer operations are bounded by the CTest TIMEOUT for this suite.
struct Listener {
    Socket socket;
    int port = 0;

    bool open() {
        for (port = 42334; port < 42434; ++port) {
            if (socket.bind(port) && socket.listen()) return true;
            socket.close();
        }
        return false;
    }
};

struct Connection {
    Socket socket;
    Socket peer;

    bool open() {
        Listener server;
        if (!server.open() || !socket.connect("127.0.0.1", server.port, 1))
            return false;
        peer = server.socket.accept();
        return peer.valid();
    }
};

bool disconnected(Socket& peer)
{
    char byte;
    return peer.recv(&byte, 1, 0) == 0;
}

bool sendsData(Socket& socket, Socket& peer)
{
    const QByteArray message("move test");
    if (socket.send(message.constData(), size_t(message.size()), MSG_NOSIGNAL) != message.size())
        return false;
    QByteArray received(message.size(), '\0');
    size_t have = 0;
    while (have < size_t(message.size())) {
        const auto n = peer.recv(received.data() + have, size_t(message.size()) - have, 0);
        if (n <= 0) return false;
        have += size_t(n);
    }
    return received == message;
}
}

class TestSocket : public QObject {
    Q_OBJECT
private slots:
    void refusedConnectionDoesNotLeak() {
        Listener reserved;
        QVERIFY(reserved.open());
        const int port = reserved.port;
        reserved.socket.close();
#ifdef Q_OS_LINUX
        const int before = descriptorCount();
        QVERIFY(before >= 0);
#endif
        for (int i = 0; i < 16; ++i) {
            Socket connection;
            QVERIFY(!connection.connect("127.0.0.1", port, 1));
            QVERIFY(!connection.valid());
        }
#ifdef Q_OS_LINUX
        QCOMPARE(descriptorCount(), before);
#endif
    }

    void invalidTimeoutIsReported_data() {
        QTest::addColumn<int>("timeout");
        QTest::newRow("negative") << -1;
        QTest::newRow("milliseconds-overflow") << std::numeric_limits<int>::max() / 1000 + 1;
    }

    void invalidTimeoutIsReported() {
        QFETCH(int, timeout);
        struct LogCapture {
            std::ostringstream output;
            std::streambuf* previous = std::clog.rdbuf(output.rdbuf());
            ~LogCapture() { std::clog.rdbuf(previous); }
        } log;
        Socket connection;
        QVERIFY(!connection.connect("127.0.0.1", 1, timeout));
        QVERIFY(!connection.valid());
        QVERIFY(log.output.str().find("Invalid connection timeout") != std::string::npos);
    }

    void connectingTwicePreservesOriginal() {
        Connection connection;
        QVERIFY(connection.open());
        Listener other;
        QVERIFY(other.open());
        QVERIFY(!connection.socket.connect("127.0.0.1", other.port, 1));
        QVERIFY(sendsData(connection.socket, connection.peer));
    }

    void highDescriptorConnects() {
#ifdef Q_OS_LINUX
        Listener server;
        QVERIFY(server.open());
        struct Descriptors {
            std::vector<int> values;
            ~Descriptors() { for (int fd : values) ::close(fd); }
        } held;
        int fd;
        do {
            fd = ::open("/dev/null", O_RDONLY | O_CLOEXEC);
            if (fd == -1) QSKIP("Descriptor limit too small for FD_SETSIZE test");
            held.values.push_back(fd);
        } while (fd < FD_SETSIZE + 4);
        Socket connection;
        QVERIFY(connection.connect("127.0.0.1", server.port, 1));
        Socket peer = server.socket.accept();
        QVERIFY(peer.valid());
        QVERIFY(sendsData(connection, peer));
#else
        QSKIP("POSIX descriptor range test");
#endif
    }

    void moveAssignment_data() {
        QTest::addColumn<bool>("sourceValid");
        QTest::addColumn<bool>("targetValid");
        QTest::newRow("empty-to-empty") << false << false;
        QTest::newRow("connected-to-empty") << true << false;
        QTest::newRow("empty-to-connected") << false << true;
        QTest::newRow("connected-to-connected") << true << true;
    }

    void moveAssignment() {
        QFETCH(bool, sourceValid);
        QFETCH(bool, targetValid);
        Connection source, target;
        if (sourceValid) QVERIFY(source.open());
        if (targetValid) QVERIFY(target.open());

        Socket& result = (target.socket = std::move(source.socket));
        QCOMPARE(&result, &target.socket);
        QVERIFY(!source.socket.valid());
        QCOMPARE(target.socket.valid(), sourceValid);
        if (targetValid) QVERIFY(disconnected(target.peer));
        if (sourceValid) {
            QVERIFY(sendsData(target.socket, source.peer));
            target.socket.close();
            QVERIFY(disconnected(source.peer));
        }
    }

    void selfMove_data() {
        QTest::addColumn<bool>("connected");
        QTest::newRow("empty") << false;
        QTest::newRow("connected") << true;
    }

    void moveAssignmentReleasesDescriptor_data() {
        QTest::addColumn<bool>("sourceValid");
        QTest::newRow("empty-to-connected") << false;
        QTest::newRow("connected-to-connected") << true;
    }

    void moveAssignmentReleasesDescriptor() {
#ifdef Q_OS_LINUX
        QFETCH(bool, sourceValid);
        if (descriptorCount() < 0) QSKIP("/proc/self/fd is unavailable");
        Connection source, target;
        if (sourceValid) QVERIFY(source.open());
        QVERIFY(target.open());
        const int before = descriptorCount();
        QVERIFY(before >= 0);
        target.socket = std::move(source.socket);
        // The old peer still owns its descriptor. shutdown() alone disconnects
        // it but leaks the replaced destination descriptor.
        const int after = descriptorCount();
        QVERIFY(after >= 0);
        QCOMPARE(after, before - 1);
        QVERIFY(disconnected(target.peer));
        if (sourceValid) QVERIFY(sendsData(target.socket, source.peer));
#else
        QSKIP("Descriptor counting requires Linux procfs");
#endif
    }

    void selfMove() {
        QFETCH(bool, connected);
        Connection connection;
        if (connected) QVERIFY(connection.open());
        Socket& alias = connection.socket;
        Socket& result = (connection.socket = std::move(alias));
        QCOMPARE(&result, &connection.socket);
        QCOMPARE(connection.socket.valid(), connected);
        if (connected) QVERIFY(sendsData(connection.socket, connection.peer));
    }

    void moveConstruction_data() { selfMove_data(); }

    void moveConstruction() {
        QFETCH(bool, connected);
        Connection connection;
        if (connected) QVERIFY(connection.open());
        {
            Socket moved(std::move(connection.socket));
            QVERIFY(!connection.socket.valid());
            QCOMPARE(moved.valid(), connected);
            if (connected) QVERIFY(sendsData(moved, connection.peer));
        }
        if (connected) QVERIFY(disconnected(connection.peer));
    }
};

QTEST_GUILESS_MAIN(TestSocket)
#include "tst_socket.moc"
