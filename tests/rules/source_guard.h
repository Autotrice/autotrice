// Reads the source tree for the guard tests that keep a removed pattern from coming back.
#pragma once

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QRegularExpression>
#include <QStringList>

#ifndef COCKATRICE_SOURCE_DIR
#error "add this test to the files that get COCKATRICE_SOURCE_DIR in tests/rules/CMakeLists.txt"
#endif

/// `file:line` of every match of @p pattern, comments left out, in the .cpp and .h files under @p directory (relative
/// to the repository). A directory with no such file is reported too, so a moved tree cannot pass the guard.
inline QStringList
sourceMatches(const QString &directory, const QRegularExpression &pattern, const QStringList &skippedFiles = {})
{
    const QDir repo(QStringLiteral(COCKATRICE_SOURCE_DIR));
    static const QRegularExpression comment(QStringLiteral("//[^\\n]*|/\\*[\\s\\S]*?\\*/"));
    QStringList matches;
    int files = 0;
    QDirIterator it(repo.absoluteFilePath(directory), {QStringLiteral("*.cpp"), QStringLiteral("*.h")}, QDir::Files,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        QFile file(it.next());
        if (skippedFiles.contains(it.fileName()) || !file.open(QIODevice::ReadOnly)) {
            continue;
        }
        ++files;
        QString code;
        qsizetype copied = 0;
        const QString text = QString::fromUtf8(file.readAll());
        for (auto match = comment.globalMatch(text); match.hasNext();) {
            const QRegularExpressionMatch found = match.next();
            code += text.mid(copied, found.capturedStart() - copied);
            code += QString(found.captured().count(QLatin1Char('\n')), QLatin1Char('\n'));
            copied = found.capturedEnd();
        }
        code += text.mid(copied);
        for (auto match = pattern.globalMatch(code); match.hasNext();) {
            const auto line = code.left(match.next().capturedStart()).count(QLatin1Char('\n')) + 1;
            matches << QStringLiteral("%1:%2").arg(repo.relativeFilePath(file.fileName())).arg(line);
        }
    }
    if (files == 0) {
        matches << QStringLiteral("no sources under ") + directory;
    }
    return matches;
}
