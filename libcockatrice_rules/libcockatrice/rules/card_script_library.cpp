// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "card_script_library.h"

#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutexLocker>
#include <QRegularExpression>
#include <algorithm>

namespace rules
{

namespace
{

QString titleCaseTypeWord(const QString &word)
{
    const QStringList segments = word.split(QLatin1Char('-'), Qt::KeepEmptyParts);
    QStringList out;
    out.reserve(segments.size());
    for (const QString &seg : segments) {
        if (seg.isEmpty()) {
            out.append(seg);
            continue;
        }
        out.append(seg.left(1).toUpper() + seg.mid(1).toLower());
    }
    return out.join(QLatin1Char('-'));
}

QString normalizeTokenName(const QString &name)
{
    QString folded = CardScriptLibrary::foldName(name).trimmed();
    if (folded.endsWith(QLatin1String(" token"))) {
        folded.chop(6);
        folded = folded.trimmed();
    }
    return folded;
}

QString normalizeTokenColor(const QString &raw)
{
    const QString trimmed = raw.trimmed().toLower();
    if (trimmed.isEmpty() || trimmed == QLatin1String("c") || trimmed == QLatin1String("colorless")) {
        return {};
    }
    if (trimmed == QLatin1String("m") || trimmed == QLatin1String("all") || trimmed == QLatin1String("multicolor")) {
        return QStringLiteral("m");
    }

    static const QSet<QString> singleCodes = {QStringLiteral("w"), QStringLiteral("u"), QStringLiteral("b"),
                                              QStringLiteral("r"), QStringLiteral("g")};
    static const QHash<QString, QString> wordToCode = {
        {QStringLiteral("w"), QStringLiteral("w")}, {QStringLiteral("white"), QStringLiteral("w")},
        {QStringLiteral("u"), QStringLiteral("u")}, {QStringLiteral("blue"), QStringLiteral("u")},
        {QStringLiteral("b"), QStringLiteral("b")}, {QStringLiteral("black"), QStringLiteral("b")},
        {QStringLiteral("r"), QStringLiteral("r")}, {QStringLiteral("red"), QStringLiteral("r")},
        {QStringLiteral("g"), QStringLiteral("g")}, {QStringLiteral("green"), QStringLiteral("g")},
    };

    QSet<QString> colors;
    static const QRegularExpression sep(QStringLiteral("[,/\\s]+"));
    for (const QString &token : trimmed.split(sep, Qt::SkipEmptyParts)) {
        if (token == QLatin1String("m") || token == QLatin1String("all") || token == QLatin1String("multicolor")) {
            return QStringLiteral("m");
        }
        if (token == QLatin1String("c") || token == QLatin1String("colorless")) {
            continue;
        }
        if (const auto it = wordToCode.constFind(token); it != wordToCode.constEnd()) {
            colors.insert(it.value());
            continue;
        }
        // Compact Cockatrice multi-letter color codes (e.g. "rg", "wu").
        if (token.size() >= 2) {
            bool allWubrg = true;
            for (const QChar ch : token) {
                const QString single(ch);
                if (!singleCodes.contains(single)) {
                    allWubrg = false;
                    break;
                }
            }
            if (allWubrg) {
                for (const QChar ch : token) {
                    colors.insert(QString(ch));
                }
            }
        }
    }
    if (colors.size() > 1) {
        return QStringLiteral("m");
    }
    return colors.size() == 1 ? *colors.constBegin() : QString();
}

QString normalizeTokenPT(const QString &pt)
{
    return pt.simplified().remove(QLatin1Char(' ')).toLower();
}

bool sameTypeSet(const QStringList &a, const QStringList &b)
{
    if (a.isEmpty() || b.isEmpty()) {
        return false;
    }
    QSet<QString> setA;
    setA.reserve(a.size());
    for (const QString &type : a) {
        setA.insert(type.toLower());
    }
    QSet<QString> setB;
    setB.reserve(b.size());
    for (const QString &type : b) {
        setB.insert(type.toLower());
    }
    return setA == setB;
}

template <typename EntryList> bool allAgreeOnTypes(const EntryList &entries)
{
    if (entries.isEmpty() || entries[0].types.isEmpty()) {
        return false;
    }
    for (int i = 1; i < entries.size(); ++i) {
        if (!sameTypeSet(entries[i].types, entries[0].types)) {
            return false;
        }
    }
    return true;
}

} // namespace

QStringList parseTypeLine(const QString &raw)
{
    QString normalized = raw;
    normalized.replace(QChar(0x2014), QLatin1Char(' '));
    normalized.replace(QChar(0x2013), QLatin1Char(' '));

    QStringList out;
    QSet<QString> seen;
    static const QRegularExpression ws(QStringLiteral("\\s+"));
    for (const QString &word : normalized.split(ws, Qt::SkipEmptyParts)) {
        if (word == QLatin1String("-") || word == QLatin1String("--") ||
            word.compare(QLatin1String("token"), Qt::CaseInsensitive) == 0) {
            continue;
        }
        const QString cased = titleCaseTypeWord(word);
        const QString key = cased.toLower();
        if (!cased.isEmpty() && !seen.contains(key)) {
            seen.insert(key);
            out.append(cased);
        }
    }
    return out;
}

static QString readFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return QString::fromUtf8(file.readAll());
}

int CardScriptLibrary::index(const QString &folder)
{
    int count = 0;
    QDirIterator it(folder, {QStringLiteral("*.txt")}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        indexText(path, readFile(path));
        ++count;
    }
    return count;
}

void CardScriptLibrary::addScript(const QString &path, const QString &text)
{
    {
        QMutexLocker locker(&mutex);
        inlineText.insert(path, text);
    }
    indexText(path, text);
}

QString CardScriptLibrary::foldName(const QString &name)
{
    // Accents, typographic quotes, case and the spacing around " // " differ between deck sources; none of them tell
    // two cards apart.
    const QString decomposed = name.normalized(QString::NormalizationForm_KD);
    QString folded;
    folded.reserve(decomposed.size());
    for (const QChar c : decomposed) {
        if (c.category() == QChar::Mark_NonSpacing) {
            continue;
        }
        if (c == QChar(0x2018) || c == QChar(0x2019) || c == QChar(0x02BC)) {
            folded.append(QLatin1Char('\''));
        } else if (c == QChar(0x201C) || c == QChar(0x201D)) {
            folded.append(QLatin1Char('"'));
        } else if (c == QChar(0x00C6) || c == QChar(0x00E6)) {
            folded.append(QStringLiteral("ae")); // older printings spell "Aether" with the ligature
        } else if (c == QChar(0x2013) || c == QChar(0x2014)) {
            folded.append(QLatin1Char('-'));
        } else {
            folded.append(c.toLower());
        }
    }
    static const QRegularExpression joiner(QStringLiteral("\\s*//+\\s*"));
    folded.replace(joiner, QStringLiteral(" // "));
    return folded.simplified();
}

void CardScriptLibrary::indexText(const QString &path, const QString &text)
{
    // Only the names are needed here; the full parse waits for the first find().
    QStringList names;
    QStringList faceNames; ///< One per face; a face that copies another card's face is named by CopyFaceFrom$.
    bool faceNamed = false;
    QStringList subtypes;
    QStringList landSubtypes;
    QStringList nonLandSubtypes;
    QString mode;
    QList<QPair<QString, QString>> flavorNames; ///< (face name, alternate name) of each FlavorName variant
    QList<FaceStub> stubs;                      ///< Q3c: the type line and mana cost of each face
    for (const QString &raw : text.split(QLatin1Char('\n'))) {
        const QString line = raw.trimmed();
        if (line == QLatin1String("ALTERNATE") || line.startsWith(QLatin1String("SPECIALIZE:"))) {
            faceNamed = false;
        } else if (line.startsWith(QLatin1String("Name:"))) {
            names.append(line.mid(5).trimmed());
            faceNames.append(names.last());
            faceNamed = true;
            stubs.append(FaceStub{names.last(), {}, {}}); // named: a bare brace list is ambiguous on GCC 16
        } else if (line.startsWith(QLatin1String("Variant:"))) {
            // `Variant:UniversesWithin:FlavorName:Brako, Heartless Hunter`: another printed name of this face.
            static const QLatin1String flavor(":FlavorName:");
            const int at = int(line.indexOf(flavor));
            if (at >= 0 && !names.isEmpty()) {
                flavorNames.append({names.last(), line.mid(at + flavor.size()).trimmed()});
            }
        } else if (line.startsWith(QLatin1String("CopyFaceFrom:"))) {
            if (!faceNamed) {
                faceNames.append(line.mid(13).trimmed());
                faceNamed = true;
            }
        } else if (line.startsWith(QLatin1String("AlternateMode:"))) {
            mode = line.mid(14).trimmed();
        } else if (line.startsWith(QLatin1String("ManaCost:")) && !stubs.isEmpty()) {
            stubs.last().manaCost = line.mid(9).trimmed();
        } else if (line.startsWith(QLatin1String("Types:"))) {
            if (!stubs.isEmpty()) {
                stubs.last().types = line.mid(6).trimmed();
            }
            static const QSet<QString> notSubtypes = {
                "Artifact",   "Battle",       "Creature", "Enchantment", "Instant",   "Kindred",
                "Land",       "Planeswalker", "Sorcery",  "Tribal",      "Legendary", "Basic",
                "Snow",       "World",        "Ongoing",  "Host",        "Dungeon",   "Plane",
                "Phenomenon", "Scheme",       "Vanguard", "Conspiracy",  "Attraction"};
            const QStringList words = line.mid(6).split(QLatin1Char(' '), Qt::SkipEmptyParts);
            if (words.contains(QLatin1String("Creature")) || words.contains(QLatin1String("Kindred")) ||
                words.contains(QLatin1String("Tribal"))) {
                for (const QString &word : words) {
                    if (!notSubtypes.contains(word)) {
                        subtypes.append(word);
                    }
                }
            }
            if (words.contains(QLatin1String("Land"))) {
                for (const QString &word : words) {
                    if (!notSubtypes.contains(word)) {
                        landSubtypes.append(word);
                    }
                }
            } else {
                for (const QString &word : words) {
                    if (!notSubtypes.contains(word)) {
                        nonLandSubtypes.append(word);
                    }
                }
            }
        }
    }

    QMutexLocker locker(&mutex);
    allPaths.append(path);
    if (mode != QLatin1String("Split") && !stubs.isEmpty() && !stubs.first().types.isEmpty()) {
        frontFaces.append(stubs.first());
    }
    for (const QString &subtype : subtypes) {
        creatureTypeSet.insert(subtype);
    }
    for (const QString &subtype : landSubtypes) {
        landTypeSet.insert(subtype);
    }
    for (const QString &subtype : nonLandSubtypes) {
        nonLandSubtypeSet.insert(subtype);
    }
    auto add = [this](const QString &name, const Entry &entry, bool replace) {
        if (replace || !byName.contains(name.toLower())) {
            byName.insert(name.toLower(), entry);
        }
        const QString folded = foldName(name);
        if (replace || !byFoldedName.contains(folded)) {
            byFoldedName.insert(folded, entry);
        }
    };
    for (const QString &name : names) {
        add(name, {path, name}, true);
    }
    if (mode == QLatin1String("Split") && names.size() == 2) {
        add(names[0] + QStringLiteral(" // ") + names[1], {path, {}}, true);
    } else if (faceNames.size() == 2 && twoFacedModes().contains(mode)) {
        // Deck files name adventures, omens, prepare cards and some double-faced cards "Front // Back". Outside the
        // stack such a card has only its front face's characteristics, so the joined name is the front face. Never
        // replaces a card's own name.
        add(faceNames[0] + QStringLiteral(" // ") + faceNames[1], {path, faceNames[0]}, false);
    }
    for (const auto &[faceName, flavorName] : flavorNames) {
        addAlternateName(flavorName, {path, faceName});
    }
    // The script names each face by itself; a two-faced printing is listed as "Front // Back", like the card's own
    // name.
    const bool split = mode == QLatin1String("Split");
    if (names.size() == 2 && (split || twoFacedModes().contains(mode))) {
        QStringList fronts;
        QStringList backs;
        for (const auto &[faceName, flavorName] : flavorNames) {
            (faceName == names[0] ? fronts : backs).append(flavorName);
        }
        if (fronts.size() == backs.size()) {
            const Entry joined = split ? Entry{path, {}} : Entry{path, names[0]};
            for (int i = 0; i < fronts.size(); ++i) {
                addAlternateName(fronts[i] + QStringLiteral(" // ") + backs[i], joined);
            }
        }
    }
}

void CardScriptLibrary::addAlternateName(const QString &alternate, const Entry &entry)
{
    const QString folded = foldName(alternate);
    if (folded.isEmpty()) {
        return;
    }
    const auto it = byAlternateName.find(folded);
    if (it == byAlternateName.end()) {
        byAlternateName.insert(folded, entry);
    } else if (it->path != entry.path || it->faceName != entry.faceName) {
        // A rebalanced Alchemy version ("A-Winota, Joiner of Forces") is listed with the card's own title: the normal
        // card has it.
        const QString rebalanced = QStringLiteral("A-");
        if (entry.faceName == rebalanced + it->faceName) {
            return;
        }
        // Any other two cards: better unknown than the wrong card.
        *it = it->faceName == rebalanced + entry.faceName ? entry : Entry();
    }
}

int CardScriptLibrary::indexEditions(const QString &folder)
{
    QDirIterator it(folder, {QStringLiteral("*.txt")}, QDir::Files, QDirIterator::Subdirectories);
    int count = 0;
    while (it.hasNext()) {
        addEdition(readFile(it.next()));
        ++count;
    }
    return count;
}

void CardScriptLibrary::addEdition(const QString &text)
{
    // `<collector number> <rarity> <card name> @<artist> ${<json>}`; the number, rarity and artist may be missing.
    static const QRegularExpression cardLine(QStringLiteral("^(?:\\S*\\d\\S*\\s+)?(?:[A-Z]\\s+)?(.+?)(?:\\s+@.*)?$"));
    static const QString joiner = QStringLiteral(" // ");
    for (const QString &raw : text.split(QLatin1Char('\n'))) {
        if (!raw.contains(QLatin1String("flavorName"))) {
            continue;
        }
        const int extra = int(raw.indexOf(QLatin1String("${")));
        if (extra < 0) {
            continue;
        }
        const QString flavorName = QJsonDocument::fromJson(raw.mid(extra + 1).trimmed().toUtf8())
                                       .object()
                                       .value(QStringLiteral("flavorName"))
                                       .toString()
                                       .trimmed();
        const auto match = cardLine.match(raw.left(extra).trimmed());
        if (flavorName.isEmpty() || !match.hasMatch()) {
            continue;
        }
        const QString name = match.captured(1).trimmed();
        Entry entry;
        {
            QMutexLocker locker(&mutex);
            const auto known = byFoldedName.constFind(foldName(name));
            if (known == byFoldedName.constEnd()) {
                continue; // a token, or a card without a script
            }
            entry = known.value();
        }
        // "Dracula the Voyager // Casket of Native Earth": the joined name, and each face's own.
        const QStringList halves = flavorName.split(joiner);
        QStringList faceNames;
        if (halves.size() == 2) {
            for (const CardFace &face : load(entry.path)->faces) {
                faceNames.append(face.name);
            }
        }
        QMutexLocker locker(&mutex);
        addAlternateName(flavorName, entry);
        if (faceNames.size() == 2) {
            addAlternateName(halves[0].trimmed(), {entry.path, faceNames[0]});
            addAlternateName(halves[1].trimmed(), {entry.path, faceNames[1]});
        }
    }
}

QString CardScriptLibrary::realName(const QString &name) const
{
    Entry entry;
    {
        QMutexLocker locker(&mutex);
        if (byAlternateName.isEmpty() || byName.contains(name.toLower())) {
            return name;
        }
        const QString folded = foldName(name);
        if (byFoldedName.contains(folded)) {
            return name;
        }
        entry = byAlternateName.value(folded);
    }
    if (entry.path.isEmpty()) {
        return name;
    }
    if (!entry.faceName.isEmpty()) {
        return entry.faceName;
    }
    // A split card's joined alternate name: its own joined name.
    QStringList faceNames;
    for (const CardFace &face : load(entry.path)->faces) {
        faceNames.append(face.name);
    }
    return faceNames.join(QStringLiteral(" // "));
}

QStringList CardScriptLibrary::namesWhere(const std::function<bool(const FaceStub &)> &keep) const
{
    QStringList names;
    {
        QMutexLocker locker(&mutex);
        for (const FaceStub &stub : frontFaces) {
            if (keep(stub)) {
                names.append(stub.name);
            }
        }
    }
    names.sort();
    names.removeDuplicates();
    return names;
}

const QSet<QString> &CardScriptLibrary::twoFacedModes()
{
    static const QSet<QString> modes = {QStringLiteral("Adventure"),   QStringLiteral("Omen"),
                                        QStringLiteral("Prepare"),     QStringLiteral("Modal"),
                                        QStringLiteral("DoubleFaced"), QStringLiteral("Flip")};
    return modes;
}

int CardScriptLibrary::indexTokens(const QString &folder)
{
    int count = 0;
    QDirIterator it(folder, {QStringLiteral("*.txt")}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        const QString key = QFileInfo(path).completeBaseName().toLower();
        const QString text = readFile(path);
        {
            QMutexLocker locker(&mutex);
            tokenPaths.insert(key, path);
        }
        indexTokenText(key, text);
        ++count;
    }
    return count;
}

void CardScriptLibrary::addTokenScript(const QString &key, const QString &text)
{
    const QString lowerKey = key.toLower();
    const QString path = QStringLiteral("token:") + lowerKey;
    {
        QMutexLocker locker(&mutex);
        inlineText.insert(path, text);
        tokenPaths.insert(lowerKey, path);
    }
    indexTokenText(lowerKey, text);
}

void CardScriptLibrary::indexTokenText(const QString &key, const QString &text)
{
    QString name;
    QString color;
    QString pt;
    QString typesLine;
    for (const QString &raw : text.split(QLatin1Char('\n'))) {
        const QString line = raw.trimmed();
        if (line == QLatin1String("ALTERNATE") || line.startsWith(QLatin1String("SPECIALIZE:"))) {
            break;
        }
        if (line.startsWith(QLatin1String("Name:"))) {
            name = line.mid(5).trimmed();
        } else if (line.startsWith(QLatin1String("Colors:"))) {
            color = line.mid(7).trimmed();
        } else if (line.startsWith(QLatin1String("PT:"))) {
            pt = line.mid(3).trimmed();
        } else if (line.startsWith(QLatin1String("Types:"))) {
            typesLine = line.mid(6).trimmed();
        }
    }
    const QString normName = normalizeTokenName(name);
    if (normName.isEmpty()) {
        return;
    }
    TokenIndexEntry entry{
        key.toLower(),
        normalizeTokenColor(color),
        normalizeTokenPT(pt),
        typesLine.split(QLatin1Char(' '), Qt::SkipEmptyParts),
    };

    QMutexLocker locker(&mutex);
    QList<TokenIndexEntry> &bucket = tokensByFoldedName[normName];
    bucket.erase(std::remove_if(bucket.begin(), bucket.end(),
                                [&entry](const TokenIndexEntry &existing) { return existing.key == entry.key; }),
                 bucket.end());
    bucket.append(std::move(entry));
}

CardScriptLibrary::ManualTokenMatch CardScriptLibrary::matchManualToken(const QString &name,
                                                                        const QString &color,
                                                                        const QString &pt,
                                                                        const QStringList &explicitTypes) const
{
    const QString normName = normalizeTokenName(name);
    if (normName.isEmpty()) {
        return {};
    }

    QList<TokenIndexEntry> candidates;
    {
        QMutexLocker locker(&mutex);
        candidates = tokensByFoldedName.value(normName);
    }
    if (candidates.isEmpty()) {
        return {};
    }

    const QString normColor = normalizeTokenColor(color);
    const QString normPT = normalizeTokenPT(pt);

    QList<TokenIndexEntry> exact;
    for (const TokenIndexEntry &candidate : candidates) {
        if (candidate.colorBucket == normColor && candidate.pt == normPT) {
            exact.append(candidate);
        }
    }

    if (!explicitTypes.isEmpty()) {
        QList<TokenIndexEntry> typedExact;
        for (const TokenIndexEntry &candidate : exact) {
            if (sameTypeSet(candidate.types, explicitTypes)) {
                typedExact.append(candidate);
            }
        }
        if (typedExact.size() == 1) {
            return {typedExact[0].key, typedExact[0].types};
        }
        return {};
    }

    if (exact.size() == 1) {
        return {exact[0].key, exact[0].types};
    }
    if (exact.size() > 1 && allAgreeOnTypes(exact)) {
        return {{}, exact[0].types};
    }
    if (exact.isEmpty()) {
        QList<TokenIndexEntry> ptOnly;
        for (const TokenIndexEntry &candidate : candidates) {
            if (candidate.pt == normPT) {
                ptOnly.append(candidate);
            }
        }
        if (allAgreeOnTypes(ptOnly)) {
            return {{}, ptOnly[0].types};
        }
    }
    return {};
}

std::shared_ptr<const CardScript> CardScriptLibrary::findToken(const QString &key) const
{
    QString path;
    {
        QMutexLocker locker(&mutex);
        path = tokenPaths.value(key.toLower());
    }
    if (path.isEmpty()) {
        return nullptr;
    }
    auto script = load(path);
    return script && !script->faces.isEmpty() ? script : nullptr;
}

int CardScriptLibrary::tokenCount() const
{
    QMutexLocker locker(&mutex);
    return static_cast<int>(tokenPaths.size());
}

std::shared_ptr<const CardScript> CardScriptLibrary::load(const QString &path) const
{
    {
        QMutexLocker locker(&mutex);
        if (const auto cached = cache.value(path)) {
            return cached;
        }
    }
    QString text;
    {
        QMutexLocker locker(&mutex);
        text = inlineText.value(path);
    }
    if (text.isNull()) {
        text = readFile(path);
    }
    auto script = std::make_shared<const CardScript>(CardScript::parse(text));

    QMutexLocker locker(&mutex);
    // Another thread may have parsed it meanwhile; keep whichever landed first.
    if (const auto cached = cache.value(path)) {
        return cached;
    }
    cache.insert(path, script);
    return script;
}

CardScriptLibrary::Lookup CardScriptLibrary::find(const QString &cardName) const
{
    Entry entry;
    {
        QMutexLocker locker(&mutex);
        auto it = byName.constFind(cardName.toLower());
        if (it == byName.constEnd()) {
            const QString folded = foldName(cardName);
            it = byFoldedName.constFind(folded);
            if (it == byFoldedName.constEnd()) {
                it = byAlternateName.constFind(folded);
                if (it == byAlternateName.constEnd() || it->path.isEmpty()) {
                    return {};
                }
            }
        }
        entry = it.value();
    }
    Lookup result;
    result.script = load(entry.path);
    result.face = entry.faceName.isEmpty() ? -1 : result.script->faceIndex(entry.faceName);
    return result;
}

int CardScriptLibrary::size() const
{
    QMutexLocker locker(&mutex);
    return static_cast<int>(allPaths.size());
}

QStringList CardScriptLibrary::paths() const
{
    QMutexLocker locker(&mutex);
    return allPaths;
}

} // namespace rules

namespace rules
{

QStringList CardScriptLibrary::creatureTypes() const
{
    QMutexLocker locker(&mutex);
    QStringList types(creatureTypeSet.begin(), creatureTypeSet.end());
    types.sort();
    return types;
}

QStringList CardScriptLibrary::landTypes() const
{
    QMutexLocker locker(&mutex);
    QStringList types;
    // A word on a Land line can also be another card's subtype (Dryad Arbor is a Creature Land Dryad): only the
    // words that never appear off a land type line are land types.
    for (const QString &type : landTypeSet) {
        if (!nonLandSubtypeSet.contains(type)) {
            types.append(type);
        }
    }
    types.sort();
    return types;
}

QStringList CardScriptLibrary::tokenKeysWithType(const QString &type) const
{
    QMutexLocker locker(&mutex);
    QStringList keys;
    for (const QList<TokenIndexEntry> &entries : tokensByFoldedName) {
        for (const TokenIndexEntry &entry : entries) {
            if (entry.types.contains(type) && !keys.contains(entry.key)) {
                keys.append(entry.key);
            }
        }
    }
    return keys;
}

} // namespace rules
