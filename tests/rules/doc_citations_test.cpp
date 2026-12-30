// Checks doc citations in code comments: every docs/<file>.md cited must exist in this repo, every
// docs/<file>.md, "<Section>" must name a heading or bold term in that file, and no plan-*.md citation may remain.
// Part of the tests/rules suite; COCKATRICE_SOURCE_DIR is set by CMake so it works from any working directory.

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <gtest/gtest.h>

namespace
{

QString sourceRoot()
{
#ifdef COCKATRICE_SOURCE_DIR
    return QString::fromUtf8(COCKATRICE_SOURCE_DIR);
#else
    return QFileInfo(QString::fromUtf8(__FILE__)).dir().absoluteFilePath("../..");
#endif
}

bool isCppLike(const QString &suffix)
{
    static const QSet<QString> suffixes = {"h",   "hpp", "hxx", "hh",   "c",  "cc", "cpp", "cxx",
                                           "m",   "mm",  "inl", "ipp",  "proto"};
    return suffixes.contains(suffix);
}

bool isHashLike(const QString &suffix)
{
    static const QSet<QString> suffixes = {"py", "sh", "bash", "cmake", "yml", "yaml"};
    return suffixes.contains(suffix);
}

QString cLikeComments(const QString &text)
{
    QString out;
    const qsizetype n = text.size();
    qsizetype i = 0;
    while (i < n) {
        const QChar c = text.at(i);
        const QChar next = i + 1 < n ? text.at(i + 1) : QChar();
        if (c == QLatin1Char('/') && next == QLatin1Char('/')) {
            i += 2;
            if (i < n && (text.at(i) == QLatin1Char('/') || text.at(i) == QLatin1Char('!'))) {
                ++i;
            }
            while (i < n && text.at(i) != QLatin1Char('\n')) {
                out += text.at(i++);
            }
            out += QLatin1Char('\n');
            continue;
        }
        if (c == QLatin1Char('/') && next == QLatin1Char('*')) {
            i += 2;
            qsizetype end = text.indexOf(QStringLiteral("*/"), i);
            if (end < 0) {
                end = n;
            }
            const QString raw = text.mid(i, end - i);
            const QStringList lines = raw.split(QLatin1Char('\n'));
            for (QString line : lines) {
                line = line.trimmed();
                if (line.startsWith(QLatin1Char('*'))) {
                    line = line.mid(1);
                }
                out += line.trimmed() + QLatin1Char('\n');
            }
            i = end < n ? end + 2 : n;
            continue;
        }
        if (c == QLatin1Char('R') && next == QLatin1Char('"')) {
            qsizetype paren = text.indexOf(QLatin1Char('('), i + 2);
            if (paren > 0 && paren - i < 20) {
                const QString delim = text.mid(i + 2, paren - i - 2);
                const QString close = QLatin1Char(')') + delim + QLatin1Char('"');
                const qsizetype end = text.indexOf(close, paren + 1);
                i = end < 0 ? n : end + close.size();
                continue;
            }
        }
        if (c == QLatin1Char('"') || c == QLatin1Char('\'')) {
            const QChar quote = c;
            ++i;
            while (i < n) {
                if (text.at(i) == QLatin1Char('\\')) {
                    i += 2;
                    continue;
                }
                if (text.at(i) == quote) {
                    ++i;
                    break;
                }
                ++i;
            }
            continue;
        }
        ++i;
    }
    return out;
}

QString hashComments(const QString &text)
{
    QString out;
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        bool single = false;
        bool dbl = false;
        bool escaped = false;
        for (qsizetype i = 0; i < line.size(); ++i) {
            const QChar c = line.at(i);
            if (escaped) {
                escaped = false;
                continue;
            }
            if (c == QLatin1Char('\\') && (single || dbl)) {
                escaped = true;
                continue;
            }
            if (c == QLatin1Char('\'') && !dbl) {
                single = !single;
                continue;
            }
            if (c == QLatin1Char('"') && !single) {
                dbl = !dbl;
                continue;
            }
            if (c == QLatin1Char('#') && !single && !dbl) {
                out += line.mid(i) + QLatin1Char('\n');
                break;
            }
        }
    }
    return out;
}

QString extractComments(const QString &fileName, const QString &text)
{
    const QFileInfo info(fileName);
    const QString suffix = info.suffix().toLower();
    if (info.fileName() == QLatin1String("CMakeLists.txt") || isHashLike(suffix)) {
        return hashComments(text);
    }
    if (isCppLike(suffix)) {
        return cLikeComments(text);
    }
    return QString();
}

QString normalizeTerm(const QString &text)
{
    return text.simplified();
}

QSet<QString> markdownTerms(const QString &markdownPath)
{
    QSet<QString> terms;
    QFile file(markdownPath);
    if (!file.open(QIODevice::ReadOnly)) {
        return terms;
    }
    const QString text = QString::fromUtf8(file.readAll());
    QRegularExpression heading(QStringLiteral(R"(^#{1,6}\s+(.+?)\s*$)"),
                               QRegularExpression::MultilineOption);
    auto hit = heading.globalMatch(text);
    while (hit.hasNext()) {
        QString term = hit.next().captured(1).trimmed();
        term.remove(QRegularExpression(QStringLiteral(R"(\s+#+$)")));
        terms.insert(normalizeTerm(term));
    }
    QRegularExpression bold(QStringLiteral(R"(\*\*([^*\n]+)\*\*)"));
    hit = bold.globalMatch(text);
    while (hit.hasNext()) {
        QString term = normalizeTerm(hit.next().captured(1));
        while (term.endsWith(QLatin1Char(':'))) {
            term.chop(1);
            term = term.trimmed();
        }
        if (!term.isEmpty()) {
            terms.insert(term);
        }
    }
    return terms;
}

QStringList checkCommentText(const QString &comments, const QString &root, const QString &label)
{
    QStringList errors;

    static const QRegularExpression docPath(QStringLiteral(R"(docs/[A-Za-z0-9_./-]+\.md)"));
    static const QRegularExpression sectionCite(
        QStringLiteral(R"(docs/([A-Za-z0-9_./-]+\.md)\s*,\s*["\x{201C}]([^"\x{201D}]+)["\x{201D}])"));
    static const QRegularExpression forbidden(
        QStringLiteral(R"((?:cockatrice-plans/|plan-[A-Za-z0-9_-]+\.md))"));

    auto docHits = docPath.globalMatch(comments);
    while (docHits.hasNext()) {
        const QString path = docHits.next().captured(0);
        if (!QFileInfo::exists(QDir(root).absoluteFilePath(path))) {
            errors << label + QStringLiteral(": cited doc does not exist: ") + path;
        }
    }

    auto sectionHits = sectionCite.globalMatch(comments);
    while (sectionHits.hasNext()) {
        const auto match = sectionHits.next();
        const QString path = QStringLiteral("docs/") + match.captured(1);
        const QString section = normalizeTerm(match.captured(2));
        const QString full = QDir(root).absoluteFilePath(path);
        if (!QFileInfo::exists(full)) {
            errors << label + QStringLiteral(": cited doc does not exist for section \"") + section +
                          QStringLiteral("\": ") + path;
            continue;
        }
        if (!markdownTerms(full).contains(section)) {
            errors << label + QStringLiteral(": cited section is not a heading or bold term: ") + path +
                          QStringLiteral(", \"") + section + QLatin1Char('"');
        }
    }

    auto forbiddenHits = forbidden.globalMatch(comments);
    while (forbiddenHits.hasNext()) {
        errors << label + QStringLiteral(": cites a plan doc outside this repo: ") +
                      forbiddenHits.next().captured(0);
    }
    return errors;
}

bool isSkippedDir(const QString &relPath, const QString &name)
{
    if (name == QLatin1String("build") || name.startsWith(QLatin1String("build-")) ||
        name.startsWith(QLatin1String("build_"))) {
        return true;
    }
    static const QSet<QString> names = {QStringLiteral(".git"),
                                        QStringLiteral(".cache"),
                                        QStringLiteral("vcpkg"),
                                        QStringLiteral("external"),
                                        QStringLiteral("docs"),
                                        QStringLiteral("node_modules"),
                                        QStringLiteral("vendor"),
                                        QStringLiteral("resources"),
                                        QStringLiteral("themes")};
    if (names.contains(name)) {
        return true;
    }
    return relPath.startsWith(QLatin1String("cockatrice/resources")) ||
           relPath.startsWith(QLatin1String("cockatrice/themes"));
}

void scanTree(const QDir &dir, const QString &root, int depth, QStringList &errors)
{
    const QFileInfoList entries =
        dir.entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot | QDir::NoSymLinks, QDir::Name);
    for (const QFileInfo &entry : entries) {
        const QString rel = QDir(root).relativeFilePath(entry.absoluteFilePath());
        if (entry.isDir()) {
            if (isSkippedDir(rel, entry.fileName()) || depth > 16) {
                continue;
            }
            scanTree(QDir(entry.absoluteFilePath()), root, depth + 1, errors);
            continue;
        }
        const QString suffix = entry.suffix().toLower();
        if (entry.fileName() != QLatin1String("CMakeLists.txt") && !isCppLike(suffix) && !isHashLike(suffix)) {
            continue;
        }
        QFile file(entry.absoluteFilePath());
        if (!file.open(QIODevice::ReadOnly)) {
            continue;
        }
        const QString text = QString::fromUtf8(file.readAll());
        const QString comments = extractComments(entry.fileName(), text);
        errors += checkCommentText(comments, root, rel);
    }
}

bool writeText(const QString &path, const QString &text)
{
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    return file.write(text.toUtf8()) >= 0;
}

} // namespace

TEST(DocCitations, RepoCodeCommentsCiteExistingDocsAndSections)
{
    const QString root = sourceRoot();
    ASSERT_TRUE(QDir(root).exists()) << root.toStdString();
    QStringList errors;
    scanTree(QDir(root), root, 0, errors);
    EXPECT_TRUE(errors.isEmpty()) << errors.join(QLatin1Char('\n')).toStdString();
}

TEST(DocCitations, CheckerAcceptsHeadingAndBoldTerm)
{
    QTemporaryDir tmp;
    ASSERT_TRUE(tmp.isValid());
    ASSERT_TRUE(writeText(tmp.path() + QStringLiteral("/docs/sample.md"),
                          QStringLiteral("# Sample\n\n## Valid Heading\n\n- **Bold Term:** text.\n")));
    const QString comments = QStringLiteral(
        "// docs/sample.md, \"Valid Heading\"\n// docs/sample.md, \"Bold Term\"\n");
    EXPECT_TRUE(checkCommentText(comments, tmp.path(), QStringLiteral("sample.cpp")).isEmpty());
}

TEST(DocCitations, CheckerRejectsMissingFile)
{
    QTemporaryDir tmp;
    ASSERT_TRUE(tmp.isValid());
    const QStringList errors = checkCommentText(
        QStringLiteral("// docs/missing.md, \"Any Section\"\n"), tmp.path(), QStringLiteral("sample.cpp"));
    ASSERT_FALSE(errors.isEmpty());
    EXPECT_TRUE(errors.join(QLatin1Char('\n')).contains(QStringLiteral("does not exist")));
}

TEST(DocCitations, CheckerRejectsMissingSection)
{
    QTemporaryDir tmp;
    ASSERT_TRUE(tmp.isValid());
    ASSERT_TRUE(writeText(tmp.path() + QStringLiteral("/docs/sample.md"),
                          QStringLiteral("## Real Heading\n\nSome text.\n")));
    const QStringList errors = checkCommentText(
        QStringLiteral("// docs/sample.md, \"Made Up Section\"\n"), tmp.path(), QStringLiteral("sample.cpp"));
    ASSERT_FALSE(errors.isEmpty());
    EXPECT_TRUE(errors.join(QLatin1Char('\n')).contains(QStringLiteral("not a heading or bold term")));
}

TEST(DocCitations, CheckerRejectsPlanDocCitation)
{
    QTemporaryDir tmp;
    ASSERT_TRUE(tmp.isValid());
    const QStringList errors = checkCommentText(
        QStringLiteral("// decision from plan-mana-costs.md decision 10\n"), tmp.path(), QStringLiteral("sample.cpp"));
    ASSERT_FALSE(errors.isEmpty());
    EXPECT_TRUE(errors.join(QLatin1Char('\n')).contains(QStringLiteral("outside this repo")));
}

TEST(DocCitations, ExtractorIgnoresStringLiterals)
{
    const QString text = QStringLiteral(
        "const char *s = \"// docs/missing.md, \\\"Nope\\\" and plan-fake.md\";\n"
        "// docs/real.md\n");
    const QString comments = cLikeComments(text);
    EXPECT_FALSE(comments.contains(QStringLiteral("missing.md")));
    EXPECT_FALSE(comments.contains(QStringLiteral("plan-fake.md")));
    EXPECT_TRUE(comments.contains(QStringLiteral("docs/real.md")));
}
