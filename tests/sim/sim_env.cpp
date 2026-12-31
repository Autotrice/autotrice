/** @file sim_env.cpp
 *  @brief Definitions of sim_env.h.
 *  @ingroup Tests
 */

#include "sim_env.h"

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace sim
{
#ifdef COCKATRICE_SOURCE_DIR
QString g_sourceDir = QString::fromUtf8(COCKATRICE_SOURCE_DIR) + QStringLiteral("/tests/sim"); // set by CMake
#else
QString g_sourceDir = QFileInfo(__FILE__).absolutePath();
#endif
QString g_cards;          // --cards / FORGE_CARDSFOLDER
QString g_transcripts;    // --transcripts
QString g_telemetry;      // --telemetry <file>: one JSON line appended per game
QString g_ledger;         // --ledger <file.jsonl>: issue ledger of the card probe (one entry per signature)
QString g_emitDir;        // --emit-scenario <dir>: write an xfail scenario_runner file for each new signature
QString g_scenarioRunner; // --scenario-runner <exe>: the scenario_runner that shrinking spawns (default: next to the
                          // tests/ build tree)
bool g_noShrink = false;  // --no-shrink: write the emitted scenario as recorded
QString g_shapes;         // --shapes <tsv>: CARD_SHAPES_TSV of card_shape_driver, to fill the ledger's shape keys
bool g_probeUndo = false;
QString g_policy = "normal";
QString g_invariants = "turn"; // every | turn | end
int g_probeRate = 25;          // percent of resolves / mana taps / combat damage steps that are probed

QString readFile(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}
QString g_probeFile; ///< --probe-file: script path (relative to the cards folder) for the --probe-card card
QString g_probeName; ///< the --probe-card name

QString foldName(const QString &s)
{
    QString out;
    for (const QChar c : s.normalized(QString::NormalizationForm_D)) {
        if (c.category() != QChar::Mark_NonSpacing) {
            out += c.toLower();
        }
    }
    return out.trimmed();
}

QStringList scriptNames(const QString &path)
{
    QStringList names;
    for (const QString &line : readFile(path).split('\n')) {
        if (line.startsWith("Name:")) {
            names << foldName(line.mid(5));
        }
    }
    return names;
}

QString findScriptByName(const QString &name)
{
    static QHash<QString, QString> index;
    static bool indexed = false;
    const QString want = foldName(name);
    const QString root = g_cards;
    if (!g_probeFile.isEmpty() && name == g_probeName && QFileInfo::exists(root + "/" + g_probeFile)) {
        return g_probeFile;
    }
    const QString letter = scriptFileDerived(name).left(1);
    QDir dir(root + "/" + letter);
    for (const QString &f : dir.entryList({"*.txt"}, QDir::Files)) {
        if (scriptNames(dir.filePath(f)).contains(want)) {
            return letter + "/" + f;
        }
    }
    if (!indexed) {
        indexed = true;
        QDirIterator it(root, {"*.txt"}, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString p = it.next();
            const QString rel = QDir(root).relativeFilePath(p);
            for (const QString &n : scriptNames(p)) {
                if (!index.contains(n)) {
                    index.insert(n, rel);
                }
            }
        }
    }
    return index.value(want);
}

QString scriptFile(const QString &name)
{
    const QString derived = scriptFileDerived(name);
    if (g_cards.isEmpty() ||
        (!(name == g_probeName && !g_probeFile.isEmpty()) && QFileInfo::exists(g_cards + "/" + derived))) {
        return derived;
    }
    static QHash<QString, QString> cache;
    auto it = cache.find(name);
    if (it == cache.end()) {
        const QString found = findScriptByName(name);
        it = cache.insert(name, found.isEmpty() ? derived : found);
    }
    return it.value();
}

QString scriptFileDerived(const QString &name)
{
    QString out;
    for (const QChar c : name.toLower()) {
        if (c == ' ') {
            out += '_';
        } else if (c == '-') {
            out += '_'; // Forge names "Thassa, Deep-Dwelling" thassa_deep_dwelling
        } else if (c.isLetterOrNumber() || c == '_') {
            out += c;
        }
    }
    return out.left(1) + "/" + out + ".txt";
}

QString looseName(const QString &s)
{
    QString out;
    for (const QChar c : foldName(s)) {
        if (c.isLetterOrNumber()) {
            out += c;
        }
    }
    return out;
}

int editDistance(const QString &a, const QString &b)
{
    QVector<int> prev(b.size() + 1), cur(b.size() + 1);
    for (int j = 0; j <= b.size(); ++j) {
        prev[j] = j;
    }
    for (int i = 1; i <= a.size(); ++i) {
        cur[0] = i;
        for (int j = 1; j <= b.size(); ++j) {
            cur[j] = qMin(qMin(prev[j] + 1, cur[j - 1] + 1), prev[j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1));
        }
        std::swap(prev, cur);
    }
    return prev[b.size()];
}

bool resolveCardName(QString &name, QString *error)
{
    if (g_cards.isEmpty() || (!g_probeFile.isEmpty())) {
        return true;
    }
    const QString derived = g_cards + "/" + scriptFileDerived(name);
    for (const QString &line : readFile(derived).split('\n')) {
        if (line.startsWith("Name:") && line.mid(5).trimmed() == name) {
            return true;
        }
    }
    QStringList all;
    QDirIterator it(g_cards, {"*.txt"}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        QFile f(it.next());
        if (!f.open(QIODevice::ReadOnly)) {
            continue;
        }
        for (const QByteArray &line : f.readAll().split('\n')) {
            if (line.startsWith("Name:")) {
                all << QString::fromUtf8(line.mid(5)).trimmed();
            }
        }
    }
    if (all.contains(name)) {
        return true;
    }
    const QString want = looseName(name);
    QStringList hits;
    for (const QString &n : all) {
        if (looseName(n) == want && !hits.contains(n)) {
            hits << n;
        }
    }
    if (hits.size() == 1) {
        std::cerr << "note: using \"" << hits[0].toStdString() << "\" for \"" << name.toStdString() << "\""
                  << std::endl;
        name = hits[0];
        return true;
    }
    QStringList close = hits;
    if (hits.isEmpty()) {
        QList<QPair<int, QString>> scored;
        for (const QString &n : all) {
            scored << qMakePair(editDistance(looseName(n), want), n);
        }
        std::sort(scored.begin(), scored.end());
        for (const auto &p : scored) {
            if (close.size() >= 5) {
                break;
            }
            if (!close.contains(p.second)) {
                close << p.second;
            }
        }
    }
    *error = QString(hits.isEmpty() ? "no card named \"%1\"" : "\"%1\" matches several cards").arg(name) +
             "; close names: " + close.mid(0, 5).join("; ");
    return false;
}

CardFacts parseFacts(const QString &name, const QString &script)
{
    CardFacts f;
    for (const QString &line : script.split('\n')) {
        if (line.startsWith("ManaCost:")) {
            for (const QString &sym : line.mid(9).trimmed().split(' ', Qt::SkipEmptyParts)) {
                bool ok = false;
                const int n = sym.toInt(&ok);
                if (sym == "no") {
                    continue;
                } else if (sym == "cost") {
                    continue;
                } else if (sym == "X") {
                    ++f.xCount;
                } else if (ok) {
                    f.generic += n;
                } else if (sym.size() == 1 && QString("WUBRG").contains(sym[0])) {
                    f.colored << sym[0];
                } else {
                    f.castable = false;
                }
            }
        } else if (line.startsWith("Types:")) {
            for (const char *t : {"Vanguard", "Conspiracy", "Stickers", "Scheme", "Plane", "Phenomenon", "Dungeon"}) {
                if (f.unplayable.isEmpty() && line.mid(6).trimmed().split(QChar(' ')).contains(QLatin1String(t))) {
                    f.unplayable = QLatin1String(t);
                }
            }
            f.isLand = line.contains("Land");
            f.isCreature = line.contains("Creature");
            f.isInstant = line.contains("Instant");
            if (f.isLand) {
                if (line.contains("Plains")) {
                    f.produces = "W";
                } else if (line.contains("Island")) {
                    f.produces = "U";
                } else if (line.contains("Swamp")) {
                    f.produces = "B";
                } else if (line.contains("Mountain")) {
                    f.produces = "R";
                } else if (line.contains("Forest")) {
                    f.produces = "G";
                }
            }
        } else if (line.startsWith("A:AB$ Mana") && line.contains("Cost$ T |")) {
            static const QRegularExpression produced(QStringLiteral("Produced\\$ (\\w+)"));
            const auto m = produced.match(line);
            if (m.hasMatch() && f.produces.isEmpty()) {
                f.produces = m.captured(1);
                if (f.produces == QLatin1String("Combo")) {
                    // `Combo G W`: one of the listed colours, chosen on tap. Other Combo forms (ColorIdentity,
                    // Chosen, ...) need board knowledge the sim does not keep, so the source is left untapped.
                    static const QRegularExpression combo(
                        QStringLiteral("Produced\\$ Combo ((?:[WUBRG] ?)+)(?:\\||$)"));
                    const auto c = combo.match(line);
                    f.produces = c.hasMatch() ? c.captured(1).remove(QLatin1Char(' ')) : QString();
                    if (f.produces == QLatin1String("WUBRG")) {
                        f.produces = QStringLiteral("Any");
                    }
                }
            }
        } else if (line.startsWith("A:SP$") && line.contains("ValidTgts$")) {
            f.hasTargets = true;
            f.sameCtrl = line.contains("TargetsWithSameController$ True");
            f.diffCtrl =
                line.contains("TargetsWithDifferentControllers$ True") || line.contains("TargetsForEachPlayer$ True");
            f.xTargets = line.contains("TargetMin$ X") || line.contains("TargetMax$ X");
        }
    }
    // Targets reached through SubAbility$ / Choices$ / any SVar named by a parameter of the spell (modal spells,
    // "then target creature" subs, divided effects): the spell takes arrows although its own line has none.
    if (!f.hasTargets) {
        QMap<QString, QString> svars;
        QStringList work;
        for (const QString &line : script.split('\n')) {
            if (line.startsWith("SVar:")) {
                const int colon = line.indexOf(':', 5);
                if (colon > 0) {
                    svars[line.mid(5, colon - 5)] = line.mid(colon + 1);
                }
            } else if (line.startsWith("A:SP$")) {
                work << line;
            }
        }
        QSet<QString> seen;
        while (!work.isEmpty() && !f.subTargets) {
            const QString line = work.takeLast();
            for (const QString &param : line.split('|')) {
                const int dollar = param.indexOf('$');
                if (dollar < 0) {
                    continue;
                }
                for (const QString &word :
                     param.mid(dollar + 1).split(QRegularExpression("[ ,&]"), Qt::SkipEmptyParts)) {
                    if (!svars.contains(word) || seen.contains(word) || !svars[word].startsWith("DB$")) {
                        continue;
                    }
                    seen.insert(word);
                    if (svars[word].contains("ValidTgts$")) {
                        f.subTargets = true;
                    }
                    work << svars[word];
                }
            }
        }
        f.hasTargets = f.subTargets;
    }
    (void)name;
    return f;
}

bool loadDeck(const QString &path, DeckFile &out, QString &error)
{
    out.path = path;
    out.text = readFile(path);
    if (out.text.isEmpty()) {
        error = "cannot read deck " + path;
        return false;
    }
    DeckList probe;
    if (!probe.loadFromString_Native(out.text)) {
        error = "not a native .cod deck: " + path;
        return false;
    }
    static const QRegularExpression cardRe("<card number=\"(\\d+)\" name=\"([^\"]+)\"");
    auto it = cardRe.globalMatch(out.text);
    while (it.hasNext()) {
        const auto m = it.next();
        QString name = m.captured(2);
        name.replace("&amp;", "&").replace("&apos;", "'").replace("&quot;", "\"");
        out.counts[name] += m.captured(1).toInt();
    }
    if (out.counts.isEmpty()) {
        error = "empty deck " + path;
        return false;
    }
    return true;
}
const char *kPhaseNames[] = {
    "untap",         "upkeep",     "draw",  "main1", "begin_combat", "declare_attackers", "declare_blockers",
    "combat_damage", "end_combat", "main2", "end"};

} // namespace sim
