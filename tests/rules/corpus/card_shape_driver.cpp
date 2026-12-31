// Card shape census: which kinds of ability line exist in the Forge cardsfolder, how many cards share each, which of
// them the rules engine automates, and which a test already names. Then a greedy set-cover choice of cards to probe.
//
// Needs FORGE_CARDSFOLDER (skips otherwise). Output (to the test's temp dir when the env var is unset; paths printed):
//   CARD_SHAPES_TSV  one row per line-shape: key, automated, manual, cards, deck_weight, samples, covered, changed
//   CARD_PICKS_TSV   picks (CARD_PICKS_MAX, default 200, 0 = all): rank, card, file, newly covered line-shapes
// Optional: CARD_SHAPES_BASE=<git rev> sets `changed` for shapes whose ApiName appears in the file name of a file in
// `git diff --name-only <rev>` (underscores ignored, API of 4+ letters; a rough hint, not a proof).
//
//   FORGE_CARDSFOLDER=<cardsfolder> CARD_SHAPES_TSV=shapes.tsv CARD_PICKS_TSV=picks.tsv card_shape_driver
//
// Text/AI-only parameters (*Description, *Desc, AI*, IsCurse, *Prompt, *Title) are dropped from the key.
// Line-shape key = `<kind>:<api>[<sorted param names>]`, one per ability line. Kind is SP/AB/DB (A: lines and the DB$
// sub-abilities in SVars), T (Mode), S (Mode), R (Event), K (keyword name + number of `:` fields). Parameter values are
// dropped except this short allowlist of the ones that change the engine path (written `Name=value`):
//   ValidTgts, ValidCard   a coarse class: the sorted base type words plus the controller classes named (/You, /Opp,
//                /You+Opp): "Creature.YouCtrl,Player" -> Creature,Player/You. Object types collapse to Creature, Player,
//                Permanent (lands, artifacts, ...), Card (instants, ...), Spell, Any; the rest become Other. Numbers and X are dropped.
//   Defined, ChangeType    the same without the controller class.
//   (Origin, Destination zones are not part of the key: they multiplied shapes without changing the engine path.)
//   SubAbility, Execute   the API of the SVar named (Draw, ChangeZone, ...; ? when missing), not its name.
//   Cost         the sorted cost classes, amounts and colours dropped: mana (one flag; {0} is none), T, Sac, PayLife,
//                SubCounter, ... (the token before `<`).
//
// Parameter names that occur in under 6% of the lines of an API (counted over the whole folder) are dropped from the
// key, except the ones above and Cost: a rare name makes a line unique without changing the engine path.
//
// Verdict per card: automated when checkSupport finds no reason on any face; otherwise manual with the first reasons.
// Covered: some card with the line-shape has a face name in a file under tests/ (case-insensitive, whole words).
// Deck weight: the number of docs/priority-decks/*.txt decks running a card, summed over the cards of a line-shape
// (0 when the directory is missing). Picks: weight = deck weight, or card count when no decks are present; ties and
// zero-weight shapes break by card count.
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QMap>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
// Parameter names that occur in under kMinShare of the lines of an API (or in under kMinCount lines) only add noise: a
// rare name makes a line unique without changing the engine path. A first pass over every script fills these counts
// (g_counting); the second pass drops the rare names. With no counts (the unit test) every name is kept.
double kMinShare = 0.3;
constexpr int kMinCount = 300;
constexpr int kCommonApi = 6000; ///< an SVar API seen on fewer lines is reported as "Rare"
bool g_counting = false;
QHash<QString, int> g_lineCount, g_nameCount;

QString costKinds(const QString &cost)
{
    QStringList kinds;
    int depth = 0, manaRank = 0;
    QString tok;
    auto flush = [&] {
        if (tok.isEmpty()) {
            return;
        }
        const int lt = tok.indexOf('<');
        QString k = lt >= 0 ? tok.left(lt) : tok;
        static const QRegularExpression mana(R"(^(\d+|[WUBRGCXSP]|[WUBRG]/[WUBRGP])+$)");
        if (lt < 0 && mana.match(k).hasMatch()) {
            // Mana class over the whole cost, strongest first: hybrid/phyrexian, X, coloured, generic-only; {0} adds none.
            int rank = 0;
            if (k.contains('/') || k.contains('P')) {
                rank = 4;
            } else if (k.contains('X')) {
                rank = 3;
            } else if (k.contains(QRegularExpression("[WUBRGCS]"))) {
                rank = 2;
            } else if (k.toInt() != 0) {
                rank = 1;
            }
            manaRank = std::max(manaRank, rank);
            tok.clear();
            return;
        }
        static const QSet<QString> common{"T",        "Sac",        "Discard",    "PayLife", "Exile",
                                          "Q",    "tapXType", "AddCounter", "SubCounter", "Return",  "Mill"};
        if (!common.contains(k)) {
            k = k.startsWith("Exile") ? "Exile" : k.startsWith("Discard") ? "Discard" : "other";
        }
        kinds << k;
        tok.clear();
    };
    for (const QChar c : cost) {
        if (c == '<') {
            ++depth;
        } else if (c == '>') {
            --depth;
        }
        if (c.isSpace() && depth == 0) {
            flush();
        } else {
            tok += c;
        }
    }
    flush();
    if (manaRank > 0) {
        kinds << "mana"; // the class (generic / coloured / X / hybrid) did not change the engine path: one flag
    }
    kinds.removeDuplicates();
    kinds.sort();
    return kinds.join(',');
}

/// A coarse value class: each comma alternative becomes its base type word (before the first '.') plus the controller
/// class when the selector names one (You, Opp); numbers, X and the other qualifiers are dropped.
QString targetClass(const QString &valid, bool withController = true)
{
    // Only the types that pick a different engine path stay; every other type word (Artifact, Goblin, Instant, ...) is
    // "Other", and the Triggered*/Targeted*/Remembered*-style Defined words keep their stem.
    static const QSet<QString> vocab{"Creature", "Player", "Permanent", "Card", "Self", "You", "Opponent", "N"};
    static const QStringList stems{"Triggered", "Targeted",  "Remembered", "Replaced", "Parent",
                                   "Imprint",   "Enchanted", "Equipped",   "Chosen"};
    static const QRegularExpression num(R"(^[+-]?\d+$|^X$)");
    QStringList bases;
    QSet<QString> ctrls;
    for (const QString &alt : valid.split(',', Qt::SkipEmptyParts)) {
        const QString t = alt.trimmed();
        QString base = t.section('.', 0, 0);
        const QString rest = t.contains('.') ? t.section('.', 1) : QString();
        if (num.match(base).hasMatch()) {
            base = "N";
        }
        static const QSet<QString> permanents{"Land", "Artifact", "Enchantment", "Planeswalker", "Battle", "Permanent"};
        static const QSet<QString> cards{"Instant", "Sorcery", "Card"};
        if (permanents.contains(base)) {
            base = "Permanent";
        } else if (cards.contains(base)) {
            base = "Card";
        } else if (base == "Opponent") {
            base = "Player";
        }
        if (!vocab.contains(base) && base != "Spell" && base != "Any") {
            QString stem = "Other";
            for (const QString &st : stems) {
                if (base.startsWith(st)) {
                    stem = st;
                }
            }
            base = stem;
        }
        bases << base;
        if (withController) {
            if (rest.contains("YouCtrl") || rest.contains("YouOwn")) {
                ctrls << "You";
            } else if (rest.contains("OppCtrl") || rest.contains("OppOwn")) {
                ctrls << "Opp";
            }
        }
    }
    bases.removeDuplicates();
    bases.sort();
    QStringList cs(ctrls.cbegin(), ctrls.cend());
    cs.sort();
    return bases.join(',') + (cs.isEmpty() ? QString() : "/" + cs.join('+'));
}

/// API of the SVar a SubAbility/Execute-style parameter names (not the SVar's name).
QString svarApi(const QString &names, const QMap<QString, QString> &svars)
{
    QStringList apis;
    for (const QString &n : names.split(',', Qt::SkipEmptyParts)) {
        const auto it = svars.constFind(n.trimmed());
        QString api = "?";
        if (it != svars.constEnd()) {
            const ScriptAbility a = ScriptAbility::parse(it.value());
            if (a.isValid()) {
                api = g_lineCount.isEmpty() || g_lineCount.value("DB:" + a.api) >= kCommonApi ? a.api : "Rare";
            }
        }
        apis << api;
    }
    apis.removeDuplicates();
    apis.sort();
    return apis.join(',');
}

// Parameters that only carry text or AI hints: they never change the engine path, so they stay out of the key.
bool textOnlyParam(const QString &k)
{
    return k.endsWith("Description") || k.endsWith("Desc") || k.startsWith("AI") || k == "IsCurse" ||
           k == "TgtPrompt" || k.endsWith("Prompt") || k.endsWith("Title") || k == "SpellDescription" ||
           k == "Flavor" || k == "Image";
}

bool alwaysKept(const QString &k)
{
    return k == "Cost" || k == "Defined" || k == "ValidTgts" ||
           k == "ValidCard" || k == "ChangeType" || k == "SubAbility" || k == "Execute";
}

QString lineShape(const QString &kind, const ScriptAbility &a, const QMap<QString, QString> &svars = {})
{
    const QString head = kind + ":" + a.api;
    if (g_counting) {
        QSet<QString> once;
        for (const auto &[k, v] : a.params) {
            if (!textOnlyParam(k) && !once.contains(k)) {
                once.insert(k);
                ++g_nameCount[head + "|" + k];
            }
        }
        ++g_lineCount[head];
        return {};
    }
    const int lines = g_lineCount.value(head);
    QStringList names;
    QSet<QString> seen;
    for (const auto &[k, v] : a.params) {
        if (seen.contains(k)) {
            continue;
        }
        seen.insert(k);
        if (textOnlyParam(k)) {
            continue;
        }
        if (lines > 0 && !alwaysKept(k) &&
            g_nameCount.value(head + "|" + k) < std::max<double>(kMinCount, kMinShare * lines)) {
            continue;
        }
        if (k == "Origin" || k == "Destination") {
            continue;
        } else if (k == "ValidTgts" || k == "ValidCard") {
            names << k + "=" + targetClass(v);
        } else if (k == "Defined" || k == "ChangeType") {
            names << k + "=" + targetClass(v, false);
        } else if (k == "SubAbility" || k == "Execute") {
            names << k + "=" + svarApi(v, svars);
        } else if (k == "Cost") {
            names << k + "=" + costKinds(v);
        } else {
            names << k;
        }
    }
    names.sort();
    return kind + ":" + a.api + "[" + names.join(',') + "]";
}

QStringList faceShapes(const CardFace &face)
{
    QSet<QString> out;
    for (const ScriptAbility &a : face.abilities) {
        out << lineShape(a.kind, a, face.svars); // SP / AB / DB
    }
    for (const ScriptAbility &a : face.triggers) {
        out << lineShape("T", a, face.svars);
    }
    for (const ScriptAbility &a : face.statics) {
        out << lineShape("S", a, face.svars);
    }
    for (const ScriptAbility &a : face.replacements) {
        out << lineShape("R", a, face.svars);
    }
    for (const QString &k : face.keywords) {
        const QStringList parts = k.split(':');
        out << QString("K:%1[%2]").arg(parts.value(0).trimmed()).arg(parts.size() - 1);
    }
    for (auto it = face.svars.cbegin(); it != face.svars.cend(); ++it) {
        const ScriptAbility a = ScriptAbility::parse(it.value());
        if (a.isValid() && a.kind == "DB") {
            out << lineShape("DB", a, face.svars);
        }
    }
    return QStringList(out.cbegin(), out.cend());
}

struct CardRec
{
    QString name, file;
    QStringList faceNames;
    bool automated = false;
    QString reason;
    QStringList shapes;
    int weight = 0; ///< decks running it
};

struct ShapeRec
{
    int automated = 0, manual = 0, weight = 0;
    QList<int> cards;
    bool covered = false, changed = false;
};

/// Everything under tests/ lowercased, with an index from word to its start offsets.
struct TestText
{
    QString text;
    QHash<QStringView, QList<int>> words;

    void load(const QString &dir)
    {
        QDirIterator it(dir, {"*.cpp", "*.h", "*.hpp", "*.txt", "*.py", "*.json", "*.md", "*.cmake"}, QDir::Files,
                        QDirIterator::Subdirectories);
        while (it.hasNext()) {
            QFile f(it.next());
            if (f.open(QIODevice::ReadOnly)) {
                text += QString::fromUtf8(f.readAll()).toLower() + '\n';
            }
        }
        const int n = text.size();
        for (int i = 0; i < n;) {
            if (!text[i].isLetterOrNumber()) {
                ++i;
                continue;
            }
            int j = i;
            while (j < n && text[j].isLetterOrNumber()) {
                ++j;
            }
            words[QStringView(text).mid(i, j - i)].append(i);
            i = j;
        }
    }

    bool contains(const QString &name) const
    {
        const QString low = name.toLower();
        const QStringView lv(low);
        // Find the name's rarest word, then verify the whole name around each of its occurrences.
        int bestOff = -1, bestLen = 0, bestCount = INT_MAX;
        for (int i = 0; i < low.size();) {
            if (!low[i].isLetterOrNumber()) {
                ++i;
                continue;
            }
            int j = i;
            while (j < low.size() && low[j].isLetterOrNumber()) {
                ++j;
            }
            const auto it = words.constFind(lv.mid(i, j - i));
            const int c = it == words.constEnd() ? 0 : it->size();
            if (c == 0) {
                return false;
            }
            if (c < bestCount) {
                bestCount = c;
                bestOff = i;
                bestLen = j - i;
            }
            i = j;
        }
        if (bestOff < 0) {
            return false;
        }
        for (const int p : words.value(lv.mid(bestOff, bestLen))) {
            const int start = p - bestOff;
            if (start < 0 || start + low.size() > text.size()) {
                continue;
            }
            if (QStringView(text).mid(start, low.size()) != lv) {
                continue;
            }
            if (start > 0 && text[start - 1].isLetterOrNumber()) {
                continue;
            }
            if (start + low.size() < text.size() && text[start + low.size()].isLetterOrNumber()) {
                continue;
            }
            return true;
        }
        return false;
    }
};

QString outPath(const char *env, const QString &fallback)
{
    const QString p = qEnvironmentVariable(env);
    return p.isEmpty() ? QDir::temp().absoluteFilePath(fallback) : p;
}

bool writeTsv(const QString &path, const QStringList &lines)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) {
        return false;
    }
    f.write(lines.join('\n').toUtf8() + "\n");
    std::cout << "wrote " << path.toStdString() << "\n";
    return true;
}
} // namespace

TEST(CardShapes, ShapeKeys)
{
    const ScriptAbility ab = ScriptAbility::parse(
        "AB$ Draw | Cost$ 2 T Sac<1/Creature.Other> | ValidTgts$ Creature.Other,Player | NumCards$ 2 | Defined$ You");
    EXPECT_EQ(lineShape("AB", ab).toStdString(),
              std::string("AB:Draw[Cost=Sac,T,mana,Defined=You,NumCards,ValidTgts=Creature,Player]"));
    QMap<QString, QString> svars{{"DBDraw", "DB$ Draw | Defined$ You | NumCards$ 1"}};
    const ScriptAbility sub = ScriptAbility::parse(
        "AB$ ChangeZone | Cost$ 1 | Origin$ Library,Graveyard | Destination$ Battlefield | ChangeType$ Land.YouCtrl | "
        "ChangeNum$ X | SubAbility$ DBDraw | ValidCard$ Creature.OppCtrl+Other");
    EXPECT_EQ(lineShape("AB", sub, svars).toStdString(),
              std::string("AB:ChangeZone[ChangeNum,ChangeType=Permanent,Cost=mana,"
                          "SubAbility=Draw,ValidCard=Creature/Opp]"));
    EXPECT_EQ(costKinds("1 W PayLife<2> SubCounter<1/P1P1>").toStdString(), "PayLife,SubCounter,mana");
}

TEST(CardShapes, Census)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
#ifdef COCKATRICE_SOURCE_DIR
    const QDir repo(QString::fromUtf8(COCKATRICE_SOURCE_DIR));
#else
    const QDir repo(QFileInfo(QString::fromUtf8(__FILE__)).dir().absoluteFilePath("../../.."));
#endif

    // Deck weights: decks per folded front-face name.
    QHash<QString, int> deckCount;
    int deckFiles = 0;
    const QString decksDir = repo.absoluteFilePath("docs/priority-decks");
    if (QDir(decksDir).exists()) {
        QDirIterator di(decksDir, {"*.txt"}, QDir::Files);
        static const QRegularExpression cardLine(R"(^(\d+)\s*x?\s+(.+)$)");
        while (di.hasNext()) {
            const QString path = di.next();
            if (QFileInfo(path).fileName().compare("README.txt", Qt::CaseInsensitive) == 0) {
                continue;
            }
            QFile f(path);
            if (!f.open(QIODevice::ReadOnly)) {
                continue;
            }
            ++deckFiles;
            QSet<QString> inDeck;
            for (const QString &raw : QString::fromUtf8(f.readAll()).split('\n')) {
                const QString line = raw.trimmed();
                if (line.startsWith('#')) {
                    continue;
                }
                const auto m = cardLine.match(line);
                if (m.hasMatch()) {
                    inDeck << CardScriptLibrary::foldName(m.captured(2).section("//", 0, 0).trimmed());
                }
            }
            for (const QString &n : inDeck) {
                ++deckCount[n];
            }
        }
    }
    const bool haveWeights = deckFiles > 0;

    // Pass 1: how often each parameter name occurs per API (see kMinShare).
    g_lineCount.clear();
    g_nameCount.clear();
    g_counting = true;
    {
        QDirIterator ci(folder, {"*.txt"}, QDir::Files, QDirIterator::Subdirectories);
        while (ci.hasNext()) {
            QFile cf(ci.next());
            if (!cf.open(QIODevice::ReadOnly)) {
                continue;
            }
            const CardScript cs = CardScript::parse(QString::fromUtf8(cf.readAll()));
            for (const CardFace &face : cs.faces) {
                faceShapes(face);
            }
        }
    }
    g_counting = false;
    if (!qEnvironmentVariable("CARD_SHAPES_MINSHARE").isEmpty()) {
        kMinShare = qEnvironmentVariable("CARD_SHAPES_MINSHARE").toDouble();
    }

    // Pass 2: read every script and ask script_support for the verdict.
    QList<CardRec> cards;
    QDirIterator it(folder, {"*.txt"}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) {
            continue;
        }
        const CardScript script = CardScript::parse(QString::fromUtf8(f.readAll()));
        if (script.faces.isEmpty()) {
            continue;
        }
        CardRec c;
        c.file = QFileInfo(path).fileName();
        c.name = script.faces[0].name;
        QSet<QString> shapes, reasons;
        for (const CardFace &face : script.faces) {
            c.faceNames << face.name;
            const FaceSupport support = checkSupport(face);
            for (const QString &r : support.vetoReasons) {
                reasons << r;
            }
            for (const AbilitySupport &a : support.abilities) {
                for (const QString &r : a.reasons) {
                    reasons << r;
                }
            }
            for (const QString &s : faceShapes(face)) {
                shapes << s;
            }
        }
        c.automated = reasons.isEmpty();
        QStringList rs(reasons.cbegin(), reasons.cend());
        rs.sort();
        c.reason = rs.mid(0, 3).join("; ");
        c.shapes = QStringList(shapes.cbegin(), shapes.cend());
        c.shapes.sort();
        c.weight = deckCount.value(CardScriptLibrary::foldName(c.name.section("//", 0, 0).trimmed()));
        cards << c;
    }
    ASSERT_FALSE(cards.isEmpty());
    std::sort(cards.begin(), cards.end(), [](const CardRec &a, const CardRec &b) { return a.name < b.name; });

    TestText tests;
    tests.load(repo.absoluteFilePath("tests"));

    // Optional: files changed since a base revision.
    QStringList changedFiles;
    if (const QString base = qEnvironmentVariable("CARD_SHAPES_BASE"); !base.isEmpty()) {
        QProcess git;
        git.setWorkingDirectory(repo.absolutePath());
        git.start("git", {"diff", "--name-only", base});
        if (git.waitForFinished(60000)) {
            for (const QString &p : QString::fromUtf8(git.readAllStandardOutput()).split('\n', Qt::SkipEmptyParts)) {
                changedFiles << QFileInfo(p).fileName().toLower().remove('_');
            }
        }
    }

    QMap<QString, ShapeRec> shapes;
    int automatedCards = 0, coveredCards = 0;
    for (int i = 0; i < cards.size(); ++i) {
        const CardRec &c = cards[i];
        bool named = false;
        for (const QString &n : c.faceNames) {
            if (!n.isEmpty() && tests.contains(n)) {
                named = true;
                break;
            }
        }
        automatedCards += c.automated;
        coveredCards += named;
        for (const QString &s : c.shapes) {
            ShapeRec &r = shapes[s];
            (c.automated ? r.automated : r.manual)++;
            r.weight += c.weight;
            r.cards << i;
            r.covered |= named;
        }
    }
    for (auto sit = shapes.begin(); sit != shapes.end(); ++sit) {
        const QString api = sit.key().section(':', 1).section('[', 0, 0).toLower();
        if (api.size() >= 4) {
            for (const QString &cf : changedFiles) {
                if (cf.contains(api)) {
                    sit->changed = true;
                    break;
                }
            }
        }
    }

    QList<QString> keys = shapes.keys();
    std::stable_sort(keys.begin(), keys.end(), [&](const QString &a, const QString &b) {
        return shapes[a].cards.size() > shapes[b].cards.size();
    });
    QStringList tsv{"line_shape\tautomated\tmanual\tcards\tdeck_weight\tsamples\tcovered\tchanged"};
    int uncoveredAutomated = 0;
    for (const QString &k : keys) {
        const ShapeRec &r = shapes[k];
        QList<int> order = r.cards;
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
            if (cards[a].automated != cards[b].automated) {
                return cards[a].automated;
            }
            return cards[a].weight > cards[b].weight;
        });
        QStringList samples;
        for (int i = 0; i < std::min<int>(3, order.size()); ++i) {
            samples << cards[order[i]].name;
        }
        if (r.automated && !r.covered) {
            ++uncoveredAutomated;
        }
        tsv << QString("%1\t%2\t%3\t%4\t%5\t%6\t%7\t%8")
                   .arg(k)
                   .arg(r.automated)
                   .arg(r.manual)
                   .arg(r.cards.size())
                   .arg(haveWeights ? r.weight : 0)
                   .arg(samples.join(" | "))
                   .arg(r.covered ? 1 : 0)
                   .arg(r.changed ? 1 : 0);
    }

    // Greedy set cover of the uncovered line-shapes of automated cards.
    auto shapeWeight = [&](const QString &s) {
        const ShapeRec &r = shapes[s];
        return (haveWeights ? double(r.weight) : double(r.cards.size())) + r.cards.size() * 1e-6;
    };
    QSet<QString> covered;
    for (const QString &k : keys) {
        if (shapes[k].covered) {
            covered << k;
        }
    }
    QList<int> candidates;
    for (int i = 0; i < cards.size(); ++i) {
        if (cards[i].automated) {
            candidates << i;
        }
    }
    QStringList picks{"rank\tcard\tfile\tnewly_covered"};
    int automatedUncoveredLeft = uncoveredAutomated;
    // CARD_PICKS_MAX caps the picks (default 200); 0 picks until every automated line-shape is covered.
    bool maxOk = false;
    const int maxPicks = qEnvironmentVariableIntValue("CARD_PICKS_MAX", &maxOk);
    const int pickLimit = !maxOk ? 200 : (maxPicks <= 0 ? 1000000 : maxPicks);
    for (int rank = 1; rank <= pickLimit && automatedUncoveredLeft > 0; ++rank) {
        int best = -1;
        double bestGain = 0;
        for (const int i : candidates) {
            double g = 0;
            for (const QString &s : cards[i].shapes) {
                if (!covered.contains(s)) {
                    g += shapeWeight(s);
                }
            }
            if (g > bestGain) {
                bestGain = g;
                best = i;
            }
        }
        if (best < 0) {
            break;
        }
        QStringList fresh;
        for (const QString &s : cards[best].shapes) {
            if (!covered.contains(s)) {
                covered << s;
                fresh << s;
                if (shapes[s].automated) {
                    --automatedUncoveredLeft;
                }
            }
        }
        picks << QString("%1\t%2\t%3\t%4").arg(rank).arg(cards[best].name, cards[best].file, fresh.join(" ; "));
    }

    std::cout << "scripts read: " << cards.size() << ", automated: " << automatedCards
              << ", named in tests: " << coveredCards << ", line-shapes: " << shapes.size()
              << ", uncovered automated line-shapes: " << uncoveredAutomated << ", decks: " << deckFiles << "\n";
    ASSERT_TRUE(writeTsv(outPath("CARD_SHAPES_TSV", "card-shapes.tsv"), tsv));
    ASSERT_TRUE(writeTsv(outPath("CARD_PICKS_TSV", "card-picks.tsv"), picks));
    EXPECT_GT(shapes.size(), 0);
}
