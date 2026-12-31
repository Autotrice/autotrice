/** @file sim_runner.cpp
 *  @brief Hands-off 4-player Commander simulation. Every action goes through Server_Player::processGameCommand with the
 *  protobuf commands a client sends: setup is Command_DeckSelect + Command_ReadyStart, the bot discovers plays with
 *  Command_QueryCardSupport / Command_QueryValidTargets and pays only through Command_TapForMana + Command_PayCost.
 *  See docs/sim-runner.md for the simulator design and docs/sim-telemetry.md for telemetry and flags.
 *
 *  Usage (one game): sim_runner --decks a.cod b.cod c.cod d.cod [--cards <cardsfolder>] [--seed N] [--turns N]
 *                               [--transcripts <dir>]
 *  Usage (suite):    sim_runner [--transcripts <dir>] [--gtest_filter=...]   (Tier A always, Tier B with FORGE_CARDSFOLDER)
 *  Invariants checked: 1 hang / action budget, 2 card conservation + pointer integrity, 3 CardRulesState lifecycle
 *  hygiene, 4 reconnect snapshot parity and hidden-zone privacy.
 *  @ingroup Tests
 */

#include "../support/sanitizer_skip.h"
#include "game/game_config.h"
#include "game/rewind_vote.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_eval_cache.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "game_invariants.h"
#include "libcockatrice/server/dev/servatrice_in_memory_database_interface.h"
#include "server.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTextStream>
#include <functional>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_keep_hand.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_query_card_support.pb.h>
#include <libcockatrice/protocol/pb/command_query_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/command_ready_start.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_rewind_vote.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_counter.pb.h>
#include <libcockatrice/protocol/pb/command_shuffle.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_mana_pool.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <memory>
#include <set>
#include <vector>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

/// Befriended by Server_Game: the reconnect snapshot is private, and Invariant 4 must read the real thing.
struct SimGameAccess
{
    static Event_GameStateChanged snapshot(Server_Game *game, Server_AbstractParticipant *viewer, bool omniscient)
    {
        return game->createGameStateChangedEvent(viewer, omniscient, false);
    }
};

namespace
{

constexpr int SEATS = 4;
constexpr int PHASE_BUDGET = 60;
constexpr int TURN_BUDGET = 250;
constexpr int MAIN1 = 3;
constexpr int DECLARE_ATTACKERS = 5;
constexpr int DECLARE_BLOCKERS = 6;
constexpr int COMBAT_DAMAGE = 7;
constexpr int MAIN2 = 9;
constexpr int END_STEP = 10;

#ifdef COCKATRICE_SOURCE_DIR
QString g_sourceDir = QString::fromUtf8(COCKATRICE_SOURCE_DIR) + QStringLiteral("/tests/sim"); // set by CMake
#else
QString g_sourceDir = QFileInfo(__FILE__).absolutePath();
#endif
QString g_cards;       // --cards / FORGE_CARDSFOLDER
QString g_transcripts; // --transcripts
QString g_telemetry;   // --telemetry <file>: one JSON line appended per game
QString g_ledger;      // --ledger <file.jsonl>: issue ledger of the card probe (one entry per signature)
QString g_emitDir;     // --emit-scenario <dir>: write an xfail scenario_runner file for each new signature
QString g_scenarioRunner; // --scenario-runner <exe>: the scenario_runner that shrinking spawns (default: next to the tests/ build tree)
bool g_noShrink = false;  // --no-shrink: write the emitted scenario as recorded
QString g_shapes;      // --shapes <tsv>: CARD_SHAPES_TSV of card_shape_driver, to fill the ledger's shape keys
bool g_probeUndo = false;
QString g_policy = "normal";
QString g_invariants = "turn"; // every | turn | end
int g_probeRate = 25;          // percent of resolves / mana taps / combat damage steps that are probed

/// Deterministic generator (splitmix64) so a failing game replays bit for bit from its seed.
class SeededRng : public RNG_Abstract
{
public:
    explicit SeededRng(quint64 seed) : state(seed)
    {
    }
    unsigned int rand(int min, int max) override
    {
        ++calls;
        if (max <= min) {
            return static_cast<unsigned int>(min);
        }
        return static_cast<unsigned int>(min + static_cast<qint64>(next() % quint64(qint64(max) - min + 1)));
    }
    quint64 calls = 0; ///< rand() calls so far: a probe uses it to know whether a resolve shuffled or rolled
    quint64 next()
    {
        quint64 z = (state += 0x9E3779B97F4A7C15ULL);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }

private:
    quint64 state;
};

class QuietUserInterface : public Server_AbstractUserInterface
{
public:
    QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
    {
        setUserInfo(_userInfo);
    }
    int getLastCommandTime() const override
    {
        return 0;
    }
    bool addSaidMessageSize(int) override
    {
        return true;
    }
    void sendProtocolItem(const Response &) override
    {
    }
    void sendProtocolItem(const SessionEvent &) override
    {
    }
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

class ScriptedServer : public Server
{
public:
    rules::CardScriptLibrary library;
    ScriptedServer()
    {
        setDatabaseInterface(new Servatrice_InMemoryDatabaseInterface());
    }
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

QString readFile(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

QString g_probeFile; ///< --probe-file: script path (relative to the cards folder) for the --probe-card card
QString g_probeName; ///< the --probe-card name
QString scriptFileDerived(const QString &name);

/// A name for comparing: lower case, diacritics dropped.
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

/// Every "Name:" line of a script, folded.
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

/// Script whose Name: line matches @p name: the card's letter folder first, then the whole cardsfolder (indexed once).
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

/// Forge's script path for a card name: "Llanowar Elves" -> "l/llanowar_elves.txt". When that file does not exist
/// (double-faced, split, meld and adventure cards are named after every face; some names carry diacritics) the script
/// is found by its Name: line.
QString scriptFile(const QString &name)
{
    const QString derived = scriptFileDerived(name);
    if (g_cards.isEmpty() || (!(name == g_probeName && !g_probeFile.isEmpty()) && QFileInfo::exists(g_cards + "/" + derived))) {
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

/// A name for fuzzy matching: diacritics, case, hyphens, apostrophes, commas, spaces and other punctuation dropped.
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

/// Resolve a --probe-card name to a real card name. Exact "Name:" matches (the common case: one file read) are returned
/// untouched. Otherwise every script is scanned for a card whose name matches ignoring case, hyphens, apostrophes,
/// commas and extra spaces: one match is used (and noted on stderr), several or none is an error listing close names.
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
        std::cerr << "note: using \"" << hits[0].toStdString() << "\" for \"" << name.toStdString() << "\"" << std::endl;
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
    *error = QString(hits.isEmpty() ? "no card named \"%1\"" : "\"%1\" matches several cards")
                 .arg(name) + "; close names: " + close.mid(0, 5).join("; ");
    return false;
}

/// What the bot needs to know about a card to plan a play; read from its script text (the same text the server uses).
struct CardFacts
{
    int generic = 0;
    QList<QChar> colored; ///< W U B R G, one per symbol
    bool castable = true; ///< false for X, hybrid, Phyrexian and other costs the bot does not plan
    bool isLand = false;
    QString unplayable; ///< the card type that cannot be cast or played from a hand (Vanguard, Conspiracy, ...), else empty
    bool isCreature = false;
    bool hasTargets = false;
    bool sameCtrl = false; ///< TargetsWithSameController$ True on the spell line
    bool diffCtrl = false; ///< TargetsWithDifferentControllers$ / TargetsForEachPlayer$ True on the spell line
    bool xTargets = false;   ///< TargetMin$/TargetMax$ X: one target per point of X paid
    bool subTargets = false; ///< the targets sit in a SubAbility or a chosen mode, not on the spell's own line
    bool isInstant = false;
    int xCount = 0; ///< X symbols in the mana cost (the bot plans them only under --policy adversarial)
    QString produces; ///< "" none, "Any", or a string of colour letters the mana ability adds (one mana)
    int cmc() const
    {
        return generic + int(colored.size());
    }
};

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
                    static const QRegularExpression combo(QStringLiteral("Produced\\$ Combo ((?:[WUBRG] ?)+)(?:\\||$)"));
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
            f.diffCtrl = line.contains("TargetsWithDifferentControllers$ True") || line.contains("TargetsForEachPlayer$ True");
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
                for (const QString &word : param.mid(dollar + 1).split(QRegularExpression("[ ,&]"), Qt::SkipEmptyParts)) {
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

struct DeckFile
{
    QString path;
    QString text;
    QMap<QString, int> counts; ///< main-deck card name -> copies
    int size() const
    {
        int n = 0;
        for (int c : counts) {
            n += c;
        }
        return n;
    }
};

/// The .cod loader: native Cockatrice XML. Returns an empty-text DeckFile with a message on failure.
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

struct Options
{
    QStringList decks;
    QString cards;
    quint64 seed = 1;
    int turns = 8;
    QString policy = "normal";
    QString transcripts;
    bool probeUndo = false;
    int probeRate = 25;
    QString invariants = "turn";
    QString telemetry;
    QString probeCard; ///< --probe-card: play one card alone (see runProbe)
    int probeLore = 0; ///< --probe-lore N: set the cast permanent's lore counters to N once it is in play
    bool noAttack = false; ///< --no-attack: a --probe-card of a card with an attack trigger does not attack with it
};

struct Result
{
    QString error; ///< empty: the game completed
    QString invariant;
    QString bundleDir;
    int turnsPlayed = 0;
    int spellsCast = 0;
    int manaTaps = 0;
    int manaFailures = 0;
    int attacks = 0;
    // Mana telemetry (see docs/sim-telemetry.md)
    int manaProduced = 0;      ///< mana added to a pool by taps (pool total after minus before)
    int manaSpent = 0;         ///< mana removed from a pool by Command_PayCost
    int manaFloatingLost = 0;  ///< mana still in a pool when a phase ended (the rules empty it)
    int tapRefused = 0;        ///< Command_TapForMana the server refused
    int payRefused = 0;        ///< Command_PayCost the server refused or answered "not paid"
    QStringList refusals;      ///< "MANA_REFUSED ..." / "PAY_NOT_PAID ..." lines, one per refusal
    // Undo probe
    int probesResolve = 0;
    int probesCombatDamage = 0;
    int probesAttack = 0; ///< --probe-card: attacks made to test the card's own attack trigger
    int probesMana = 0;
    int probeUndoRefused = 0; ///< undo refused (and verified to change nothing)
    int probeUndoPartial = 0; ///< multi-record undo stopped at a record it can't undo: a partial rewind, a probe limit
    int probeRewindVotes = 0; ///< undo opened a rewind vote: the probe approved it as the other seats
    QStringList promptUndoWarnings; ///< prompt-resumed resolves whose undo/redo did not restore the state (soft)
    QStringList xfails;             ///< known server bugs the probe hit (see kXfails), not failures
    // Run
    int invariantChecks = 0;
    int parityChecks = 0;
    qint64 wallMs = 0;
    int cardsCastAdversarial = 0;   ///< spells cast out of turn or in response by the adversarial policy
    // Card probe (--probe-card)
    QString outcome;
    QString outcomeDetail;
    QStringList probeCommands;
    // Scenario recording (--emit-scenario): the start state and the commands as scenario_runner steps.
    QJsonObject probeStart;          ///< {"cards": [...], "setup": {...}} at the first probe command
    QList<QJsonObject> probeSteps;
    QStringList probeSkipped;        ///< commands with no scenario verb
    int findingStep = -1;            ///< index into probeSteps of the step that raised the soft finding
    bool probeTruncated = false;     ///< a seat other than A/B acted; later steps are not recorded
    // Trigger exercise (probeTriggers)
    QStringList triggersFired;       ///< "Mode" of the card's triggers the server offered after an event
    QStringList triggersSilent;      ///< "Mode detail" of triggers that never fired after every variant
    QStringList triggersUnexercised; ///< modes (or variants) the probe has no event for
};

const char *kPhaseNames[] = {"untap",   "upkeep",         "draw",   "main1", "begin_combat", "declare_attackers",
                             "declare_blockers", "combat_damage", "end_combat", "main2", "end"};

/// Index in @p steps of the step that raised the finding described by @p detail.
int findingStepFor(const QList<QJsonObject> &steps, const QString &detail)
{
    int step = int(steps.size()) - 1;
    if (detail.startsWith("RESOLVE_REFUSED")) { // noted after the fact: the step is the last resolve
        while (step > 0 && !steps[step]["do"].toString().startsWith("resolve")) {
            --step;
        }
    } else if (detail.contains("MANA_REFUSED")) { // the refused tap is the finding: the scenario ends there
        for (int i = step; i >= 0; --i) {
            if (steps[i]["do"].toString() == "tap_for_mana") {
                return i;
            }
        }
    } else if (detail.startsWith("unpaid")) { // cast() undoes the mana after the refusal: the step is the payment
        for (int i = step; i >= 0; --i) {
            if (steps[i]["do"].toString() == "pay_cost") {
                return i;
            }
        }
    }
    return step;
}

/// A refused undo of several records (to_record_id) may have rewound the records after the blocking one; a single-record
/// refusal must change nothing.
bool refusedUndoIsPartialRewind(int recordsUndone)
{
    return recordsUndone >= 2;
}

/// True when @p detail names a refusal the rules require, so the probe reached a limit of its own (it tried something a
/// player may not do) and the server is right: a cost nobody can pay, a forbidden timing, an activation condition that
/// is not met, an ability that works only from another zone, or an illegal or missing target. Matched on the server's
/// refusal text ("server: ..." or the pay/cast issue), never on a card name. "... by hand" refusals (the engine's own
/// gaps, such as "can only be activated by hand: its activation limit can't be counted") are not matched.
bool refusalIsByTheRules(const QString &detail, bool arrowFromServerList = false)
{
    // The probe drew the arrow from the server's own legal-target list: "is not a legal target" then means two server
    // checks disagree, which is a real gap.
    if (arrowFromServerList && detail.contains(QLatin1String("is not a legal target"), Qt::CaseInsensitive)) {
        return false;
    }
    static const QRegularExpression byTheRules(
        QStringLiteral(
            // a cost that cannot be paid: nothing to discard, sacrifice, reveal or tap
            "isn't there to pay with"
            // a forbidden timing
            "|can't be cast in this phase|forbids casting|can only be cast (in its owner's main phase|during)"
            "|can only be activated as a sorcery|can only (?:\\w+ )?(?:before or )?during combat|can only tap for mana "
            "in your main phase"
            "|cast it only during|can only boast if|can only be activated in a Commander game|already used "
            "that|already used a loyalty"
            "|can only activate this ability (?:once|\\d+ time)|can't be activated: .* forbids it"
            // an activation or cast condition that is not met
            "|can only be activated if |its condition is not met"
            // an ability that works only from another zone
            "|can only be activated from |it is cast only from the graveyard|can't be cast from the graveyard"
            // illegal or missing targets
            "|is not a legal target|no legal target for|not enough legal targets|can't be targeted: .* forbids it"
            "|targets must have different controllers|the targets have different controllers|they have different "
            "controllers"
            "|this Aura needs a target|targets share only|no legal choice of modes"),
        QRegularExpression::CaseInsensitiveOption);
    return byTheRules.match(detail).hasMatch();
}

/// First command-log line of a probe that records a refusal the rules do not require, or empty when none does.
/// Skips three expected probe paths:
/// - a refused Command_UndoResolve (`-> code 11` with no `[refused: ...]`), which probeResolve() already judges
///   (unchanged state counts as probeUndoRefused; a multi-record partial rewind counts as probeUndoPartial; a
///   single-record state change raises a finding);
/// - an intermediate Command_PromptResponse (`-> code 11` with no `[refused: ...]`) when a contiguous subsequent
///   non-cancel Command_PromptResponse for the same `prompt_id` succeeds (`-> code 1`), as happens when
///   answerPrompts() probes candidates for an open prompt (e.g. PICK_TEXT filtered by nameFilter);
/// - the initial `Command_ResolveCard` refusal asking to "draw an arrow" when resolveStack() retries it with
///   "(arrow drawn)" (if the retry itself is refused, that later line is still reported).
QString firstProbeRefusal(const QStringList &commands, bool arrowFromServerList = false)
{
    static const QRegularExpression refusedLine(QStringLiteral("\\[refused: (.*)\\] -> code \\d+$|-> code 11$"));
    static const QRegularExpression promptIdRe(
        QStringLiteral("\\[Command_PromptResponse\\.ext\\] \\{[^}]*\\bprompt_id: (\\d+)\\b"));
    static const QRegularExpression cancelTrueRe(
        QStringLiteral("\\[Command_PromptResponse\\.ext\\] \\{[^}\"]*\\bcancel: true\\b"));
    for (int i = 0; i < commands.size(); ++i) {
        const QString &line = commands[i];
        const QRegularExpressionMatch m = refusedLine.match(line);
        if (!m.hasMatch()) {
            continue;
        }
        const QString reason = m.captured(1);
        if (reason.isEmpty() && line.contains(QLatin1String("[Command_UndoResolve.ext]"))) {
            continue;
        }
        if (reason.isEmpty()) {
            const QRegularExpressionMatch pm = promptIdRe.match(line);
            if (pm.hasMatch()) {
                const QString promptId = pm.captured(1);
                bool retriedOk = false;
                for (int j = i + 1; j < commands.size(); ++j) {
                    const QString &next = commands[j];
                    const QRegularExpressionMatch nm = promptIdRe.match(next);
                    if (!nm.hasMatch() || nm.captured(1) != promptId) {
                        break;
                    }
                    if (!refusedLine.match(next).hasMatch() && next.endsWith(QLatin1String(" -> code 1"))) {
                        retriedOk = !cancelTrueRe.match(next).hasMatch();
                        break;
                    }
                }
                if (retriedOk) {
                    continue;
                }
            }
        }
        if (reason.contains(QLatin1String("draw an arrow"), Qt::CaseInsensitive)) {
            const int noteAt = line.indexOf(QLatin1String("  # resolve "));
            const int refAt = line.indexOf(QLatin1String("  [refused: "), noteAt);
            if (noteAt >= 0 && refAt > noteAt) {
                const QString subject = line.mid(noteAt + 12, refAt - (noteAt + 12));
                const QString retryTag = QStringLiteral("  # resolve ") + subject + QStringLiteral(" (arrow drawn)");
                bool retried = false;
                for (int j = i + 1; j < commands.size(); ++j) {
                    const QString &next = commands[j];
                    if (next.contains(retryTag + QLatin1String(" -> code ")) ||
                        next.contains(retryTag + QLatin1String("  [refused: "))) {
                        retried = true;
                        break;
                    }
                    if (!next.contains(QLatin1String("  # query targets of the stack object")) &&
                        !next.contains(QLatin1String("  # arrow for the stack object"))) {
                        break;
                    }
                }
                if (retried) {
                    continue;
                }
            }
        }
        if (!refusalIsByTheRules(reason, arrowFromServerList)) {
            return line.left(400);
        }
    }
    return {};
}

/// One simulated game. Everything the bot does is a GameCommand sent through Server_Player::processGameCommand.
class Sim
{
public:
    explicit Sim(const Options &_opt)
        : opt(_opt), seededRng(_opt.seed), botRng(_opt.seed ^ 0x5151515151515151ULL), probeRng(_opt.seed ^ 0xA5A5A5A5A5A5A5A5ULL)
    {
    }

    ~Sim()
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    Result run()
    {
        rng = &seededRng;
        QElapsedTimer timer;
        timer.start();
        try {
            if (opt.probeCard.isEmpty()) {
                runGame();
            } else {
                runProbe();
            }
        } catch (const std::exception &e) {
            fail("hang/crash", QString("exception: ") + e.what());
        }
        result.turnsPlayed = turnsDone;
        result.wallMs = timer.elapsed();
        if (!opt.probeCard.isEmpty()) {
            classifyProbe();
        }
        if (!result.error.isEmpty()) {
            writeBundle();
        }
        return result;
    }

private:
    struct Violation
    {
        QString what;
    };

    Options opt;
    SeededRng seededRng;
    Result result;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[SEATS];
    QuietUserInterface *uis[SEATS] = {};
    Server_Game *game = nullptr;
    Server_Player *players[SEATS] = {};
    DeckFile decks[SEATS];
    int initialCards[SEATS] = {};
    QMap<QString, CardFacts> facts;
    QStringList commandLog;
    QStringList notes;
    int turnActions = 0;
    int phaseActions = 0;
    int turnsDone = 0;
    int promptsAccepted = 0; ///< answerPrompts: answers the server accepted (a cancel is not one)
    int promptsRejected = 0; ///< answerPrompts: prompts it could only cancel or that a refused answer closed
    QStringList
        exileCounterTypes; ///< counter types the loaded scripts name: their cards may keep them in exile (invariant 3)
    bool failed = false;
    Response::ResponseCode lastCode = Response::RespOk;
    ResponseContainer *lastRc = nullptr;
    QString lastRefusalReason; ///< reason of the RESOLVE_REFUSED notice the last command raised (empty when none)

    // ----- failure plumbing ----------------------------------------------------------------------------------------

    bool fail(const QString &invariant, const QString &detail)
    {
        if (!failed) {
            failed = true;
            result.invariant = invariant;
            result.error = invariant + ": " + detail;
        }
        return false;
    }

    QString repro() const
    {
        QStringList parts = {"sim_runner", "--decks"};
        for (const DeckFile &d : decks) {
            parts << d.path;
        }
        parts << "--cards" << opt.cards << "--seed" << QString::number(opt.seed) << "--turns"
              << QString::number(opt.turns) << "--policy" << opt.policy << "--invariants" << opt.invariants;
        if (opt.probeUndo) {
            parts << "--probe-undo" << "--probe-rate" << QString::number(opt.probeRate);
        }
        return parts.join(' ');
    }

    QString board() const
    {
        QStringList lines;
        for (int p = 0; p < SEATS; ++p) {
            if (!players[p]) {
                continue;
            }
            for (const char *z : {ZoneNames::TABLE, ZoneNames::HAND, ZoneNames::STACK, ZoneNames::GRAVE, ZoneNames::EXILE}) {
                Server_CardZone *zone = players[p]->getZones().value(z, nullptr);
                if (!zone) {
                    continue;
                }
                QStringList names;
                for (const Server_Card *card : zone->getCards()) {
                    names << QString("%1#%2%3").arg(card->getName()).arg(card->getId()).arg(card->getTapped() ? "(T)" : "");
                }
                if (!names.isEmpty()) {
                    lines << QString("  %1.%2: %3").arg(QChar('A' + p)).arg(z).arg(names.join(", "));
                }
            }
            lines << QString("  %1.life: %2%3").arg(QChar('A' + p)).arg(life(p)).arg(players[p]->getConceded() ? " (out)" : "");
        }
        return lines.join("\n");
    }

    /// Failure bundle: transcripts/<run-id>/{repro.txt, violation.txt, commands.txt, last30.txt, board.txt}.
    void writeBundle()
    {
        const QString base = opt.transcripts.isEmpty() ? QDir::temp().filePath("sim-transcripts") : opt.transcripts;
        const QString dir = QString("%1/seed%2-%3").arg(base).arg(opt.seed).arg(QFileInfo(decks[0].path).completeBaseName());
        QDir().mkpath(dir);
        auto write = [&](const QString &name, const QString &text) {
            QFile f(dir + "/" + name);
            if (f.open(QIODevice::WriteOnly | QIODevice::Text)) {
                f.write(text.toUtf8());
            }
        };
        write("repro.txt", repro() + "\n");
        write("violation.txt", result.error + "\n\nboard at failure:\n" + board() + "\n");
        write("commands.txt", commandLog.join("\n") + "\n");
        write("last30.txt", commandLog.mid(qMax(0, int(commandLog.size()) - 30)).join("\n") + "\n");
        result.bundleDir = dir;
    }

    // ----- policy and probe helpers --------------------------------------------------------------------------------

    SeededRng botRng; ///< adversarial choices; separate from the game's rng so the policy never shifts a shuffle
    SeededRng probeRng;
    bool probesDisabled = false; ///< after an XFAIL the state may have diverged; stop probing this game
    int promptsAnswered = 0;
    QList<GameCommand> answerLog;     ///< every accepted prompt answer, index = promptsAnswered at the time it was given
    /// An option an answer picked, by what it is: the option order can change on a redo.
    struct PickedOption
    {
        QString label;
        int playerId = -1;
        QString zone;
        int cardId = -1;
    };
    static PickedOption pickedOption(const ServerInfo_Prompt::Option &option)
    {
        return {QString::fromStdString(option.label()), int(option.player_id()), QString::fromStdString(option.zone_name()),
                int(option.card_id())};
    }
    QList<QList<PickedOption>> answerPicks; ///< the options each logged answer picked
    QList<QList<PickedOption>> replayPicks;
    QList<GameCommand> replayAnswers; ///< answers a redo gives first, in order, so it makes the same choices as the first resolve
    int replayUsed = 0;
    int promptsClosedByRefusal = 0; ///< answers the server refused that still closed the prompt (the spell stays on the stack)

    bool adversarial() const
    {
        return opt.policy == "adversarial";
    }

    int pickIndex(int n)
    {
        return n <= 1 ? 0 : int(botRng.rand(0, n - 1));
    }

    bool coin(int percent = 50)
    {
        return int(botRng.rand(0, 99)) < percent;
    }

    bool sampleProbe()
    {
        return opt.probeUndo && !failed && !probesDisabled && int(probeRng.rand(0, 99)) < opt.probeRate;
    }

    int poolTotal(int seat) const
    {
        if (!players[seat] || players[seat]->getConceded()) {
            return 0;
        }
        const rules::ManaPool p = CostPayer::poolOf(players[seat]);
        return p.w + p.u + p.b + p.r + p.g + p.c;
    }

    /// An undo history entry as far as the check for a pushed-out resolve needs it.
    struct HistoryEntry
    {
        int id;
        bool step;    ///< a server step: not counted toward the history's limit
        bool resolve; ///< a spell, combat damage or a state-based action: what "last resolve" can name
        QString label;
    };
    /// The full game state as diffable lines: every card of every zone (ServerInfo_Card is the same view the
    /// reconnect snapshot serialises), player counters, the mana pool, and the omniscient snapshot minus its player list
    /// (stack order, combat, prompt, statics, phase). Library order is kept apart: a shuffle is not undoable.
    struct Dump
    {
        QStringList lines;
        QStringList order;    ///< library positions
        QStringList triggerLines; ///< lines with trigger-offer ids replaced by their source (xfail redo-trigger-id only)
        QList<HistoryEntry> history; ///< oldest first
    };

    /// Protobuf text format flattened to one "path.field: value" line per scalar, so a diff names the field.
    static QStringList flatten(const QString &prefix, const QString &text)
    {
        QStringList out;
        QStringList path;
        for (const QString &raw : text.split('\n', Qt::SkipEmptyParts)) {
            const QString l = raw.trimmed();
            if (l.endsWith('{')) {
                path << l.left(l.size() - 1).trimmed();
            } else if (l == "}") {
                if (!path.isEmpty()) {
                    path.removeLast();
                }
            } else {
                out << prefix + path.join('.') + (path.isEmpty() ? "" : " ") + l;
            }
        }
        return out;
    }

    Dump dumpState() const
    {
        Dump d;
        QSet<int> tokIds;
        int tokenSeq = 0;
        for (int p = 0; p < SEATS; ++p) {
            if (players[p]->getConceded()) {
                d.lines << QString("%1: conceded").arg(seatName(p));
                continue;
            }
            // Reads only, so a player's cards share one evaluation. It ends before the snapshot below, which has its own.
            const serverrules::BoardEvalScope evalScope(game, server.library);
            for (auto it = players[p]->getZones().constBegin(); it != players[p]->getZones().constEnd(); ++it) {
                for (const Server_Card *card : it.value()->getCards()) {
                    ServerInfo_Card info;
                    const_cast<Server_Card *>(card)->getInfo(&info);
                    const QString zname = it.value()->getName();
                    if (zname == ZoneNames::DECK) {
                        d.order << QString("%1.deck#%2 at %3,%4").arg(seatName(p)).arg(card->getId()).arg(info.x()).arg(info.y());
                        info.clear_x();
                        info.clear_y();
                    }
                    QString label = QString::number(card->getId());
                    if (!info.ability_token() && !info.token_script().empty()) {
                        // A token a resolve created gets a fresh, never reused id when the resolve is redone: compare by position
                        label = QString("token%1").arg(tokenSeq++);
                        info.clear_id();
                    }
                    d.lines << QString("%1.%2#%3 %4").arg(seatName(p), zname, label, QString::fromStdString(info.ShortDebugString()));
                    if (info.ability_token()) {
                        tokIds.insert(card->getId());
                        label = QString("tok%1.%2").arg(info.ability_source_id()).arg(info.ability_index());
                        info.clear_id();
                    }
                    d.triggerLines << QString("%1.%2#%3 %4").arg(seatName(p), zname, label, QString::fromStdString(info.ShortDebugString()));
                }
            }
            for (auto *counter : players[p]->getCounters()) {
                d.lines << QString("%1.counter#%2 = %3").arg(seatName(p)).arg(counter->getId()).arg(counter->getCount());
                d.triggerLines << d.lines.last();
            }
        }
        Event_GameStateChanged snap = SimGameAccess::snapshot(game, players[viewerSeat()], true);
        for (ServerInfo_Player &sp : *snap.mutable_player_list()) {
            sp.clear_zone_list();
            const QStringList f = flatten(QString("player %1 ").arg(sp.properties().player_id()), QString::fromStdString(sp.DebugString()));
            d.lines << f;
            d.triggerLines << f;
        }
        for (const ServerInfo_ResolveHistoryEntry &e : snap.resolve_history()) {
            d.history.append({int(e.id()), e.is_step(),
                              e.kind() != ServerInfo_ResolveHistoryEntry::ACTION &&
                                  e.kind() != ServerInfo_ResolveHistoryEntry::STEP,
                              QString::fromStdString(e.label())});
        }
        snap.clear_player_list();
        snap.clear_seconds_elapsed();
        snap.clear_local_player_id();
        for (const QString &t : flatten("game ", QString::fromStdString(snap.DebugString()))) {
            d.lines << t;
            const int at = t.indexOf("card_id: ");
            if (at < 0 || !tokIds.contains(t.mid(at + 9).toInt())) {
                d.triggerLines << t;
            }
        }
        return d;
    }

    static QString diffLines(const QStringList &before, const QStringList &after)
    {
        QMap<QString, int> balance;
        for (const QString &l : before) {
            ++balance[l];
        }
        for (const QString &l : after) {
            --balance[l];
        }
        QStringList out;
        int shown = 0;
        for (auto it = balance.constBegin(); it != balance.constEnd(); ++it) {
            if (it.value() != 0 && shown++ < 16) {
                out << QString("  %1 %2").arg(it.value() > 0 ? "- (lost)" : "+ (extra)", it.key());
            }
        }
        return out.join("\n");
    }

    /// Resolve-history ids are monotonic and never reused, so a redone resolve legitimately gets a new one:
    /// compare the entries by position instead of by absolute id.
    static Dump withResolveIdsByPosition(Dump d)
    {
        static const QRegularExpression idField(QStringLiteral("^(game resolve_history .*?)id: \\d+(.*)$"));
        int seen = 0;
        for (QString &line : d.lines) {
            const QRegularExpressionMatch m = idField.match(line);
            if (m.hasMatch()) {
                line = m.captured(1) + QStringLiteral("id: #%1").arg(seen++) + m.captured(2);
            }
        }
        return d;
    }

    /// Empty when the two dumps agree; library order only counts when @p compareOrder.
    mutable bool lastTriggerIdOnly = false; ///< the last mismatch differed only in trigger-offer card ids
    mutable bool lastPtOnly = false;        ///< the last mismatch differed only in a card's pt field
    int newHistoryRecords = 0; ///< non-step history records the probed command added (see compareDumps' cap check)
    mutable bool lastIdOnly = false;        ///< the last mismatch differed only in card ids (same names, zones and state)

    /// A dump line or library-order entry without the card ids in it, so cards compare by name, zone and state.
    static QString stripCardIds(QString l)
    {
        static const QRegularExpression label(QStringLiteral("#\\d+"));
        static const QRegularExpression field(
            QStringLiteral("\\b(id|card_id|start_card_id|attach_card_id|ability_source_id|source_id|target_card_id): \\d+"));
        l.replace(label, QStringLiteral("#"));
        l.replace(field, QStringLiteral("\\1: "));
        return l;
    }
    /// @p pre without its last resolve when the probed command pushed that resolve out of the full history, so that no
    /// undo can name it again. The ids must prove it: the history drops its oldest entry first and ids only go up, so
    /// the resolve has to be gone already in @p post (before the undo), older than all that is left there and in
    /// @p got, with the history at its limit. Anything else stays in, and is reported when @p got lacks it.
    Dump withoutPushedOutResolve(const Dump &pre, const Dump &post, const Dump &got)
    {
        constexpr int limit = 50; // Server_Game::MAX_UNDO_ENTRIES, steps not counted
        const QLatin1String lastResolve("game last_resolve_");
        const auto last = std::find_if(pre.history.crbegin(), pre.history.crend(),
                                       [](const HistoryEntry &e) { return e.resolve; });
        if (last == pre.history.crend() || post.history.isEmpty() || got.history.isEmpty()) {
            return pre;
        }
        const auto actions =
            std::count_if(post.history.cbegin(), post.history.cend(), [](const HistoryEntry &e) { return !e.step; });
        const auto newer = [&last](const HistoryEntry &e) { return e.id > last->id; };
        const bool pushedOut = actions == limit && std::all_of(post.history.cbegin(), post.history.cend(), newer) &&
                               std::all_of(got.history.cbegin(), got.history.cend(), newer);
        const bool namesOne = std::any_of(got.lines.cbegin(), got.lines.cend(), [&lastResolve](const QString &l) {
            return l.startsWith(lastResolve);
        });
        if (!pushedOut || namesOne) {
            return pre;
        }
        commandLog << QString("PROBE NOTE the full history (%1 actions) pushed out the last resolve %2 (id %3, oldest "
                              "left is id %4): not expected back")
                          .arg(actions)
                          .arg(last->label)
                          .arg(last->id)
                          .arg(post.history.first().id);
        std::cerr << commandLog.last().toStdString() << std::endl; // a run that passes writes no command file
        Dump out = pre;
        for (QStringList *lines : {&out.lines, &out.triggerLines}) {
            lines->erase(std::remove_if(lines->begin(), lines->end(),
                                        [&lastResolve](const QString &l) { return l.startsWith(lastResolve); }),
                         lines->end());
        }
        return out;
    }

    QString compareDumps(const Dump &want, const Dump &got, bool compareOrder) const
    {
        // A history at its cap (Server_Game::MAX_UNDO_ENTRIES, 50 non-step entries) drops its oldest entry when the probed
        // resolve pushes a new one, and no undo can bring that back: a long probe run is always there, so the history
        // lines carry no signal then (found by the attack sweep: "undo drops the first resolve_history record").
        const auto historyActions = [](const Dump &d) {
            int n = 0;
            for (const QString &l : d.lines) {
                n += l == QLatin1String("game resolve_history is_step: false") ? 1 : 0;
            }
            return n;
        };
        // The cap is reached when the probed command pushes the history past 50 between the two dumps, not only when the
        // earlier dump was already full: an undo of a resolve that pushed 2 records onto 49 cannot bring back the evicted one.
        if (historyActions(want) >= 50 || historyActions(want) + newHistoryRecords > 50) {
            const auto noHistory = [](const QStringList &in) {
                QStringList out;
                for (const QString &l : in) {
                    if (!l.startsWith(QLatin1String("game resolve_history "))) {
                        out << l;
                    }
                }
                return out;
            };
            Dump a = want, b = got;
            a.lines = noHistory(want.lines);
            b.lines = noHistory(got.lines);
            a.triggerLines = noHistory(want.triggerLines);
            b.triggerLines = noHistory(got.triggerLines);
            return compareDumpsExact(a, b, compareOrder);
        }
        return compareDumpsExact(want, got, compareOrder);
    }

    QString compareDumpsExact(const Dump &want, const Dump &got, bool compareOrder) const
    {
        QString diff = diffLines(want.lines, got.lines);
        lastTriggerIdOnly = lastPtOnly = false;
        if (!diff.isEmpty() && !(compareOrder && want.order != got.order)) {
            lastTriggerIdOnly = diffLines(want.triggerLines, got.triggerLines).isEmpty();
            static const QRegularExpression pt(" pt: \"[^\"]*\"");
            QStringList a = want.lines, b = got.lines;
            for (QString &l : a) {
                l.remove(pt);
            }
            for (QString &l : b) {
                l.remove(pt);
            }
            lastPtOnly = diffLines(a, b).isEmpty();
        }
        if (compareOrder && want.order != got.order) {
            diff += (diff.isEmpty() ? "" : "\n") + QString("  library order differs");
        }
        lastIdOnly = false;
        if (!diff.isEmpty()) {
            // The server legitimately issues a new id to a created copy or token and to a card that changes owner or
            // goes face down (server_abstract_player.cpp moveCard / newCardId): compare by name, zone and state.
            QStringList a, b, oa, ob;
            for (const QString &l : want.lines) {
                a << stripCardIds(l);
            }
            for (const QString &l : got.lines) {
                b << stripCardIds(l);
            }
            for (const QString &l : want.order) {
                oa << stripCardIds(l);
            }
            for (const QString &l : got.order) {
                ob << stripCardIds(l);
            }
            lastIdOnly = diffLines(a, b).isEmpty() && (!compareOrder || oa == ob);
        }
        return diff;
    }

    /// Known server bugs the probe finds. A hit is logged as XFAIL and does not fail the run; keys are
    /// "<probe kind>:<spell or card name>" prefixes. Each needs a note saying what is wrong and where.
    struct Xfail
    {
        const char *kind;     ///< probe kind prefix, e.g. "undo-resolve"
        const char *contains; ///< text every mismatch of this bug has in its diff (unused when @c shape is set)
        int shape;            ///< 0 = text match, 1 = only trigger-offer ids differ, 2 = only a pt field differs
        const char *note;
        bool keepProbing;     ///< the leftover state is harmless, so later probes stay valid
    };
    static const QList<Xfail> &knownXfails()
    {
        static const QList<Xfail> list = {
            {"refused-undo-changed-state", "", 2,
             "XFAIL refused-undo-combat-pt: a refused undo after combat damage leaves a creature's pt changed (3/1 became 1/1)", false},
        };
        return list;
    }

    void noteXfailOnce(const QString &key, const QString &note)
    {
        const QString line = key + " -- " + note;
        if (!result.xfails.contains(line)) {
            result.xfails << line;
        }
    }

    /// A probe mismatch. @p soft (a prompt was involved): warning only. Known bug: XFAIL. Otherwise a failure.
    bool attackSoft = false; ///< inside probeAttack: undo mismatches become the probe's finding instead of failing the run

    void reportProbe(const QString &kind, const QString &subject, const QString &diff, bool soft)
    {
        const QString key = kind + ":" + subject;
        const QString text = QString("%1 of %2 did not restore the state:\n%3").arg(kind, subject, diff);
        commandLog << "PROBE MISMATCH " + text;
        if (soft) {
            result.promptUndoWarnings << key;
            return;
        }
        for (const Xfail &x : knownXfails()) {
            const bool match = x.shape == 1 ? lastTriggerIdOnly : x.shape == 2 ? lastPtOnly : diff.contains(QString::fromLatin1(x.contains));
            if (kind == QString::fromLatin1(x.kind) && match) {
                noteXfailOnce(kind + ":" + QString::fromLatin1(x.note).section(' ', 1, 1), QString::fromLatin1(x.note));
                if (!x.keepProbing) {
                    probesDisabled = true; // the state may have diverged from a clean run
                }
                return;
            }
        }
        if (attackSoft) {
            // The attack part of a card probe: a mismatch is recorded as the card's finding (first one wins, so "attack
            // trigger not offered" is not hidden by a later undo mismatch) and the probe plays on without more undo probes.
            probeFinding("undo_mismatch", "5 undo probe: " + text);
            probesDisabled = true;
            return;
        }
        fail("5 undo probe", text);
    }

    /// Undo then redo a completed resolve (or combat damage). @p pre was taken before @p command was sent, and the
    /// command has succeeded. Undo must give @p pre back; the redo must give the state before the undo back.
    void probeResolve(int seat, const GameCommand &command, const QString &subject, const Dump &pre, quint64 rngBefore, int promptsBefore, bool combat,
                      int tokenSource = -1, int tokenIndex = -1)
    {
        const int refusalsBefore = promptsClosedByRefusal;
        answerPrompts(); // a resolve paused on a prompt is finished first
        if (failed) {
            return;
        }
        if (promptsClosedByRefusal != refusalsBefore) {
            return; // the resolve was refused and recorded nothing: there is no resolve of this command to undo
        }
        const bool soft = promptsAnswered > promptsBefore;
        const bool usedRng = seededRng.calls != rngBefore;
        const int answeredAtPost = promptsAnswered;
        const Dump post = dumpState();
        (combat ? result.probesCombatDamage : result.probesResolve) += 1;
        GameCommand undo;
        auto *undoCmd = undo.MutableExtension(Command_UndoResolve::ext);
        {
            // The resolve and the state-based actions after it are separate undo records: undo back to the first record this
            // command made, or a plain undo takes only the "State-based action" one (server_sba.cpp runAdvisorySbas).
            static const QRegularExpression histId(QStringLiteral("^game resolve_history id: (\\d+)$"));
            int preMax = -1;
            for (const QString &l : pre.lines) {
                const QRegularExpressionMatch m = histId.match(l);
                if (m.hasMatch()) {
                    preMax = qMax(preMax, m.captured(1).toInt());
                }
            }
            const Event_GameStateChanged hist = SimGameAccess::snapshot(game, players[viewerSeat()], true);
            int firstNew = -1, newCount = 0;
            for (const ServerInfo_ResolveHistoryEntry &e : hist.resolve_history()) {
                if (e.id() > preMax && !e.is_step()) {
                    ++newCount;
                    firstNew = firstNew < 0 ? int(e.id()) : qMin(firstNew, int(e.id()));
                }
            }
            if (newCount >= 2) {
                undoCmd->set_to_record_id(firstNew);
            }
            newHistoryRecords = newCount;
        }
        const int undoRecords = newHistoryRecords;
        if (send(seat, undo, "probe: undo " + subject) != Response::RespOk) {
            // A refused undo must change nothing.
            const QString diff = compareDumps(post, dumpState(), true);
            if (!diff.isEmpty() && refusedUndoIsPartialRewind(undoRecords)) {
                // By design a multi-record undo stops at the record it can't undo and the later ones stay undone. The probe keeps
                // no per-record snapshots to check where it stopped, so this is a probe limit, not a gap.
                ++result.probeUndoPartial;
            } else if (!diff.isEmpty()) {
                reportProbe("refused-undo-changed-state", subject, diff, soft);
            } else {
                ++result.probeUndoRefused;
            }
            return;
        }
        if (rewindvote::isPending(game)) {
            // The range holds another player's entries: the undo only asked them. Approve as every other seat, the way a
            // cooperative opponent would, and note it: an undo of a player's own command should not need to ask.
            ++result.probeRewindVotes;
            for (int p = 0; p < SEATS; ++p) {
                if (p != seat && players[p] && !players[p]->getConceded() && rewindvote::isPending(game)) {
                    GameCommand vote;
                    vote.MutableExtension(Command_RewindVote::ext)->set_vote(Command_RewindVote::APPROVE);
                    send(p, vote, "probe: approve the rewind of " + subject);
                }
            }
            if (rewindvote::isPending(game)) {
                reportProbe(combat ? "undo-combat-damage" : "undo-resolve", subject, "the rewind vote stayed open after every seat approved", soft);
                return;
            }
        }
        const Dump afterUndo = dumpState();
        const QString undone = compareDumps(withoutPushedOutResolve(pre, post, afterUndo), afterUndo, !usedRng);
        newHistoryRecords = 0; // only the undo-to-pre comparison spans the probed command's new records
        if (!undone.isEmpty()) {
            if (lastIdOnly) {
                // Everything is back where it was, under another id: a finding of its own, and the probe plays on.
                probeFinding("undo_id_changed", "undo probe: undo of " + subject + " gave cards back under different ids:\n" + undone);
            } else {
                reportProbe(combat ? "undo-combat-damage" : "undo-resolve", subject, undone, soft);
                return;
            }
        }
        GameCommand redo = command;
        if (tokenSource >= 0 && !combat) {
            // The dropped trigger came back under a new id: resolve that one.
            for (const Server_Card *c : zone(seat, ZoneNames::STACK)->getCards()) {
                ServerInfo_Card ci;
                const_cast<Server_Card *>(c)->getInfo(&ci);
                if (ci.ability_token() && ci.ability_source_id() == tokenSource && ci.ability_index() == tokenIndex) {
                    redo.MutableExtension(Command_ResolveCard::ext)->set_card_id(c->getId());
                    break;
                }
            }
        }
        const int replaySize = answeredAtPost - promptsBefore;
        replayAnswers = answerLog.mid(promptsBefore, replaySize);
        replayPicks = answerPicks.mid(promptsBefore, replaySize);
        replayUsed = 0;
        send(seat, redo, "probe: redo " + subject);
        answerPrompts();
        // A mode answer the server refused (no legal target) leaves the spell on the stack: resolve it again, with the
        // next option, so the probe does not hand an unresolved spell back to the bot every time.
        for (int again = 0; again < 4 && !failed && promptsClosedByRefusal != refusalsBefore; ++again) {
            const int seen = promptsClosedByRefusal;
            send(seat, redo, "probe: redo again " + subject);
            answerPrompts();
            if (promptsClosedByRefusal == seen) {
                break;
            }
        }
        const bool replayedAll = replaySize > 0 && replayUsed == replaySize;
        replayAnswers.clear();
        replayPicks.clear();
        if ((!soft || replayedAll) && !usedRng) {
            const QString redone =
                compareDumps(withResolveIdsByPosition(post), withResolveIdsByPosition(dumpState()), true);
            if (!redone.isEmpty() && !lastIdOnly) {
                reportProbe(combat ? "redo-combat-damage" : "redo-resolve", subject, redone, false);
            }
        }
    }

    /// Undo then redo one mana tap. @p pre was taken before @p tap, which succeeded.
    void probeMana(int seat, const GameCommand &tap, const QString &subject, const Dump &pre)
    {
        ++result.probesMana;
        const Dump post = dumpState();
        GameCommand undo;
        undo.MutableExtension(Command_UndoMana::ext);
        if (send(seat, undo, "probe: undo mana " + subject) != Response::RespOk) {
            reportProbe("undo-mana-refused", subject, "  Command_UndoMana was refused right after a successful tap", false);
            return;
        }
        const QString undone = compareDumps(pre, dumpState(), true);
        if (!undone.isEmpty()) {
            reportProbe("undo-mana", subject, undone, false);
            return;
        }
        send(seat, tap, "probe: redo mana " + subject);
        const QString redone = compareDumps(post, dumpState(), true);
        if (!redone.isEmpty()) {
            reportProbe("redo-mana", subject, redone, false);
        }
    }

    /// A legal-but-odd answer to a prompt: random subsets between min and max (often the extremes), the decline option
    /// of an UNLESS_PAY, lopsided divisions, shuffled orders.
    GameCommand adversarialAnswer(const ServerInfo_Prompt &prompt)
    {
        GameCommand c;
        auto *cmd = c.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(prompt.prompt_id());
        const int n = prompt.options_size();
        QList<int> order;
        for (int i = 0; i < n; ++i) {
            order << i;
        }
        for (int i = n - 1; i > 0; --i) {
            order.swapItemsAt(i, pickIndex(i + 1));
        }
        switch (prompt.kind()) {
            case ServerInfo_Prompt::DIVIDE: {
                int left = int(prompt.total()) - n * int(prompt.min());
                if (left < 0 || n == 0) {
                    break;
                }
                QList<int> amounts;
                for (int i = 0; i < n; ++i) {
                    amounts << int(prompt.min());
                }
                for (int i = 0; i < n && left > 0; ++i) {
                    const int give = i == n - 1 || coin(40) ? left : int(botRng.rand(0, left));
                    amounts[order[i]] += give;
                    left -= give;
                }
                for (int a : amounts) {
                    cmd->add_amount(a);
                }
                break;
            }
            case ServerInfo_Prompt::PICK_AMOUNTS: {
                int cap = 0;
                for (const auto &o : prompt.options()) {
                    cap += int(o.max());
                }
                int left = coin() ? int(prompt.min()) : (prompt.max() > 0 ? qMin(int(prompt.max()), cap) : cap);
                QList<int> amounts(n, 0);
                for (int idx : order) {
                    const int give = qMin(left, int(prompt.options(idx).max()));
                    amounts[idx] = give;
                    left -= give;
                }
                for (int a : amounts) {
                    cmd->add_amount(a);
                }
                break;
            }
            case ServerInfo_Prompt::ORDER_CARDS:
                for (int idx : order) {
                    cmd->add_option(unsigned(idx));
                }
                break;
            case ServerInfo_Prompt::UNLESS_PAY: {
                int decline = n - 1;
                for (int i = 0; i < n; ++i) {
                    if (QString::fromStdString(prompt.options(i).label()).contains("decline", Qt::CaseInsensitive)) {
                        decline = i;
                    }
                }
                if (n > 0) {
                    cmd->add_option(unsigned(decline));
                }
                break;
            }
            default: {
                int lo = int(prompt.min());
                int hi = prompt.max() >= prompt.min() && prompt.max() > 0 ? qMin(int(prompt.max()), n) : n;
                if (prompt.kind() == ServerInfo_Prompt::CONFIRM) {
                    lo = hi = 1;
                }
                lo = qMin(lo, n);
                hi = qMax(lo, qMin(hi, n));
                const int count = coin(35) ? lo : coin(50) ? hi : lo + pickIndex(hi - lo + 1);
                for (int i = 0; i < count; ++i) {
                    cmd->add_option(unsigned(order[i]));
                }
                break;
            }
        }
        return c;
    }

    // ----- sending -------------------------------------------------------------------------------------------------

    int life(int p) const
    {
        Server_Counter *c = players[p]->getCounters().value(Server_Player::LIFE_COUNTER_ID, nullptr);
        return c ? c->getCount() : 0;
    }

    static QString seatName(int p)
    {
        return QString(QChar('A' + p));
    }

    int seatOf(const Server_Player *p) const
    {
        for (int i = 0; i < SEATS; ++i) {
            if (players[i] == p) {
                return i;
            }
        }
        return -1;
    }

    Server_CardZone *zone(int seat, const char *name) const
    {
        return players[seat]->getZones().value(name, nullptr); // null once the player has conceded
    }

    /// Sends one command as @p seat. The response container of the last call stays readable until the next send.
    Response::ResponseCode send(int seat, const GameCommand &command, const QString &note = QString())
    {
        // A card probe plays one card through many commands of its own (undo and redo of mana, every prompt answer): the budget
        // only guards against a loop, so the probe's own bookkeeping commands are not counted and the limits are wider.
        const bool probing = !opt.probeCard.isEmpty();
        const bool ownStep = probing && note.startsWith("probe:");
        const int phaseBudget = probing ? PHASE_BUDGET * 4 : PHASE_BUDGET;
        const int turnBudget = probing ? TURN_BUDGET * 4 : TURN_BUDGET;
        if (!ownStep) {
            ++turnActions;
            ++phaseActions;
        }
        if (phaseActions > phaseBudget) {
            // Say what the bot is stuck on: an unanswerable prompt blocks every later command.
            QString pending;
            const Event_GameStateChanged snap = SimGameAccess::snapshot(game, players[viewerSeat()], true);
            if (snap.has_pending_prompt()) {
                const ServerInfo_Prompt &p = snap.pending_prompt();
                QStringList opts;
                for (int i = 0; i < p.options_size(); ++i) {
                    opts << QString::fromStdString(p.options(i).label());
                }
                pending = QString("; pending prompt %1 kind %2 responder %3 min %4 max %5 text \"%6\" options [%7]")
                              .arg(p.prompt_id())
                              .arg(int(p.kind()))
                              .arg(p.responder_player_id())
                              .arg(p.min())
                              .arg(p.max())
                              .arg(QString::fromStdString(p.text()), opts.join(QLatin1String(" | ")));
            }
            fail("1 hang", QString("more than %1 actions in one phase%2").arg(phaseBudget).arg(pending));
        }
        if (turnActions > turnBudget) {
            fail("1 hang", QString("more than %1 actions in one turn").arg(turnBudget));
        }
        if (recordSteps) {
            recordStep(seat, command);
        }
        delete lastRc;
        lastRc = new ResponseContainer(0);
        GameEventStorage ges;
        lastCode = players[seat]->processGameCommand(command, *lastRc, ges);
        lastRefusalReason.clear();
        for (const GameEventStorageItem *item : ges.getGameEventList()) {
            const GameEvent &ev = item->getGameEvent();
            if (ev.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice &n = ev.GetExtension(Event_GameLogNotice::ext);
                if (n.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED && lastRefusalReason.isEmpty()) {
                    lastRefusalReason = QString::fromStdString(n.reason());
                }
            }
        }
        ges.sendToGame(game);
        commandLog << QString("[t%1 %2 %3] %4 %5 -> code %6")
                          .arg(turnsDone)
                          .arg(seatName(game->getActivePlayer() >= 0 ? game->getActivePlayer() : 0))
                          .arg(game->getActivePhase() >= 0 && game->getActivePhase() <= 10 ? kPhaseNames[game->getActivePhase()] : "?")
                          .arg(seatName(seat), QString::fromStdString(command.ShortDebugString()) + (note.isEmpty() ? "" : "  # " + note) +
                               (lastRefusalReason.isEmpty() ? "" : "  [refused: " + lastRefusalReason + "]"))
                          .arg(int(lastCode));
        if (qEnvironmentVariableIsSet("SIM_TRACE")) {
            std::cerr << commandLog.last().toStdString() << std::endl;
        }
        checkInvariants(false);
        return lastCode;
    }

    /// Passes a step or the turn as a player does: when the server refuses because a trigger waits (#3313), resolves
    /// what waits, moves off the stack what doesn't resolve, and passes again.
    void sendPass(int seat, const GameCommand &pass, const QString &note)
    {
        for (int tries = 0; tries < 8 && !failed; ++tries) {
            if (send(seat, pass, note) == Response::RespOk || game->waitingTriggers().isEmpty()) {
                return;
            }
            phaseActions = 0;
            resolveStack();
            answerPrompts();
            for (int i = 0; i < SEATS && !failed; ++i) {
                QList<int> left;
                for (const Server_Card *card :
                     zone(i, ZoneNames::STACK) ? zone(i, ZoneNames::STACK)->getCards() : QList<Server_Card *>()) {
                    // The last tries skip whatever is still there (a trigger under a spell that doesn't resolve).
                    if (card->isOfferedTrigger() && (refusedStack.contains(card->getId()) || tries >= 6)) {
                        left << card->getId();
                    }
                }
                for (int id : left) {
                    if (zone(i, ZoneNames::STACK)->getCard(id)) {
                        send(i, moveCmd(i, ZoneNames::STACK, ZoneNames::GRAVE, id), "skip the trigger");
                    }
                }
            }
            phaseActions = 0;
        }
    }

    void newPhase(int phase)
    {
        phaseActions = 0;
        int poolBefore[SEATS];
        for (int i = 0; i < SEATS; ++i) {
            poolBefore[i] = poolTotal(i);
        }
        GameCommand c;
        c.MutableExtension(Command_SetActivePhase::ext)->set_phase(phase);
        sendPass(game->getActivePlayer(), c, "phase");
        for (int i = 0; i < SEATS; ++i) {
            result.manaFloatingLost += qMax(0, poolBefore[i] - poolTotal(i)); // what the server emptied at the step change
        }
        checkInvariants(true); // reconnect parity once per phase
        if (adversarial() && !failed) {
            respondWithInstants(game->getActivePlayer(), 0);
        }
    }

    // ----- game setup ----------------------------------------------------------------------------------------------

    QString loadScripts()
    {
        QSet<QString> names;
        for (const DeckFile &d : decks) {
            for (const QString &n : d.counts.keys()) {
                names.insert(n);
            }
        }
        for (const QString &name : names) {
            const QString file = scriptFile(name);
            const QString text = readFile(opt.cards + "/" + file);
            if (text.isEmpty()) {
                return "no script " + file + " in " + opt.cards;
            }
            server.library.addScript(file, text);
            for (const QString &type : gameinv::scriptCounterTypes(text)) {
                if (!exileCounterTypes.contains(type)) {
                    exileCounterTypes << type;
                }
            }
            facts[name] = parseFacts(name, text);
        }
        // The real server indexes <cardsfolder>/../tokenscripts; without it token-making cards probe as "no token script".
        server.library.indexTokens(opt.cards + "/../tokenscripts");
        return {};
    }

    bool startGame()
    {
        for (int i = 0; i < SEATS; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = SEATS,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = true};
        ResponseContainer rc{0};
        game = new Server_Game(config, &room);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < SEATS; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            if (!players[i]) {
                return fail("setup", "could not seat the players");
            }
        }
        for (int i = 0; i < SEATS; ++i) {
            GameCommand select;
            select.MutableExtension(Command_DeckSelect::ext)->set_deck(decks[i].text.toStdString());
            if (send(i, select, "deck select") != Response::RespOk) {
                return fail("setup", QString("Command_DeckSelect refused for seat %1 (code %2)").arg(seatName(i)).arg(int(lastCode)));
            }
        }
        for (int i = 0; i < SEATS; ++i) {
            GameCommand ready;
            ready.MutableExtension(Command_ReadyStart::ext)->set_ready(true);
            if (send(i, ready, "ready") != Response::RespOk) {
                return fail("setup", "Command_ReadyStart refused");
            }
        }
        // The server queues the start on the event loop; there is none here, so run what that slot would run.
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        if (!game->getGameStarted()) {
            return fail("setup", "the game did not start");
        }
        for (int i = 0; i < SEATS; ++i) {
            int n = 0;
            for (Server_CardZone *z : players[i]->getZones()) {
                n += int(z->getCards().size());
            }
            initialCards[i] = n;
            if (n != decks[i].size()) {
                return fail("2 card conservation", QString("seat %1 has %2 cards at start, deck has %3").arg(seatName(i)).arg(n).arg(decks[i].size()));
            }
        }
        for (int i = 0; i < SEATS; ++i) {
            GameCommand keep;
            keep.MutableExtension(Command_KeepHand::ext);
            if (send(i, keep, "keep") != Response::RespOk) {
                return fail("setup", "Command_KeepHand refused");
            }
        }
        // Randomise libraries from the seed, then deal seven.
        for (int i = 0; i < SEATS; ++i) {
            GameCommand shuffle;
            shuffle.MutableExtension(Command_Shuffle::ext)->set_zone_name(ZoneNames::DECK);
            send(i, shuffle, "shuffle");
        }
        for (int i = 0; i < SEATS; ++i) {
            if (zone(i, ZoneNames::HAND)->getCards().isEmpty()) {
                GameCommand draw;
                draw.MutableExtension(Command_DrawCards::ext)->set_number(7);
                send(i, draw, "opening hand");
            }
        }
        if (game->getActivePlayer() < 0) {
            GameCommand next;
            next.MutableExtension(Command_NextTurn::ext);
            send(0, next, "first turn");
        }
        return !failed;
    }

    // ----- single-card probe (--probe-card) -------------------------------------------------------------------------

    bool arrowFromServerList = false; ///< an arrow of this probe was drawn from the server's legal-target list
    QString finding; ///< first soft finding of the probe: "<outcome>|<detail>"

    void probeFinding(const QString &outcome, const QString &detail)
    {
        if (finding.isEmpty()) {
            // A refusal the rules require is a limit of the probe, not a gap: no scenario, no ledger entry.
            const bool limit = outcome == "support_mismatch" && refusalIsByTheRules(detail, arrowFromServerList);
            finding = (limit ? QString("probe_limit") : outcome) + "|" + detail;
            result.findingStep = findingStepFor(result.probeSteps, detail);
        }
    }

    static DeckFile probeDeck(const QString &label, const QMap<QString, int> &counts)
    {
        DeckFile d;
        d.path = label;
        d.counts = counts;
        QString xml = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<cockatrice_deck version=\"1\">\n<deckname>probe</deckname>\n<zone name=\"main\">\n";
        for (auto it = counts.cbegin(); it != counts.cend(); ++it) {
            QString n = it.key();
            n.replace("&", "&amp;").replace("'", "&apos;").replace("\"", "&quot;").replace("<", "&lt;");
            xml += QString("<card number=\"%1\" name=\"%2\"/>\n").arg(it.value()).arg(n);
        }
        d.text = xml + "</zone>\n</cockatrice_deck>\n";
        return d;
    }

    /// First card named @p name in one of @p zones of @p seat, not in @p exclude.
    Server_Card *findNamed(int seat, const QString &name, const QStringList &zones, const QSet<int> &exclude = {}) const
    {
        for (const QString &z : zones) {
            Server_CardZone *zn = zone(seat, z.toLatin1().constData());
            if (!zn) {
                continue;
            }
            for (Server_Card *c : zn->getCards()) {
                if (c->getName() == name && !exclude.contains(c->getId())) {
                    return c;
                }
            }
        }
        return nullptr;
    }

    /// Moves a card from wherever it is (hand or deck) to @p to.
    Server_Card *bring(int seat, const QString &name, const char *to, const QSet<int> &exclude = {})
    {
        Server_Card *c = findNamed(seat, name, {ZoneNames::HAND, ZoneNames::DECK}, exclude);
        if (!c) {
            return nullptr;
        }
        const int id = c->getId();
        const QString fromName = c->getZone() ? c->getZone()->getName() : QString(ZoneNames::HAND);
        Server_CardZone *dest = zone(seat, to);
        if (fromName == QString(to) || !dest) {
            return c;
        }
        QSet<int> before; // a card gets a new id when it changes zone
        for (Server_Card *d : dest->getCards()) {
            before.insert(d->getId());
        }
        // A hidden library names its cards by position, not by id.
        const int ref = fromName == QString(ZoneNames::DECK) ? int(c->getZone()->getCards().indexOf(c)) : id;
        send(seat, moveCmd(seat, fromName.toLatin1().constData(), to, ref), "setup " + name);
        for (Server_Card *d : dest->getCards()) {
            if (!before.contains(d->getId()) && d->getName() == name) {
                return d;
            }
        }
        if (qEnvironmentVariableIsSet("SIM_TRACE")) {
            for (Server_Card *d : dest->getCards()) {
                std::cerr << "bring: dest has " << d->getId() << " " << d->getName().toStdString() << std::endl;
            }
        }
        return nullptr;
    }

    /// Taps sources for @p cost's mana symbols into the pool. False when the seat cannot afford it.
    bool fillPool(int me, const QString &cost, int skipCardId, int &tapped)
    {
        CardFacts f;
        for (const QString &tok : cost.split(' ', Qt::SkipEmptyParts)) {
            bool ok = false;
            const int n = tok.toInt(&ok);
            if (ok) {
                f.generic += n;
            } else if (tok == "X") {
                f.generic += 1; // X = 1
            } else if (tok.size() == 1 && QString("WUBRG").contains(tok[0])) {
                f.colored << tok[0];
            }
        }
        QList<Source> sources;
        for (const Source &s : sourcesOf(me)) {
            if (s.id != skipCardId) {
                sources << s;
            }
        }
        Plan plan;
        if (!planMana(f, sources, plan)) {
            return false;
        }
        for (int i = 0; i < plan.taps.size(); ++i) {
            GameCommand tap;
            auto *t = tap.MutableExtension(Command_TapForMana::ext);
            t->set_card_id(plan.taps[i].id);
            t->set_ability_index(0);
            if (plan.taps[i].produces == "Any" || plan.taps[i].produces.size() > 1) {
                t->add_choice(plan.letters[i].toStdString());
            }
            if (send(me, tap, "tap for " + plan.letters[i]) != Response::RespOk) {
                return false;
            }
            ++tapped;
        }
        return true;
    }

    void runProbe()
    {
        const QString card = opt.probeCard;
        const QStringList basics = {"Plains", "Island", "Swamp", "Mountain", "Forest"};
        QMap<QString, int> a, b, c;
        a[card] += 2;
        a["Grizzly Bears"] += 1; // something of mine for "target creature you control" spells
        const QString probeScript = readFile(opt.cards + "/" + scriptFile(card));
        const bool needsSpell = probeScript.contains("TargetType$ Spell") || probeScript.contains("ValidTgts$ Card.inZoneStack");
        // A counterspell needs a spell to aim at: cast one first and leave it on the stack. A creature spell when the script
        // targets creature spells, else a bolt.
        const bool needsCreatureSpell = needsSpell && QRegularExpression("TargetType\\$ Spell[^\\n]*ValidTgts\\$ [^|\\n]*(?<!non)(Creature|Permanent)|ValidTgts\\$ [^|\\n]*(?<!non)(Creature|Permanent)[^\\n]*TargetType\\$ Spell").match(probeScript).hasMatch();
        const QString precastName = needsCreatureSpell ? "Grizzly Bears" : "Lightning Bolt";
        if (needsSpell) {
            a[precastName] += 1;
        }
        // Targets a script may ask for beyond a creature: an artifact creature with flying, and an instant, a sorcery and a
        // creature in each graveyard (what "target card in a graveyard" scripts need).
        for (QMap<QString, int> *deck : {&a, &b}) {
            (*deck)["Ornithopter"] += 1;
            (*deck)["Lightning Bolt"] += 1;
            (*deck)["Divination"] += 1;
            (*deck)["Grizzly Bears"] += 1;
        }
        b["Grizzly Bears"] += 2;
        for (const QString &n : basics) {
            a[n] += 8;
            b[n] += 4;
            c[n] += 8;
        }
        decks[0] = probeDeck("probe-" + card, a);
        decks[1] = probeDeck("probe-opp", b);
        decks[2] = probeDeck("probe-c", c);
        decks[3] = probeDeck("probe-d", c);
        if (const QString err = loadScripts(); !err.isEmpty()) {
            fail("setup", err);
            return;
        }
        if (!startGame()) {
            return;
        }
        turnActions = 0;
        const CardFacts cf = facts.value(card);
        // Table: four of each basic for A (untapped), two vanilla creatures for B.
        for (const QString &n : basics) {
            for (int k = 0; k < 4 && !failed; ++k) {
                if (!bring(0, n, ZoneNames::TABLE)) {
                    fail("setup", "no basic " + n);
                    return;
                }
            }
        }
        if (!bring(0, "Grizzly Bears", ZoneNames::TABLE)) {
            fail("setup", "no Grizzly Bears for the probing player");
            return;
        }
        for (int seat = 0; seat < 2 && !failed; ++seat) {
            if (!bring(seat, "Ornithopter", ZoneNames::TABLE)) {
                fail("setup", "no Ornithopter");
                return;
            }
            for (const char *g : {"Lightning Bolt", "Divination", "Grizzly Bears"}) {
                if (!bring(seat, g, ZoneNames::GRAVE)) {
                    fail("setup", QString("no %1 for the graveyard").arg(g));
                    return;
                }
            }
        }
        for (int k = 0; k < 2 && !failed; ++k) {
            if (!bring(1, "Grizzly Bears", ZoneNames::TABLE)) {
                fail("setup", "no Grizzly Bears for the opponent");
                return;
            }
        }
        if (failed) {
            return;
        }
        // Support verdict by name.
        int status = Response_CardSupport::NO_SCRIPT;
        {
            GameCommand q;
            q.MutableExtension(Command_QueryCardSupport::ext)->set_card_name(card.toStdString());
            send(0, q, "query support " + card);
            if (auto *re = dynamic_cast<Response_CardSupport *>(lastRc->getResponseExtension())) {
                status = re->status();
            }
        }
        const bool automated = status == Response_CardSupport::AUTOMATED || status == Response_CardSupport::PARTIAL;
        // The card: a second copy on the battlefield (not summoning sick) unless it is a Saga, then one copy in hand. The
        // second goes first: its enters-the-battlefield trigger may discard ("each player discards a card"), and it must
        // not take the copy the probe is about to cast.
        const bool saga = readFile(opt.cards + "/" + scriptFile(card)).contains("Saga");
        Server_Card *second = nullptr;
        // A card with X in its cost has no second copy: put onto the battlefield uncast, its enters-trigger has no X the server can work out.
        if (!saga && !cf.isLand && !cf.isInstant && cf.xCount == 0) {
            second = bring(0, card, ZoneNames::TABLE);
            if (second) {
                second->setSummoningSick(false);
            }
        }
        resolveStack(); // enters-the-battlefield offers of the second copy
        answerPrompts();
        Server_Card *inHand = bring(0, card, ZoneNames::HAND);
        if (!inHand) {
            // The second copy's enters-the-battlefield effect (draw, then discard the hand) can have taken the copy meant for the hand: take it back from the graveyard.
            if (Server_Card *gone = findNamed(0, card, {ZoneNames::GRAVE}, {})) {
                const QSet<int> before = [&]() { QSet<int> ids; for (Server_Card *h : zone(0, ZoneNames::HAND)->getCards()) { ids.insert(h->getId()); } return ids; }();
                send(0, moveCmd(0, ZoneNames::GRAVE, ZoneNames::HAND, gone->getId()), "setup " + card + " back from the graveyard");
                for (Server_Card *h : zone(0, ZoneNames::HAND)->getCards()) {
                    if (!before.contains(h->getId()) && h->getName() == card) {
                        inHand = h;
                    }
                }
            }
        }
        if (!inHand) {
            fail("setup", "card not found in the deck");
            return;
        }
        const int handId = inHand->getId();
        newPhase(MAIN1);
        resolveStack(); // what the step change offered (an upkeep trigger of the second copy): the probe's own cast needs an empty stack
        answerPrompts();
        // The counterspell target is part of the scenario: the bolt starts in hand and its cast is a recorded step.
        Server_Card *bolt = nullptr;
        if (needsSpell && !failed) {
            bolt = bring(0, precastName, ZoneNames::HAND);
            if (!bolt) {
                fail("setup", "no " + precastName + " to precast as the target of " + card);
                return;
            }
        }
        if (failed) {
            return;
        }
        probeCommandsFrom = int(commandLog.size());
        result.probeStart = snapshotStart(card);
        recordSteps = true;
        // A permanent with a counter ABILITY (no spell ability of its own) is cast first: the bolt waits on the stack for its
        // activation, because a sorcery-speed permanent cannot be cast over a spell.
        const bool deferBolt = bolt && !probeScript.contains("A:SP$");
        auto castBolt = [&]() {
        {
                holdOnStack = true;
                const bool boltCast = cast(0, bolt);
                holdOnStack = false;
                if (!boltCast || failed) {
                    if (!failed) {
                        fail("setup", "the precast Lightning Bolt for " + card + " was not cast: " + castWhy);
                    }
                    return false;
                }
                bool onStack = false;
                for (const Server_Card *sc : zone(0, ZoneNames::STACK)->getCards()) {
                    onStack = onStack || sc->getName() == precastName;
                }
                if (!onStack) {
                    fail("setup", "the precast Lightning Bolt for " + card + " is not on the stack");
                    return false;
                }
            }
        return true;
        };
        if (bolt && !deferBolt && !castBolt()) {
            return;
        }
        const int notesBefore = int(notes.size());
        resolveProbeBudget = 2;
        if (!cf.unplayable.isEmpty()) { // a Vanguard, Conspiracy, Stickers... card is never cast from a hand: nothing to resolve
            probeFinding("manual", "not a playable card type (" + cf.unplayable + ")");
            return;
        }
        // Cast (or play) the copy in hand.
        inHand = zone(0, ZoneNames::HAND)->getCard(handId);
        bool played = false;
        if (!inHand) {
            fail("setup", "the card left the hand during setup");
        } else if (cf.isLand) {
            played = send(0, moveCmd(0, ZoneNames::HAND, ZoneNames::TABLE, handId), "play land " + card) == Response::RespOk;
            if (!played) {
                probeFinding(automated ? "support_mismatch" : "manual", "land play refused, code " + QString::number(int(lastCode)));
            }
            resolveStack();
        } else {
            played = cast(0, inHand);
            if (!played && !failed) {
                if (castWhy == "no_script") {
                    probeFinding("manual", "no script");
                } else if (castWhy.startsWith("targets_unsupported")) {
                    probeFinding("manual", "valid targets: " + castWhy.mid(21)); // the server answered "can't tell", with its reason
                } else if (castWhy == "cast_refused" || castWhy == "unpaid") {
                    probeFinding(automated ? "support_mismatch" : "manual",
                                 castWhy + ": " + (result.refusals.isEmpty() ? QString("code %1").arg(int(lastCode)) : result.refusals.last()));
                } else {
                    probeFinding("stall", castWhy + (cf.castable ? "" : " (cost the bot does not plan: X, hybrid or Phyrexian)"));
                }
            }
        }
        answerPrompts();
        for (int i = notesBefore; i < notes.size() && !failed; ++i) {
            if (notes[i].startsWith("RESOLVE_REFUSED")) {
                probeFinding(automated ? "support_mismatch" : "manual", notes[i]);
            }
        }
        if (failed) {
            return;
        }
        // Lore counters on the cast permanent.
        Server_Card *cast = findNamed(0, card, {ZoneNames::TABLE}, second ? QSet<int>{second->getId()} : QSet<int>{}); // a card gets a new id on entering
        if (opt.probeLore > 0 && cast) {
            GameCommand lore;
            auto *lc = lore.MutableExtension(Command_SetCardCounter::ext);
            lc->set_zone(ZoneNames::TABLE);
            lc->set_card_id(cast->getId());
            lc->set_counter_type("lore");
            lc->set_counter_value(opt.probeLore);
            resolveProbeBudget = 2;
            send(0, lore, "set lore " + QString::number(opt.probeLore));
            resolveStack();
            answerPrompts();
        }
        if (deferBolt && !failed && !castBolt()) {
            return;
        }
        // Activate each activated ability once: on the second copy when there is one, else on the cast permanent.
        Server_Card *host = second ? second : cast;
        if (host && !failed) {
            GameCommand q;
            auto *qc = q.MutableExtension(Command_QueryCardSupport::ext);
            qc->set_card_name(card.toStdString());
            qc->set_card_id(unsigned(host->getId()));
            send(0, q, "query abilities " + card);
            QList<Response_CardSupport::Ability> abilities;
            if (auto *re = dynamic_cast<Response_CardSupport *>(lastRc->getResponseExtension())) {
                for (const auto &ab : re->abilities()) {
                    abilities << ab;
                }
            }
            int hostId = host->getId();
            bool activatedAny = false;
            bool loyaltyUsed = false;
            for (const auto &ab : abilities) {
                if (failed) {
                    break;
                }
                // The hang budget guards one ability's activation, not the whole card: a card with many abilities (each undo-probed
                // and re-answered) legitimately sends more than a phase's budget of commands.
                phaseActions = 0;
                turnActions = 0;
                const QString az = QString::fromStdString(ab.zone());
                if (ab.is_mana_ability() || ab.is_cycling() || (!az.isEmpty() && az != "table")) {
                    continue;
                }
                const QString label = QString("ability %1 \"%2\"%3").arg(ab.ability_index()).arg(QString::fromStdString(ab.cost()),
                                                                           ab.ability_key().empty() ? "" : " (granted)");
                const QString scriptLine = ab.ability_key().empty() ? abilityLine(card, QString::fromStdString(ab.cost())) : QString();
                // An ability that says ActivationZone$ without the battlefield (Channel, Cycling-like) is not an on-battlefield ability.
                const QString actZone = lineParam(scriptLine, "ActivationZone");
                if (!actZone.isEmpty() && !actZone.contains("Battlefield", Qt::CaseInsensitive)) {
                    continue;
                }
                host = zone(0, ZoneNames::TABLE)->getCard(hostId);
                if (!host && activatedAny) {
                    // An earlier ability sacrificed this copy: the next one runs on the other copy, if any is left.
                    host = findNamed(0, card, {ZoneNames::TABLE});
                    if (host) {
                        hostId = host->getId();
                        host->setSummoningSick(false);
                    } else {
                        break; // every copy was spent by earlier abilities; not a finding
                    }
                }
                if (!host) {
                    // The card's own enters-the-battlefield trigger (or an earlier ability) moved this copy away: use the other copy, if any.
                    host = findNamed(0, card, {ZoneNames::TABLE});
                    if (!host) {
                        break; // every copy is gone by the card's own doing; not a finding
                    }
                    hostId = host->getId();
                    host->setSummoningSick(false);
                }
                // CR 606.3: one loyalty ability per planeswalker per turn. A fresh copy (out and back in) has not activated yet.
                if (QString::fromStdString(ab.cost()).contains("/LOYALTY>")) {
                    if (loyaltyUsed) {
                        send(0, moveCmd(0, ZoneNames::TABLE, ZoneNames::HAND, hostId), "bounce for a fresh loyalty activation");
                        Server_Card *fresh = bring(0, card, ZoneNames::TABLE);
                        if (!fresh) {
                            break;
                        }
                        fresh->setSummoningSick(false);
                        hostId = fresh->getId();
                        resolveStack();
                        answerPrompts();
                        host = zone(0, ZoneNames::TABLE)->getCard(hostId);
                        if (!host) {
                            break;
                        }
                    }
                    loyaltyUsed = true;
                    // A minus ability the printed loyalty cannot pay is not a server fault: give the walker the loyalty (a recorded step).
                    static const QRegularExpression minus("SubCounter<(\\d+)/LOYALTY>");
                    const QRegularExpressionMatch lm = minus.match(QString::fromStdString(ab.cost()));
                    const int need = lm.hasMatch() ? lm.captured(1).toInt() : 0;
                    Server_Card *walker = zone(0, ZoneNames::TABLE)->getCard(hostId);
                    if (need > 0 && walker && walker->getCounters().value(walker->counterIdForType(QStringLiteral("loyalty")), 0) < need) {
                        GameCommand give;
                        auto *gc = give.MutableExtension(Command_SetCardCounter::ext);
                        gc->set_zone(ZoneNames::TABLE);
                        gc->set_card_id(hostId);
                        gc->set_counter_type("loyalty");
                        gc->set_counter_value(need);
                        send(0, give, "give loyalty " + QString::number(need));
                    }
                }
                // ActivationPhases$: the ability can only be activated in that step (Magus of the Mirror: your upkeep).
                int actPhase = MAIN1;
                {
                    const QString ph = lineParam(scriptLine, "ActivationPhases").section(QRegularExpression("[,>-]"), 0, 0).trimmed();
                    static const QMap<QString, int> phases = {{"Upkeep", 1}, {"Draw", 2}, {"Main1", 3}, {"BeginCombat", 4},
                                                              {"Main2", 9}, {"End of Turn", 10}};
                    actPhase = phases.value(ph, MAIN1);
                }
                // Every path out of this iteration (cannot afford, summoning-sick, refused, break) goes back to main 1.
                const auto restorePhase = qScopeGuard([&]() {
                    if (actPhase != MAIN1) {
                        newPhase(MAIN1);
                    }
                });
                if (actPhase != MAIN1) {
                    newPhase(actPhase);
                    resolveStack();
                    answerPrompts();
                    host = zone(0, ZoneNames::TABLE)->getCard(hostId);
                    if (!host) {
                        break;
                    }
                }
                if (host->getTapped()) {
                    GameCommand untap;
                    auto *cmd = untap.MutableExtension(Command_SetCardAttr::ext);
                    cmd->set_zone(ZoneNames::TABLE);
                    cmd->set_card_id(host->getId());
                    cmd->set_attribute(AttrTapped);
                    cmd->set_attr_value("0");
                    send(0, untap, "untap before " + label);
                }
                int tapped = 0;
                const QString cost = QString::fromStdString(ab.cost());
                bool paid = fillPool(0, cost, host->getId(), tapped);
                if (!paid) {
                    // The cast (and earlier abilities) tapped the lands: a player untaps for the next ability. A recorded step each.
                    QList<QPair<int, QString>> tappedSources; // ids first: an untap can change the zone under the loop
                    for (Server_Card *land : zone(0, ZoneNames::TABLE)->getCards()) {
                        if (land->getTapped() && land->getId() != host->getId() && !facts.value(land->getName()).produces.isEmpty()) {
                            tappedSources << qMakePair(land->getId(), land->getName());
                        }
                    }
                    for (const auto &src : tappedSources) {
                        GameCommand untapLand;
                        auto *uc = untapLand.MutableExtension(Command_SetCardAttr::ext);
                        uc->set_zone(ZoneNames::TABLE);
                        uc->set_card_id(src.first);
                        uc->set_attribute(AttrTapped);
                        uc->set_attr_value("0");
                        send(0, untapLand, "untap " + src.second + " for " + label);
                    }
                    host = zone(0, ZoneNames::TABLE)->getCard(hostId);
                    if (!host) {
                        break;
                    }
                    paid = fillPool(0, cost, host->getId(), tapped);
                }
                if (!paid) {
                    probeFinding("stall", "cannot afford " + label);
                    continue;
                }
                const QStringList costParts = cost.split(' ', Qt::SkipEmptyParts);
                const bool granted = !ab.ability_key().empty();
                // A printed {T}/{Q} stays by hand (the server does not tap it): the probe acts like a player and taps/untaps it
                // itself, when legal (untapped, not summoning-sick). Only a granted ability is expected to be paid by the server.
                const bool hasTap = granted && costParts.contains("T");
                if (!granted && (costParts.contains("T") || costParts.contains("Q"))) {
                    const bool wantTap = costParts.contains("T");
                    if (wantTap && host->getSummoningSick()) {
                        continue; // not legal: summoning-sick without haste (not a finding)
                    }
                    GameCommand hand;
                    auto *hc = hand.MutableExtension(Command_SetCardAttr::ext);
                    hc->set_zone(ZoneNames::TABLE);
                    hc->set_card_id(host->getId());
                    hc->set_attribute(AttrTapped);
                    hc->set_attr_value(wantTap ? "1" : "0");
                    if (!wantTap) {
                        GameCommand pre = hand; // {Q} needs a tapped permanent to begin with
                        pre.MutableExtension(Command_SetCardAttr::ext)->set_attr_value("1");
                        send(0, pre, "tap before " + label);
                    }
                    send(0, hand, QString(wantTap ? "tap " : "untap ") + "by hand for " + label);
                }
                GameCommand act;
                auto *ac = act.MutableExtension(Command_ActivateAbility::ext);
                ac->set_card_id(host->getId());
                if (ab.ability_key().empty()) {
                    ac->set_ability_index(ab.ability_index());
                } else {
                    ac->set_ability_key(ab.ability_key());
                }
                ac->set_pay_cost(true);
                if (cost.contains('X')) {
                    ac->set_x(1);
                }
                resolveProbeBudget = 2;
                const int notesBeforeAb = int(notes.size());
                const int stackBefore = int(zone(0, ZoneNames::STACK)->getCards().size());
                if (send(0, act, "activate " + label) != Response::RespOk) {
                    probeFinding(ab.automated() ? "support_mismatch" : "manual",
                                 label + " refused, code " + QString::number(int(lastCode)) +
                                     (lastRefusalReason.isEmpty() ? "" : ": server: " + lastRefusalReason) +
                                     (ab.reason().empty() ? "" : ": support: " + QString::fromStdString(ab.reason())));
                    for (int i = 0; i < tapped; ++i) {
                        GameCommand undo;
                        undo.MutableExtension(Command_UndoMana::ext);
                        send(0, undo, "undo mana");
                    }
                    continue;
                }
                Server_Card *after = zone(0, ZoneNames::TABLE)->getCard(host->getId());
                if (hasTap && after && !after->getTapped()) {
                    probeFinding("support_mismatch", label + ": the cost {T} was not paid by the server (tap it by hand), though support says " +
                                                         (ab.automated() ? "automated" : "manual"));
                }
                if (int(zone(0, ZoneNames::STACK)->getCards().size()) <= stackBefore) {
                    probeFinding("stall", label + ": accepted but nothing was put on the stack");
                }
                activatedAny = true;
                resolveStack();
                answerPrompts();
                for (int ni = notesBeforeAb; ni < notes.size() && !failed; ++ni) {
                    if (notes[ni].startsWith("RESOLVE_REFUSED")) {
                        probeFinding(ab.automated() ? "support_mismatch" : "manual", notes[ni]);
                    }
                }
            }
        }
        if (failed) {
            return;
        }
        if (!opt.noAttack && cf.isCreature && !failed) {
            probeAttack(card);
        }
        if (failed) {
            return;
        }
        if (automated) {
            probeTriggers(card);
        }
        if (failed) {
            return;
        }
        // Next turn once.
        newPhase(END_STEP);
        discardToSeven(0);
        checkEliminations();
        passTurn();
        checkpoint(true);
    }


    /// What a card's script says about triggers that fire when the card itself attacks.
    struct AttackTrigger
    {
        int kind = 0;       ///< 0 none, 1 conditional (attack anyway, no verdict), 2 unconditional (the server must offer it)
        bool mana = false;  ///< the trigger adds mana (Firebending, or Execute$ an SVar with DB$ Mana)
    };

    /// Detects attack triggers of the card itself: "T:Mode$ Attacks" with ValidCard$ Card.Self, and the keywords that are
    /// attack triggers. Kept small on purpose: Exalted (attacks alone, another creature's), Raid (not a trigger), Afflict
    /// (fires when blocked), Training and Mentor (need a second attacker with other power) are not in it, nor are
    /// Dethrone and Provoke. Triggers carrying a condition (a Present/CheckSVar clause, "attacks alone", a defender
    /// restriction, a Card.Self+filter) still get the attack but give no "not offered" verdict.
    static AttackTrigger attackTriggerOf(const QString &script)
    {
        static const QRegularExpression conditional(
            "\\b(IsPresent|Present\\w*|CheckSVar|Condition\\w*|Alone|Attacked\\w*|ValidDefender|Defender\\w*|NumAttackers|"
            "Metalcraft|Threshold|Delirium|Revolt|OpponentTurn|PlayerTurn|DayTime|Phase|TriggerPhases|Secondary|Unless\\w*)\\$");
        static const QRegularExpression keyword("^K:(Firebending|Annihilator|Battle cry|Myriad|Melee)\\b");
        AttackTrigger t;
        QStringList lines = script.split('\n');
        for (QString line : lines) {
            line = line.trimmed();
            if (line == "ALTERNATE") {
                break; // the other face is not the one on the battlefield
            }
            if (keyword.match(line).hasMatch()) {
                t.kind = 2;
                t.mana = t.mana || line.startsWith("K:Firebending");
                continue;
            }
            if (!line.startsWith("T:")) {
                continue;
            }
            const QString body = line.mid(2);
            if (lineParam(body, "Mode") != "Attacks") {
                continue;
            }
            const QStringList valid = lineParam(body, "ValidCard").split(',');
            if (!valid.contains("Card.Self") && !valid.contains("Creature.Self")) {
                continue;
            }
            const QString zones = lineParam(body, "TriggerZones");
            if (!zones.isEmpty() && !zones.contains("Battlefield")) {
                continue;
            }
            const bool plain = valid.size() == 1 && !body.contains(conditional);
            t.kind = qMax(t.kind, plain ? 2 : 1);
            const QString exec = lineParam(body, "Execute");
            for (const QString &l : lines) {
                if (!exec.isEmpty() && l.startsWith("SVar:" + exec + ":")) {
                    t.mana = t.mana || l.contains("DB$ Mana");
                }
            }
        }
        return t;
    }

    int stackTotal() const
    {
        int n = 0;
        for (int i = 0; i < SEATS; ++i) {
            n += zone(i, ZoneNames::STACK) ? int(zone(i, ZoneNames::STACK)->getCards().size()) : 0;
        }
        return n;
    }

    /// Attacks the opponent with the probed card (when its script has an attack trigger), resolves what the server offers,
    /// undo/redo-probes each resolve, and carries on through blockers, combat damage and end of combat.
    void probeAttack(const QString &card)
    {
        const QString script = readFile(opt.cards + "/" + scriptFile(card));
        const AttackTrigger trig = attackTriggerOf(script);
        if (trig.kind == 0 || game->getActivePlayer() != 0 || players[1]->getConceded()) {
            return;
        }
        Server_Card *atk = nullptr;
        for (Server_Card *c : zone(0, ZoneNames::TABLE)->getCards()) {
            if (c->getName() == card && (!atk || (atk->getTapped() && !c->getTapped()))) {
                atk = c;
            }
        }
        if (!atk) {
            return; // an earlier ability spent every copy
        }
        const int atkId = atk->getId();
        const auto setAttr = [&](CardAttribute attr, const char *value, const QString &what) {
            GameCommand c;
            auto *cmd = c.MutableExtension(Command_SetCardAttr::ext);
            cmd->set_zone(ZoneNames::TABLE);
            cmd->set_card_id(atkId);
            cmd->set_attribute(attr);
            cmd->set_attr_value(value);
            return send(0, c, what) == Response::RespOk;
        };
        if (atk->getTapped()) {
            setAttr(AttrTapped, "0", "untap " + card + " to attack");
        }
        if (atk->getSummoningSick() && !setAttr(AttrSummoningSick, "0", "ready " + card + " to attack")) {
            atk->setSummoningSick(false);
        }
        ++result.probesAttack;
        attackSoft = true;
        const auto softOff = qScopeGuard([&]() { attackSoft = false; });
        resolveProbeBudget = 2;
        phaseActions = 0;
        turnActions = 0;
        newPhase(DECLARE_ATTACKERS);
        resolveStack();
        answerPrompts();
        if (failed) {
            return;
        }
        const int stackBefore = stackTotal();
        const int poolBefore = poolTotal(0);
        GameCommand declare;
        auto *dc = declare.MutableExtension(Command_DeclareAttacker::ext);
        dc->set_card_id(atkId);
        dc->set_defender_player_id(players[1]->getPlayerId());
        dc->set_defender_card_id(-1);
        if (send(0, declare, "attack with " + card) != Response::RespOk) {
            if (!script.contains("K:Defender") && !script.contains("CantAttack")) {
                probeFinding("support_mismatch", "attack refused, code " + QString::number(int(lastCode)) +
                                                     (lastRefusalReason.isEmpty() ? QString() : ": " + lastRefusalReason));
            }
            return;
        }
        ++result.attacks;
        bool offered = stackTotal() > stackBefore;
        GameCommand confirm;
        auto *cc = confirm.MutableExtension(Command_ConfirmCombat::ext);
        cc->set_step(Command_ConfirmCombat::ATTACKERS);
        cc->set_unconfirm(false);
        send(0, confirm, "confirm attackers");
        offered = offered || stackTotal() > stackBefore;
        if (!offered && trig.kind == 2 && !failed) {
            probeFinding("support_mismatch", "attack trigger not offered");
        }
        resolveStack();
        answerPrompts();
        if (qEnvironmentVariableIsSet("SIM_TRACE")) {
            std::cerr << "attack probe " << card.toStdString() << ": offered=" << offered << " pool " << poolBefore << " -> "
                      << poolTotal(0) << std::endl;
        }
        if (offered && trig.mana && trig.kind == 2 && opt.policy == "normal" && !failed && poolTotal(0) <= poolBefore) {
            probeFinding("support_mismatch", "attack trigger resolved but no mana was added");
        }
        if (failed) {
            return;
        }
        newPhase(DECLARE_BLOCKERS);
        resolveStack();
        GameCommand blocks;
        auto *bc = blocks.MutableExtension(Command_ConfirmCombat::ext);
        bc->set_step(Command_ConfirmCombat::BLOCKERS);
        bc->set_unconfirm(false);
        send(1, blocks, "no blocks");
        newPhase(COMBAT_DAMAGE);
        GameCommand damage;
        damage.MutableExtension(Command_DealCombatDamage::ext);
        const bool probe = sampleProbe();
        Dump pre;
        const quint64 rngBefore = seededRng.calls;
        const int promptsBefore = promptsAnswered;
        if (probe) {
            pre = dumpState();
        }
        if (send(0, damage, "combat damage") == Response::RespOk && probe) {
            probeResolve(0, damage, "combat damage", pre, rngBefore, promptsBefore, true);
        }
        answerPrompts();
        resolveStack();
        newPhase(8); // end of combat
        resolveStack();
        answerPrompts();
        checkEliminations();
    }

    // ----- trigger exercise (probeTriggers) -------------------------------------------------------------------------

    QString watchName; ///< probeTriggers: a stack item carrying this name is a trigger of the probed card
    bool watchSeen = false;

    /// Marks watchSeen when any stack holds an item named like the probed card (its trigger, offered or stacked).
    void noteWatchedItems()
    {
        if (watchName.isEmpty() || watchSeen) {
            return;
        }
        for (int i = 0; i < SEATS; ++i) {
            const Server_CardZone *z = zone(i, ZoneNames::STACK);
            for (const Server_Card *c : z ? z->getCards() : QList<Server_Card *>()) {
                watchSeen = watchSeen || c->getName() == watchName;
            }
        }
    }

    /// One way of causing an event: who it happens to, what it is, and the commands that cause it.
    struct EventVariant
    {
        QString label;
        int seat = 0; ///< the player (or controller) the event happens to
        bool token = false;
        bool creature = true;
        bool spellInstant = false; ///< SpellCast: a Lightning Bolt (else a Grizzly Bears)
        std::function<bool()> run; ///< false: the event could not be caused (skip, not a finding)
    };

    /// Does the Valid filter @p filter accept @p v? -1: the filter uses a part this probe cannot judge (skip the
    /// trigger).
    static int filterAccepts(const QString &filter, const EventVariant &v, bool spell)
    {
        if (filter.isEmpty()) {
            return 1;
        }
        bool unknown = false;
        for (const QString &alt : filter.split(',')) {
            bool ok = true;
            for (const QString &part : alt.split(QRegularExpression("[.+]"), Qt::SkipEmptyParts)) {
                if (part == "Card" || part == "Any" || part == "Permanent" || part == "Other" || part == "Spell" ||
                    part == "Player") {
                    continue;
                }
                if (part == "Creature") {
                    ok = ok && (spell ? !v.spellInstant : v.creature);
                } else if (part == "Sorcery") {
                    ok = false; // the probe casts no sorcery
                } else if (part == "Instant") {
                    ok = ok && spell && v.spellInstant;
                } else if (part == "nonCreature") {
                    ok = ok && (spell ? v.spellInstant : !v.creature);
                } else if (part == "YouCtrl" || part == "You") {
                    ok = ok && v.seat == 0;
                } else if (part == "OppCtrl" || part == "Opponent" || part == "OppOwn") {
                    ok = ok && v.seat != 0;
                } else if (part == "Token" || part == "token") {
                    ok = ok && v.token;
                } else if (part == "nonToken" || part == "nontoken") {
                    ok = ok && !v.token;
                } else {
                    unknown = true; // Self, a subtype, a colour, a cmc comparison...
                }
            }
            if (ok && !unknown) {
                return 1;
            }
        }
        return unknown ? -1 : 0;
    }

    static int phaseOfName(const QString &n)
    {
        static const QMap<QString, int> m = {{"Untap", 0},        {"Upkeep", 1},      {"Draw", 2},
                                             {"Main1", 3},        {"BeginCombat", 4}, {"Main2", 9},
                                             {"End of Turn", 10}, {"EndOfTurn", 10},  {"EndCombat", 8}};
        return m.value(n.trimmed(), -1);
    }

    void untapLands(int seat)
    {
        static const QStringList basics = {"Plains", "Island", "Swamp", "Mountain", "Forest"};
        QList<int> ids; // the zone changes under the commands: take the ids first
        for (const Server_Card *c : zone(seat, ZoneNames::TABLE)->getCards()) {
            if (c->getTapped() && basics.contains(c->getName())) {
                ids << c->getId();
            }
        }
        for (int id : ids) {
            GameCommand g;
            auto *cmd = g.MutableExtension(Command_SetCardAttr::ext);
            cmd->set_zone(ZoneNames::TABLE);
            cmd->set_card_id(id);
            cmd->set_attribute(AttrTapped);
            cmd->set_attr_value("0");
            send(seat, g, "untap for the trigger probe");
        }
    }

    bool makeTokens(int seat, int count)
    {
        GameCommand g;
        auto *cmd = g.MutableExtension(Command_CreateToken::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_name("Soldier");
        cmd->set_color("w");
        cmd->set_pt("1/1");
        cmd->set_types("Token Creature Soldier");
        cmd->set_destroy_on_zone_change(true);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->set_count(count);
        return send(seat, g, "create token") == Response::RespOk;
    }

    void giveRedGreenLands(int seat)
    {
        if (seat != 0) {
            for (const char *n : {"Mountain", "Forest"}) {
                for (int k = 0; k < 2; ++k) {
                    bring(seat, n, ZoneNames::TABLE);
                }
            }
        }
        untapLands(seat);
    }

    /// A copy of @p name in @p seat's hand: from the hand or library, else back from the graveyard (the probe's setup
    /// parked one there).
    Server_Card *fetchToHand(int seat, const QString &name)
    {
        if (Server_Card *c = bring(seat, name, ZoneNames::HAND)) {
            return c;
        }
        Server_Card *g = findNamed(seat, name, {ZoneNames::GRAVE});
        if (!g || send(seat, moveCmd(seat, ZoneNames::GRAVE, ZoneNames::HAND, g->getId()), "fetch " + name) !=
                      Response::RespOk) {
            return nullptr;
        }
        return findNamed(seat, name, {ZoneNames::HAND});
    }

    bool enterCreature(int seat)
    {
        giveRedGreenLands(seat);
        Server_Card *b = fetchToHand(seat, "Grizzly Bears");
        return b && cast(seat, b);
    }

    bool castBoltFor(int seat)
    {
        giveRedGreenLands(seat);
        Server_Card *b = fetchToHand(seat, "Lightning Bolt");
        return b && cast(seat, b);
    }

    bool killBears(int seat)
    {
        Server_Card *b = findNamed(seat, "Grizzly Bears", {ZoneNames::TABLE});
        return b && send(seat, moveCmd(seat, ZoneNames::TABLE, ZoneNames::GRAVE, b->getId()), "kill Grizzly Bears") ==
                        Response::RespOk;
    }

    /// Runs @p v and reports whether the probed card's trigger showed up. @p ran is false when the event could not be
    /// caused.
    bool tryVariant(const QString &card, const EventVariant &v, bool *ran)
    {
        resolveStack();
        answerPrompts();
        if (failed) {
            return false;
        }
        watchName = card;
        watchSeen = false;
        const auto off = qScopeGuard([&]() { watchName.clear(); });
        resolveProbeBudget =
            0; // the trigger events are not undo-probed: the undo probe belongs to the card's own resolves
        *ran = v.run();
        noteWatchedItems();
        resolveStack();
        answerPrompts();
        noteWatchedItems();
        return watchSeen;
    }

    /// Causes events matching each trigger line of the probed card and checks the server offers or stacks its trigger.
    void probeTriggers(const QString &card)
    {
        const QString script = readFile(opt.cards + "/" + scriptFile(card));
        if (script.isEmpty() || game->getActivePlayer() != 0 || players[1]->getConceded()) {
            return;
        }
        QSet<QString> seenModes;
        QStringList lines, phaseLines; // Phase triggers last: they may pass whole turns
        for (QString line : script.split('\n')) {
            line = line.trimmed();
            if (line == "ALTERNATE") {
                break;
            }
            if (line.startsWith("T:")) {
                (lineParam(line.mid(2), "Mode") == "Phase" ? phaseLines : lines) << line;
            }
        }
        lines << phaseLines;
        for (const QString &line : lines) {
            if (failed) {
                break;
            }
            const QString body = line.mid(2);
            const QString mode = lineParam(body, "Mode");
            const QString zones = lineParam(body, "TriggerZones");
            if (!zones.isEmpty() && !zones.contains("Battlefield")) {
                continue; // a trigger of the graveyard, hand, command zone: not one the card has in play
            }
            const QString key = mode + "|" + body;
            if (seenModes.contains(key)) {
                continue;
            }
            seenModes.insert(key);
            if (!findNamed(0, card, {ZoneNames::TABLE})) {
                result.triggersUnexercised << "unexercised " + mode + " (probed card left the battlefield)";
                continue;
            }
            // Parameters the probe can honour; anything else that narrows the trigger makes it a skip.
            static const QStringList judged = {
                "Mode",   "ValidCard",   "ValidCards", "ValidPlayer", "ValidActivatingPlayer",
                "Origin", "Destination", "Phase"};
            QStringList narrowing;
            for (const QString &part : body.split('|')) {
                const QString k = part.trimmed().section("$", 0, 0).trimmed();
                if (k.isEmpty() || judged.contains(k)) {
                    continue;
                }
                static const QRegularExpression narrows(
                    "^(IsPresent\\w*|Present\\w*|CheckSVar\\w*|Condition\\w*|Metalcraft|Threshold|Delirium|Revolt|"
                    "DayTime|Unless\\w*|"
                    "Alone|FirstTime|NotFirstTime|ActivationNumber|NumberTurnActivations|ValidSource|ValidTarget|"
                    "ValidCause|ValidDefender|Attacked\\w*|Relative\\w*|Secondary|OnlyDuringYourTurn|PlayerTurn|"
                    "OpponentTurn|"
                    "TurnCount|LifeTotal\\w*|ValidAmount|CounterType|Amount\\w*|Static\\w*|NoResolvingCheck|Cycle\\w*|"
                    "FirstCombat|Zone\\w*|Spell\\w*|Cause\\w*|CastSA\\w*|Number\\w*|Check\\w*|Max\\w*|Min\\w*|"
                    "Result\\w*|Defined\\w*)$");
                if (narrows.match(k).hasMatch()) {
                    narrowing << k;
                }
            }
            const QString shortDesc =
                QString("%1 %2")
                    .arg(mode, lineParam(body, "ValidCard") + lineParam(body, "ValidCards") +
                                   lineParam(body, "ValidPlayer") + lineParam(body, "ValidActivatingPlayer") +
                                   lineParam(body, "Phase"))
                    .trimmed();
            if (!narrowing.isEmpty()) {
                result.triggersUnexercised << "unexercised " + mode + ": conditional (" + narrowing.join(",") + ")";
                continue;
            }
            const QString validCard = lineParam(body, "ValidCard") + lineParam(body, "ValidCards");
            const QString validPlayer = lineParam(body, "ValidPlayer") + lineParam(body, "ValidActivatingPlayer");
            const QString origin = lineParam(body, "Origin");
            const QString dest = lineParam(body, "Destination");

            QList<EventVariant> variants;
            bool cardFilter = true; // validCard applies to the variant (token/creature/controller)
            bool spell = false;
            const auto addEnter = [&](bool wantToken) {
                for (int seat : {0, 1}) {
                    EventVariant v;
                    v.seat = seat;
                    v.token = wantToken;
                    v.label =
                        QString("%1 %2 enters").arg(seat ? "opponent's" : "own", wantToken ? "token" : "Grizzly Bears");
                    v.run = [this, seat, wantToken]() { return wantToken ? makeTokens(seat, 1) : enterCreature(seat); };
                    variants << v;
                }
                for (int seat : {0, 1}) {
                    EventVariant v;
                    v.seat = seat;
                    v.token = wantToken;
                    v.label = QString("two %1 at once for %2")
                                  .arg(wantToken ? "tokens" : "creatures", seat ? "the opponent" : "you");
                    if (!wantToken) {
                        continue;
                    }
                    v.run = [this, seat]() { return makeTokens(seat, 2); };
                    variants << v;
                }
            };
            const auto addPlayer = [&](const QString &what, std::function<bool(int)> fn) {
                for (int seat : {0, 1}) {
                    EventVariant v;
                    v.seat = seat;
                    v.creature = false;
                    v.label = QString("%1 for %2").arg(what, seat ? "the opponent" : "you");
                    v.run = [fn, seat]() { return fn(seat); };
                    variants << v;
                }
            };
            if (mode == "ChangesZone" || mode == "ChangesZoneAll") {
                if (dest == "Battlefield" &&
                    (origin.isEmpty() || origin == "Any" || origin == "Stack" || origin == "Hand")) {
                    addEnter(false);
                    addEnter(true);
                } else if (origin == "Battlefield" && dest == "Graveyard") {
                    for (int seat : {0, 1}) {
                        EventVariant v;
                        v.seat = seat;
                        v.label = QString("%1 Grizzly Bears dies").arg(seat ? "opponent's" : "own");
                        v.run = [this, seat]() { return killBears(seat); };
                        variants << v;
                    }
                } else {
                    result.triggersUnexercised << "unexercised " + mode + ": Origin " + origin + " Destination " + dest;
                    continue;
                }
            } else if (mode == "TokenCreated") {
                addEnter(true);
            } else if (mode == "SpellCast") {
                spell = true;
                for (int seat : {0, 1}) {
                    for (bool inst : {true, false}) {
                        EventVariant v;
                        v.seat = seat;
                        v.spellInstant = inst;
                        v.label = QString("%1 casts %2")
                                      .arg(seat ? "the opponent" : "you", inst ? "Lightning Bolt" : "Grizzly Bears");
                        v.run = [this, seat, inst]() { return inst ? castBoltFor(seat) : enterCreature(seat); };
                        variants << v;
                    }
                }
            } else if (mode == "Phase") {
                const QStringList phases = lineParam(body, "Phase").split(',');
                int ph = -1;
                for (const QString &p : phases) {
                    ph = ph < 0 ? phaseOfName(p) : ph;
                }
                if (ph < 0 || validPlayer.contains("Opponent") || validPlayer.contains("Player.Other")) {
                    result.triggersUnexercised << "unexercised Phase " + lineParam(body, "Phase") +
                                                      ": the step is not on the probing player's turn";
                    continue;
                }
                EventVariant v;
                v.seat = 0;
                v.creature = false;
                v.label = "your " + lineParam(body, "Phase");
                v.run = [this, ph]() {
                    // Each step is offered once per turn: one already passed this turn comes round again on the next
                    // turn of the probing player, after the other seats' turns.
                    if (ph <= game->getActivePhase()) {
                        for (int k = 0; k < SEATS && !failed; ++k) {
                            passTurn();
                            resolveStack();
                            if (game->getActivePlayer() == 0) {
                                break;
                            }
                        }
                        if (game->getActivePlayer() != 0) {
                            return false;
                        }
                    }
                    newPhase(ph);
                    return true;
                };
                variants << v;
                cardFilter = false;
            } else if (mode == "Drawn") {
                addPlayer("draws a card", [this](int seat) {
                    GameCommand g;
                    g.MutableExtension(Command_DrawCards::ext)->set_number(1);
                    return send(seat, g, "draw for the trigger probe") == Response::RespOk;
                });
            } else if (mode == "LifeGained" || mode == "LifeLost") {
                const int delta = mode == "LifeGained" ? 1 : -1;
                addPlayer(mode == "LifeGained" ? "gains life" : "loses life", [this, delta](int seat) {
                    GameCommand g;
                    auto *cmd = g.MutableExtension(Command_SetCounter::ext);
                    cmd->set_counter_id(0);
                    cmd->set_value(life(seat) + delta);
                    return send(seat, g, "set life for the trigger probe") == Response::RespOk;
                });
            } else if (mode == "DamageDone" || mode == "DamageDoneOnce") {
                addPlayer("Lightning Bolt is cast", [this](int seat) { return castBoltFor(seat); });
            } else if (mode == "CounterAdded" || mode == "CounterAddedOnce") {
                for (bool onSelf : {true, false}) {
                    EventVariant v;
                    v.seat = 0;
                    v.label = onSelf ? "a +1/+1 counter on the probed card" : "a +1/+1 counter on Grizzly Bears";
                    v.run = [this, card, onSelf]() {
                        Server_Card *t = findNamed(0, onSelf ? card : QString("Grizzly Bears"), {ZoneNames::TABLE});
                        if (!t) {
                            return false;
                        }
                        GameCommand g;
                        auto *cmd = g.MutableExtension(Command_SetCardCounter::ext);
                        cmd->set_zone(ZoneNames::TABLE);
                        cmd->set_card_id(t->getId());
                        cmd->set_counter_type("+1/+1");
                        cmd->set_counter_value(t->getCounters().value(t->counterIdForType(QStringLiteral("+1/+1")), 0) +
                                               1);
                        return send(0, g, "counter for the trigger probe") == Response::RespOk;
                    };
                    variants << v;
                }
            } else {
                result.triggersUnexercised << "unexercised " + mode;
                continue;
            }
            // Variants the Valid filters accept; a filter the probe cannot judge skips the trigger.
            QList<EventVariant> usable;
            bool judgeable = true;
            for (const EventVariant &v : variants) {
                const int c = cardFilter && mode != "SpellCast" ? filterAccepts(validCard, v, false) : 1;
                const int s = mode == "SpellCast" ? filterAccepts(validCard, v, true) : 1;
                const int p = filterAccepts(validPlayer, v, false);
                if (c < 0 || s < 0 || p < 0) {
                    judgeable = false;
                    break;
                }
                if (c && s && p) {
                    usable << v;
                }
            }
            Q_UNUSED(spell);
            if (!judgeable || usable.isEmpty()) {
                result.triggersUnexercised
                    << "unexercised " + shortDesc +
                           (judgeable ? ": no variant passes the filter" : ": filter the probe cannot judge");
                continue;
            }
            bool fired = false;
            bool anyRan = false;
            for (const EventVariant &v : usable) {
                bool ran = false;
                const bool seen = tryVariant(card, v, &ran);
                anyRan = anyRan || ran;
                if (failed) {
                    return;
                }
                if (ran && seen) {
                    fired = true;
                    result.triggersFired << mode;
                    break;
                }
            }
            if (!fired && anyRan) {
                const QString detail = QString("%1: not offered after %2").arg(shortDesc, usable.last().label);
                result.triggersSilent << detail;
                probeFinding("trigger_silent", detail);
            } else if (!fired) {
                result.triggersUnexercised << "unexercised " + shortDesc + ": no event could be caused";
            }
            if (qEnvironmentVariableIsSet("SIM_TRACE")) {
                std::cerr << "trigger probe " << card.toStdString() << " " << shortDesc.toStdString()
                          << ": fired=" << fired << std::endl;
            }
        }
    }

    // ----- scenario recording (--emit-scenario) ---------------------------------------------------------------------

    bool recordSteps = false;

    static QString scenarioZone(const QString &z)
    {
        static const QMap<QString, QString> m = {{"table", "battlefield"}, {"grave", "graveyard"}, {"rfg", "exile"},
                                                 {"hand", "hand"},         {"stack", "stack"},    {"command", "command"}, {"deck", "library"}};
        return m.value(z);
    }

    /// "Name" or "Name#k" (the k-th copy in that zone, in zone order): how a scenario file names a card. Empty if absent.
    QString refOf(int seat, const QString &zoneName, int cardId) const
    {
        const Server_CardZone *z = seat >= 0 ? players[seat]->getZones().value(zoneName, nullptr) : nullptr;
        if (!z) {
            return {};
        }
        QString name;
        int nth = 0;
        for (const Server_Card *c : z->getCards()) {
            if (c->getId() == cardId) {
                nth = 0;
                name = c->getName();
                for (const Server_Card *d : z->getCards()) {
                    if (d == c) {
                        break;
                    }
                    nth += d->getName() == name ? 1 : 0;
                }
                break;
            }
        }
        return name.isEmpty() ? QString() : (nth ? name + "#" + QString::number(nth + 1) : name);
    }

    /// The start state as scenario setup: both seats' hand, battlefield, graveyard, exile (ephemeral cards skipped).
    QJsonObject snapshotStart(const QString &card) const
    {
        static const QStringList basics = {"Plains", "Island", "Swamp", "Mountain", "Forest"};
        QSet<QString> names{card, "Grizzly Bears"};
        QJsonObject setup;
        setup["active"] = seatName(game->getActivePlayer() >= 0 ? game->getActivePlayer() : 0);
        setup["phase"] = "main1";
        for (int i = 0; i < 2; ++i) {
            QJsonObject mine;
            for (const char *zn : {ZoneNames::HAND, ZoneNames::TABLE, ZoneNames::GRAVE, ZoneNames::EXILE}) {
                const Server_CardZone *z = players[i]->getZones().value(zn, nullptr);
                QJsonArray list;
                for (const Server_Card *c : z ? z->getCards() : QList<Server_Card *>()) {
                    if (ephemeral(c)) {
                        continue;
                    }
                    names.insert(c->getName());
                    const bool ready = QString(zn) == ZoneNames::TABLE && !c->getSummoningSick() && !basics.contains(c->getName());
                    if (c->getTapped() || ready) {
                        QJsonObject o{{"name", c->getName()}};
                        if (c->getTapped()) {
                            o["tapped"] = true;
                        }
                        if (ready) {
                            o["ready"] = true;
                        }
                        list << o;
                    } else {
                        list << c->getName();
                    }
                }
                if (!list.isEmpty()) {
                    mine[scenarioZone(zn)] = list;
                }
            }
            {
                // the top of the library decides what a reveal-until effect finds (Spellshift): keep its order
                const Server_CardZone *lib = players[i]->getZones().value(ZoneNames::DECK, nullptr);
                QJsonArray top;
                for (const Server_Card *c : lib ? lib->getCards().mid(0, 12) : QList<Server_Card *>()) {
                    names.insert(c->getName());
                    top << c->getName();
                }
                if (!top.isEmpty()) {
                    mine["library_top"] = top;
                }
            }
            setup[seatName(i)] = mine;
        }
        QJsonArray cards;
        for (const QString &n : QStringList(names.begin(), names.end())) {
            cards << n;
        }
        return {{"cards", cards}, {"setup", setup}};
    }

    /// Translates a command the probe is about to send into a scenario step; those with no verb are listed as skipped.
    void recordStep(int seat, const GameCommand &c)
    {
        const QString debug = QString::fromStdString(c.ShortDebugString());
        if (debug.contains("[Command_Query")) {
            return;
        }
        if (seat > 1) {
            result.probeTruncated = true;
            recordSteps = false;
            return;
        }
        const QString zoneTable = ZoneNames::TABLE;
        QJsonObject s;
        if (seat == 1) {
            s["by"] = "B";
        }
        auto skip = [&]() { result.probeSkipped << debug.section("]", 0, 0).mid(1) + ": " + debug.left(100); };
        auto seatOfPid = [&](int pid) { return seatByPlayerId(pid); };
        if (c.HasExtension(Command_MoveCard::ext)) {
            const auto &m = c.GetExtension(Command_MoveCard::ext);
            const QString from = QString::fromStdString(m.start_zone());
            const QString to = QString::fromStdString(m.target_zone());
            const int mine = players[seat]->getPlayerId();
            if (m.cards_to_move().card_size() != 1 || scenarioZone(from).isEmpty() || scenarioZone(to).isEmpty() ||
                m.target_player_id() != mine || m.start_player_id() != mine) {
                return skip();
            }
            const auto &item = m.cards_to_move().card(0);
            int fromId = item.card_id();
            if (from == ZoneNames::DECK) { // a hidden library names its cards by position
                const QList<Server_Card *> lib = zone(seat, ZoneNames::DECK)->getCards();
                fromId = fromId >= 0 && fromId < lib.size() ? lib.at(fromId)->getId() : -1;
            }
            const QString ref = refOf(seat, from, fromId);
            if (ref.isEmpty()) {
                return skip();
            }
            s["do"] = "move";
            s["card"] = ref;
            s["from"] = scenarioZone(from);
            s["to"] = scenarioZone(to);
            if (item.has_active_face()) {
                s["face"] = QString::fromStdString(item.active_face());
            }
            if (item.face_down()) {
                s["face_down"] = true;
            }
        } else if (c.HasExtension(Command_ResolveCard::ext)) {
            const int id = c.GetExtension(Command_ResolveCard::ext).card_id();
            const Server_Card *card = zone(seat, ZoneNames::STACK)->getCard(id);
            const QString ref = refOf(seat, ZoneNames::STACK, id);
            if (!card || ref.isEmpty()) {
                return skip();
            }
            if (card->isOfferedTrigger()) {
                s["do"] = "resolve_offer";
                s["source"] = card->getName();
            } else {
                s["do"] = "resolve";
                s["card"] = ref;
            }
        } else if (c.HasExtension(Command_UndoResolve::ext) || c.HasExtension(Command_UndoMana::ext)) {
            s["do"] = "undo";
            s["what"] = c.HasExtension(Command_UndoMana::ext) ? "mana" : "resolve";
        } else if (c.HasExtension(Command_RewindVote::ext)) {
            const auto v = c.GetExtension(Command_RewindVote::ext).vote();
            s["do"] = "vote";
            s["vote"] = v == Command_RewindVote::DENY ? "deny" : v == Command_RewindVote::WITHDRAW ? "withdraw" : "approve";
        } else if (c.HasExtension(Command_TapForMana::ext)) {
            const auto &t = c.GetExtension(Command_TapForMana::ext);
            const QString ref = refOf(seat, ZoneNames::TABLE, t.card_id());
            if (ref.isEmpty()) {
                return skip();
            }
            s["do"] = "tap_for_mana";
            s["card"] = ref;
            s["index"] = int(t.ability_index());
            QJsonArray choice;
            for (const auto &ch : t.choice()) {
                choice << QString::fromStdString(ch);
            }
            if (!choice.isEmpty()) {
                s["choice"] = choice;
            }
        } else if (c.HasExtension(Command_PayCost::ext)) {
            const auto &pc = c.GetExtension(Command_PayCost::ext);
            const QString from = pc.has_zone() ? QString::fromStdString(pc.zone()) : QString(ZoneNames::STACK);
            const QString ref = refOf(seat, from, pc.card_id());
            if (ref.isEmpty() || pc.sources_size() > 0 || pc.has_life() || pc.kicks() || pc.buyback() || pc.alt_cost() || pc.force()) {
                return skip();
            }
            s["do"] = "pay_cost";
            s["card"] = ref;
            s["from"] = scenarioZone(from);
            if (pc.preview()) {
                s["preview"] = true;
            }
            if (pc.has_x()) {
                s["x"] = int(pc.x());
            }
            if (pc.has_payment()) {
                const auto &pay = pc.payment();
                QJsonObject o;
                const std::pair<const char *, int> amounts[] = {{"w", pay.w()}, {"u", pay.u()}, {"b", pay.b()},
                                                                {"r", pay.r()}, {"g", pay.g()}, {"c", pay.c()}};
                for (const auto &a : amounts) {
                    if (a.second) {
                        o[a.first] = a.second;
                    }
                }
                s["payment"] = o;
            }
        } else if (c.HasExtension(Command_ActivateAbility::ext)) {
            const auto &a = c.GetExtension(Command_ActivateAbility::ext);
            const QString ref = refOf(seat, ZoneNames::TABLE, a.card_id());
            if (ref.isEmpty() || a.unearth() || a.cast_prepared() || a.cycle()) {
                return skip();
            }
            s["do"] = "activate";
            s["card"] = ref;
            if (a.has_ability_key() && !a.ability_key().empty()) {
                // The key embeds card ids; name them so the scenario survives different ids.
                QStringList parts = QString::fromStdString(a.ability_key()).split(':');
                // Keys read "<kind>:<index>:<granting card id>:<name>:<api>"; only the id (third part) is a card.
                bool ok = false;
                if (parts.size() > 2 && parts[2].toInt(&ok) >= 0 && ok) {
                    const QString idRef = refOf(seat, ZoneNames::TABLE, parts[2].toInt());
                    parts[2] = idRef.isEmpty() ? parts[2] : "{id:" + idRef + "}";
                }
                s["key"] = parts.join(':');
            } else {
                s["index"] = int(a.ability_index());
            }
            if (a.pay_cost()) {
                s["pay_cost"] = true;
            }
            if (a.has_x()) {
                s["x"] = int(a.x());
            }
        } else if (c.HasExtension(Command_CreateArrow::ext)) {
            const auto &a = c.GetExtension(Command_CreateArrow::ext);
            const QString from = QString::fromStdString(a.start_zone());
            const QString ref = refOf(seat, from, a.start_card_id());
            const int targetSeat = seatOfPid(a.target_player_id());
            if (ref.isEmpty() || targetSeat < 0 || targetSeat > 1 || scenarioZone(from).isEmpty()) {
                return skip();
            }
            QJsonObject target{{"player", seatName(targetSeat)}};
            if (a.target_card_id() >= 0) {
                const QString tz = QString::fromStdString(a.target_zone());
                const QString tref = refOf(targetSeat, tz, a.target_card_id());
                if (tref.isEmpty() || scenarioZone(tz).isEmpty()) {
                    return skip();
                }
                target["card"] = tref;
                target["zone"] = scenarioZone(tz);
            }
            s["do"] = "create_arrow";
            s["card"] = ref;
            s["from"] = scenarioZone(from);
            s["target"] = target;
        } else if (c.HasExtension(Command_SetCardCounter::ext)) {
            const auto &sc = c.GetExtension(Command_SetCardCounter::ext);
            const QString ref = refOf(seat, QString::fromStdString(sc.zone()), sc.card_id());
            if (ref.isEmpty() || !sc.has_counter_type() || scenarioZone(QString::fromStdString(sc.zone())) != "battlefield") {
                return skip();
            }
            s["do"] = "set_counter";
            s["card"] = ref;
            s["counter"] = QString::fromStdString(sc.counter_type());
            s["value"] = int(sc.counter_value());
        } else if (c.HasExtension(Command_SetCardAttr::ext)) {
            const auto &sa = c.GetExtension(Command_SetCardAttr::ext);
            const QString ref = refOf(seat, QString::fromStdString(sa.zone()), sa.card_id());
            if (ref.isEmpty() || sa.attribute() != AttrTapped || scenarioZone(QString::fromStdString(sa.zone())) != "battlefield") {
                return skip();
            }
            s["do"] = "set_attr";
            s["card"] = ref;
            s["attr"] = "tapped";
            s["value"] = QString::fromStdString(sa.attr_value());
        } else if (c.HasExtension(Command_SetActivePhase::ext)) {
            const int phase = int(c.GetExtension(Command_SetActivePhase::ext).phase());
            if (phase < 0 || phase > 10) {
                return skip();
            }
            s["do"] = "set_phase";
            s["phase"] = kPhaseNames[phase];
        } else if (c.HasExtension(Command_NextTurn::ext)) {
            s["do"] = "next_turn";
        } else if (c.HasExtension(Command_PromptResponse::ext)) {
            const auto &pr = c.GetExtension(Command_PromptResponse::ext);
            if (pr.amount_size() > 0 || pr.has_text()) {
                return skip();
            }
            s["do"] = "answer_prompt";
            QJsonArray options;
            for (const auto o : pr.option()) {
                options << int(o);
            }
            s["options"] = options;
            if (pr.cancel()) {
                s["cancel"] = true;
            }
        } else {
            return skip();
        }
        result.probeSteps << s;
    }

    int probeCommandsFrom = 0;

    void classifyProbe()
    {
        result.probeCommands = commandLog.mid(qMin(probeCommandsFrom, int(commandLog.size())));
        if (failed) {
            const QString inv = result.invariant;
            result.outcomeDetail = result.error.left(400);
            if (inv == "hang/crash") {
                result.outcome = "crash";
            } else if (inv.startsWith("1")) {
                result.outcome = "hang";
            } else if (inv.startsWith("5")) {
                result.outcome = "undo_mismatch";
            } else if (inv == "setup") {
                result.outcome = "error";
            } else {
                result.outcome = "invariant:" + inv.section(' ', 0, 0);
            }
        } else if (!finding.isEmpty()) {
            result.outcome = finding.section('|', 0, 0);
            result.outcomeDetail = finding.section('|', 1).left(400);
        } else {
            // A refusal at a later step (an ETB or end-step resolve) raises no finding, and a "by hand" refusal comes back
            // with code 11: the command log has both, so it must not read as ok.
            const QString refusal = firstProbeRefusal(result.probeCommands, arrowFromServerList);
            result.outcome = refusal.isEmpty() ? "ok" : "refused";
            result.outcomeDetail = refusal;
        }
    }

    void runGame()
    {
        for (int i = 0; i < SEATS; ++i) {
            QString err;
            if (i >= opt.decks.size() || !loadDeck(opt.decks[i], decks[i], err)) {
                fail("setup", err.isEmpty() ? "need four decks" : err);
                return;
            }
        }
        if (const QString err = loadScripts(); !err.isEmpty()) {
            fail("setup", err);
            return;
        }
        if (!startGame()) {
            return;
        }
        const int total = opt.turns * SEATS;
        for (int t = 0; t < total && !failed; ++t) {
            if (aliveCount() < 2 || !game->getGameStarted()) {
                break;
            }
            playTurn(t);
            ++turnsDone;
            checkpoint(false);
        }
        checkpoint(true);
    }

    /// A seat that has not conceded (a conceded player's zones are gone, so it cannot view a snapshot).
    int viewerSeat() const
    {
        for (int i = 0; i < SEATS; ++i) {
            if (!players[i]->getConceded()) {
                return i;
            }
        }
        return 0;
    }

    int aliveCount() const
    {
        int n = 0;
        for (int i = 0; i < SEATS; ++i) {
            n += players[i] && !players[i]->getConceded() ? 1 : 0;
        }
        return n;
    }

    // ----- the bot -------------------------------------------------------------------------------------------------

    void playTurn(int turnIndex)
    {
        turnActions = 0;
        const int me = game->getActivePlayer();
        if (me < 0 || me >= SEATS || players[me]->getConceded()) {
            passTurn();
            return;
        }
        newPhase(0);
        // Untap by hand (the server does not untap for a client), then draw; the very first turn skips the draw.
        const QList<Server_Card *> toUntap = zone(me, ZoneNames::TABLE)->getCards();
        for (Server_Card *card : toUntap) {
            if (zone(me, ZoneNames::TABLE) && zone(me, ZoneNames::TABLE)->getCards().contains(card) &&
                card->getTapped()) {
                GameCommand c;
                auto *cmd = c.MutableExtension(Command_SetCardAttr::ext);
                cmd->set_zone(ZoneNames::TABLE);
                cmd->set_card_id(card->getId());
                cmd->set_attribute(AttrTapped);
                cmd->set_attr_value("0");
                send(me, c, "untap " + card->getName());
            }
        }
        newPhase(2);
        if (turnIndex > 0) {
            GameCommand draw;
            draw.MutableExtension(Command_DrawCards::ext)->set_number(1);
            send(me, draw, "draw step");
        }
        answerPrompts();
        newPhase(MAIN1);
        mainPhase(me);
        if (failed) {
            return;
        }
        combat(me);
        if (failed || players[me]->getConceded()) {
            checkEliminations();
            passTurn();
            return;
        }
        newPhase(MAIN2);
        mainPhase(me);
        newPhase(END_STEP);
        discardToSeven(me);
        checkEliminations();
        passTurn();
    }

    void passTurn()
    {
        if (aliveCount() < 2 || !game->getGameStarted()) {
            return; // game over: nobody left to pass the turn to
        }
        const int from = game->getActivePlayer() >= 0 ? game->getActivePlayer() : 0;
        GameCommand next;
        next.MutableExtension(Command_NextTurn::ext);
        sendPass(from, next, "pass turn");
        answerPrompts();
    }

    void checkEliminations()
    {
        for (int i = 0; i < SEATS; ++i) {
            if (!players[i]->getConceded() && life(i) <= 0) {
                GameCommand c;
                c.MutableExtension(Command_Concede::ext);
                send(i, c, "eliminated (life <= 0)");
            }
        }
    }

    void discardToSeven(int me)
    {
        Server_CardZone *hand = zone(me, ZoneNames::HAND);
        while (hand->getCards().size() > 7 && !failed) {
            GameCommand c;
            auto *cmd = c.MutableExtension(Command_MoveCard::ext);
            cmd->set_start_player_id(players[me]->getPlayerId());
            cmd->set_start_zone(ZoneNames::HAND);
            cmd->mutable_cards_to_move()->add_card()->set_card_id(hand->getCards().last()->getId());
            cmd->set_target_player_id(players[me]->getPlayerId());
            cmd->set_target_zone(ZoneNames::GRAVE);
            cmd->set_x(0);
            cmd->set_y(0);
            if (send(me, c, "discard to hand size") != Response::RespOk) {
                break;
            }
        }
    }

    /// Answers every open prompt with the first legal choice. Any seat can be the responder.
    QHash<int, int> modeRotation;

    void answerPrompts()
    {
        for (int guard = 0; guard < 20 && !failed; ++guard) {
            if (qEnvironmentVariableIsSet("SIM_TRACE")) std::cerr << "snap viewer " << viewerSeat() << std::endl;
            const Event_GameStateChanged snap = SimGameAccess::snapshot(game, players[viewerSeat()], true);
            if (qEnvironmentVariableIsSet("SIM_TRACE")) std::cerr << "snap ok" << std::endl;
            if (!snap.has_pending_prompt()) {
                return;
            }
            const ServerInfo_Prompt &prompt = snap.pending_prompt();
            const int responder = int(prompt.responder_player_id());
            int seat = -1;
            for (int i = 0; i < SEATS; ++i) {
                if (players[i]->getPlayerId() == responder) {
                    seat = i;
                }
            }
            if (seat < 0) {
                seat = 0;
            }
            // Try the first legal choice, then the other options one by one, then cancel.
            QList<GameCommand> attempts;
            if (adversarial()) {
                attempts << adversarialAnswer(prompt);
            }
            const int optionCount = prompt.options_size();
            // A re-asked prompt for the same source rotates the starting option, so a mode with no legal target is not retried forever.
            const int rotate = modeRotation[int(prompt.source_card_id())]++;
            const int tries = prompt.kind() == ServerInfo_Prompt::PICK_TEXT ? 8 : qMax(1, optionCount);
            for (int k = 0; k < tries; ++k) {
                const int first = (k + rotate) % qMax(1, optionCount);
                GameCommand c;
                auto *cmd = c.MutableExtension(Command_PromptResponse::ext);
                cmd->set_prompt_id(prompt.prompt_id());
                switch (prompt.kind()) {
                    case ServerInfo_Prompt::DIVIDE:
                        for (int i = 0; i < optionCount; ++i) {
                            cmd->add_amount(i == first ? int(prompt.total()) : 0);
                        }
                        break;
                    case ServerInfo_Prompt::PICK_AMOUNTS: {
                        int left = int(prompt.min());
                        for (int i = 0; i < optionCount; ++i) {
                            const int give = i == first ? qMin(left, int(prompt.options(i).max())) : 0;
                            cmd->add_amount(give);
                            left -= give;
                        }
                        break;
                    }
                    case ServerInfo_Prompt::ORDER_CARDS:
                        for (int i = 0; i < optionCount; ++i) {
                            cmd->add_option(unsigned(i));
                        }
                        break;
                    case ServerInfo_Prompt::PICK_TEXT: {
                        // A typed card name ("choose a card name"): the server looks it up and refuses an unknown or disallowed one.
                        static const QStringList names = {"Lightning Bolt", "Grizzly Bears", "Forest", "Island", "Ornithopter", "Divination", "Plains", "Swamp"};
                        QString name = names[(k + rotate) % names.size()];
                        if (k == 0 && rotate == 0 && !prompt.source_card_name().empty()) {
                            name = QString::fromStdString(prompt.source_card_name());
                        }
                        cmd->set_text(name.toStdString());
                        break;
                    }
                    default: {
                        // A card probe takes the first option even where "none" is legal, so a search actually finds something.
                        // The probed card stays in the hand it is cast from: "begin the game with it on the battlefield" (Leylines) is declined.
                        const bool declineOpeningHand = !opt.probeCard.isEmpty() && QString::fromStdString(prompt.text()).contains("opening hand", Qt::CaseInsensitive);
                        // Only the probing seat takes an optional choice: another seat taking "you may copy / discard / pay" each time feeds a chain that never ends.
                        const bool takeOne = !declineOpeningHand && ((prompt.kind() == ServerInfo_Prompt::CONFIRM && (opt.probeCard.isEmpty() || seat == 0)) || (!opt.probeCard.isEmpty() && prompt.max() > 0 && seat == 0));
                        const int want = qMax(int(prompt.min()), takeOne ? 1 : 0);
                        for (int i = 0; i < want && i < optionCount; ++i) {
                            cmd->add_option(unsigned((first + i) % optionCount));
                        }
                        break;
                    }
                }
                attempts << c;
            }
            GameCommand cancel;
            auto *cc = cancel.MutableExtension(Command_PromptResponse::ext);
            cc->set_prompt_id(prompt.prompt_id());
            cc->set_cancel(true);
            attempts << cancel;
            if (!replayAnswers.isEmpty()) {
                GameCommand again = replayAnswers.takeFirst();
                const QList<PickedOption> picks = replayPicks.takeFirst();
                auto *ar = again.MutableExtension(Command_PromptResponse::ext);
                ar->set_prompt_id(prompt.prompt_id());
                if (!picks.isEmpty() && ar->option_size() == picks.size()) {
                    // The same choices by what they are, not by position: the options can come in another order now. The
                    // same card first; by name only when its id is not on offer any more (it came back under a new one).
                    QList<int> picked(picks.size(), -1);
                    const auto find = [&](int at, const auto &matches) {
                        for (int i = 0; i < optionCount && picked[at] < 0; ++i) {
                            if (!picked.contains(i) && matches(pickedOption(prompt.options(i)))) {
                                picked[at] = i;
                            }
                        }
                    };
                    for (int at = 0; at < picks.size(); ++at) {
                        const PickedOption &pick = picks[at];
                        find(at, [&](const PickedOption &o) {
                            return pick.cardId >= 0 && o.cardId == pick.cardId && o.playerId == pick.playerId &&
                                   o.zone == pick.zone && o.label == pick.label;
                        });
                    }
                    for (int at = 0; at < picks.size(); ++at) {
                        find(at, [&](const PickedOption &o) { return o.label == picks[at].label; });
                    }
                    const bool all = !picked.contains(-1);
                    if (all) {
                        ar->clear_option();
                        for (const int o : picked) {
                            ar->add_option(unsigned(o));
                        }
                    }
                }
                attempts.prepend(again);
                ++replayUsed;
            }
            bool answered = false;
            // The server answered "resolve it by hand": re-resolving the same spell only asks again, so the probe notes the
            // refusal once and leaves the spell alone (a player would move it by hand).
            const auto refusedByHand = [&](const QString &why) {
                notes << QString("RESOLVE_REFUSED: %1 code %2: %3")
                             .arg(QString::fromStdString(prompt.source_card_name()))
                             .arg(int(Response::RespContextError))
                             .arg(why);
                refusedStack.insert(resolvingId);
            };
            for (int ai = 0; ai < attempts.size(); ++ai) {
                const GameCommand &attempt = attempts[ai];
                if (send(seat, attempt, "prompt kind " + QString::number(int(prompt.kind()))) == Response::RespOk) {
                    ++promptsAnswered;
                    answerLog << attempt;
                    {
                        QList<PickedOption> picks;
                        for (const unsigned o : attempt.GetExtension(Command_PromptResponse::ext).option()) {
                            picks << (int(o) < prompt.options_size() ? pickedOption(prompt.options(int(o))) : PickedOption());
                        }
                        answerPicks << picks;
                    }
                    answered = true;
                    if (attempt.GetExtension(Command_PromptResponse::ext).cancel()) {
                        ++promptsRejected;
                        if (ai == attempts.size() - 1) {
                            refusedByHand("no option of the prompt could be answered (cancelled)");
                        }
                    } else {
                        ++promptsAccepted;
                    }
                    break;
                }
                // A refused attempt can still close the prompt (no legal target for that mode): treat that as handled.
                const Event_GameStateChanged after = SimGameAccess::snapshot(game, players[viewerSeat()], true);
                if (!after.has_pending_prompt() || after.pending_prompt().prompt_id() != prompt.prompt_id()) {
                    ++promptsClosedByRefusal;
                    ++promptsRejected;
                    answered = true;
                    if (!lastRefusalReason.isEmpty()) {
                        refusedByHand(lastRefusalReason);
                    }
                    break;
                }
            }
            if (!answered) {
                fail("1 hang", QString("prompt %1 (kind %2) cannot be answered by any legal choice").arg(prompt.prompt_id()).arg(int(prompt.kind())));
            }
        }
    }

    /// Mana sources the seat can tap right now, as (card id, ability index, letters it could add).
    struct Source
    {
        int id;
        QString produces; ///< "Any", one letter, or a Combo source's colour letters (chosen on tap)
    };

    QList<Source> sourcesOf(int me) const
    {
        QList<Source> out;
        for (Server_Card *card : zone(me, ZoneNames::TABLE)->getCards()) {
            if (card->getTapped() || card->getFaceDown() || card->isOfferedTrigger()) {
                continue;
            }
            const CardFacts f = facts.value(card->getName());
            if (f.produces.isEmpty()) {
                continue;
            }
            if (f.isCreature && card->getSummoningSick()) {
                continue;
            }
            out.append({card->getId(), f.produces});
        }
        return out;
    }

    struct Plan
    {
        QList<Source> taps;
        QStringList letters; ///< what each tap adds, in order
    };

    /// Assigns sources to the cost: coloured symbols first (specific sources before "Any"), then generic.
    bool planMana(const CardFacts &f, QList<Source> sources, Plan &plan) const
    {
        for (const QChar sym : f.colored) {
            int pick = -1;
            for (int i = 0; i < sources.size() && pick < 0; ++i) {
                if (sources[i].produces == QString(sym)) {
                    pick = i;
                }
            }
            for (int i = 0; i < sources.size() && pick < 0; ++i) {
                if (sources[i].produces.size() > 1 && sources[i].produces != "Any" && sources[i].produces.contains(sym)) {
                    pick = i; // a Combo source that can add this colour
                }
            }
            for (int i = 0; i < sources.size() && pick < 0; ++i) {
                if (sources[i].produces == "Any") {
                    pick = i;
                }
            }
            if (pick < 0) {
                return false;
            }
            plan.taps << sources[pick];
            plan.letters << QString(sym);
            sources.removeAt(pick);
        }
        if (sources.size() < f.generic) {
            return false;
        }
        for (int i = 0; i < f.generic; ++i) {
            plan.taps << sources[i];
            plan.letters << (sources[i].produces == "Any" ? QString("G") : sources[i].produces.left(1));
        }
        return true;
    }

    GameCommand moveCmd(int me, const char *from, const char *to, int cardId, const QString &face = {})
    {
        GameCommand c;
        auto *cmd = c.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(players[me]->getPlayerId());
        cmd->set_start_zone(from);
        CardToMove *item = cmd->mutable_cards_to_move()->add_card();
        item->set_card_id(cardId);
        if (!face.isEmpty()) {
            item->set_active_face(face.toStdString());
        }
        cmd->set_target_player_id(players[me]->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return c;
    }

    void mainPhase(int me)
    {
        // One land per turn, then cast what the mana allows, biggest first.
        bool landPlayed = false;
        for (int round = 0; round < 12 && !failed && !players[me]->getConceded(); ++round) {
            Server_Card *land = nullptr;
            Server_Card *spell = nullptr;
            for (Server_Card *card : zone(me, ZoneNames::HAND)->getCards()) {
                const CardFacts f = facts.value(card->getName());
                if (f.isLand) {
                    if (!land && !landPlayed) {
                        land = card;
                    }
                    continue;
                }
                if (!plannable(f) || !castableNow(me, card, f)) {
                    continue;
                }
                if (adversarial() && f.isInstant && !skipped.contains(card->getId()) && coin(60)) {
                    skipped.insert(card->getId()); // held back to answer on someone else's priority
                    continue;
                }
                const bool sorcerySpeed = f.isCreature;
                (void)sorcerySpeed;
                if (!spell || f.cmc() > facts.value(spell->getName()).cmc()) {
                    spell = card;
                }
            }
            if (land) {
                landPlayed = true;
                if (send(me, moveCmd(me, ZoneNames::HAND, ZoneNames::TABLE, land->getId()), "play land " + land->getName()) !=
                    Response::RespOk) {
                    ++result.manaFailures;
                }
                continue;
            }
            if (!spell) {
                break;
            }
            if (!cast(me, spell)) {
                // Leave it in hand for good this turn: mark by moving on to the next-best card.
                skipped.insert(spell->getId());
            }
            answerPrompts();
        }
        skipped.clear();
    }

    QSet<int> skipped;
    QSet<int> refusedStack; ///< stack cards the server would not resolve ("resolve it by hand"): the probe stops re-resolving them
    int resolvingId = -1; ///< the stack card the probe resolved last (what a prompt refusal belongs to)

    /// What a player does when the server says "resolve it by hand": move the stuck spells off the stack. True when the stack is empty.
    bool clearRefusedStack()
    {
        bool empty = true;
        for (int p = 0; p < SEATS; ++p) {
            Server_CardZone *st = zone(p, ZoneNames::STACK);
            if (!st) {
                continue;
            }
            const auto cards = st->getCards();
            for (Server_Card *sc : cards) {
                if (refusedStack.contains(sc->getId())) {
                    send(p, moveCmd(p, ZoneNames::STACK, ZoneNames::GRAVE, sc->getId()), "by hand: " + sc->getName() + " off the stack");
                }
            }
            empty = empty && st->getCards().isEmpty();
        }
        return empty;
    }

    /// X costs are planned only by the adversarial policy (max or min X); hybrid, Phyrexian etc. never.
    bool plannable(const CardFacts &f) const
    {
        return f.castable && (f.xCount == 0 || adversarial());
    }

    /// Adversarial: every other seat gets priority and may answer with an instant, so spells stack up.
    void respondWithInstants(int active, int depth)
    {
        if (depth >= 2) {
            return;
        }
        for (int i = 1; i < SEATS && !failed; ++i) {
            const int s = (active + i) % SEATS;
            if (players[s]->getConceded() || !coin(30)) {
                continue;
            }
            for (Server_Card *card : zone(s, ZoneNames::HAND)->getCards()) {
                const CardFacts f = facts.value(card->getName());
                if (f.isInstant && !f.isLand && plannable(f) && castableNow(s, card, f)) {
                    ++result.cardsCastAdversarial;
                    if (!cast(s, card, depth + 1)) {
                        skipped.insert(card->getId());
                    }
                    answerPrompts();
                    skipped.remove(card->getId());
                    break;
                }
            }
        }
    }

    bool castableNow(int me, Server_Card *card, const CardFacts &f)
    {
        if (skipped.contains(card->getId())) {
            return false;
        }
        Plan plan;
        return planMana(f, sourcesOf(me), plan);
    }

    int resolveProbeBudget = 0; ///< --probe-card: resolves left to undo-probe in this step (a resolve with a prompt re-opens after each undo)
    QString castWhy; ///< why the last cast() returned false (probe outcome classes)
    bool holdOnStack = false; ///< card probe: cast() leaves the spell on the stack (a target for a counterspell)

    /// The card's script has an X that is only named in Pay Cost: "Count$xPaid" with no X in the mana cost.
    bool scriptPaysX(const QString &name) const
    {
        return readFile(opt.cards + "/" + scriptFile(name)).contains("Count$xPaid");
    }

    /// The first activated-ability line of @p name's script whose cost is exactly @p cost ("" if none).
    QString abilityLine(const QString &name, const QString &cost) const
    {
        for (const QString &line : readFile(opt.cards + "/" + scriptFile(name)).split('\n')) {
            if (line.startsWith("A:AB$") && (line.contains("Cost$ " + cost + " |") || line.endsWith("Cost$ " + cost))) {
                return line;
            }
        }
        return {};
    }

    /// The value of "Key$ value" on a script line ("" if absent).
    static QString lineParam(const QString &line, const QString &key)
    {
        for (const QString &part : line.split('|')) {
            const QString t = part.trimmed();
            if (t.startsWith(key + "$ ")) {
                return t.mid(key.size() + 2).trimmed();
            }
        }
        return {};
    }

    bool cast(int me, Server_Card *card, int depth = 0)
    {
        const QString name = card->getName();
        CardFacts f = facts.value(name);
        const int cardId = card->getId();
        // Adversarial X: either 0 or as much as the sources allow.
        int xValue = 0;
        if (f.xCount > 0) {
            const int spare = qMax(0, int(sourcesOf(me).size()) - f.cmc());
            xValue = coin() ? 0 : spare / f.xCount;
            if (!opt.probeCard.isEmpty()) {
                xValue = qMin(xValue, 2); // a card probe: a big X taps every land (3 commands each) and blows the phase budget
            }
            f.generic += xValue * f.xCount;
        }

        // Discovery: what does the server think of this card?
        GameCommand support;
        support.MutableExtension(Command_QueryCardSupport::ext)->set_card_name(name.toStdString());
        send(me, support, "query support " + name);
        if (auto *re = dynamic_cast<Response_CardSupport *>(lastRc->getResponseExtension())) {
            if (re->status() == Response_CardSupport::NO_SCRIPT) {
                castWhy = "no_script";
                return false;
            }
        }

        Plan plan;
        if (!planMana(f, sourcesOf(me), plan)) {
            castWhy = "mana_plan";
            return false;
        }
        // A sorcery needs an empty stack (and its controller's main phase); the server refuses the payment, so
        // casting it anyway only burns the phase budget on take-backs. Every seat has its own stack zone.
        bool stackEmpty = true;
        for (int p = 0; p < SEATS; ++p) {
            const Server_CardZone *stackZone = zone(p, ZoneNames::STACK);
            if (stackZone && !stackZone->getCards().isEmpty()) {
                stackEmpty = false;
            }
        }
        if (!f.isInstant && !stackEmpty && !(refusedStack.size() > 0 && clearRefusedStack())) {
            castWhy = "stack_busy";
            return false;
        }
        if (send(me, moveCmd(me, ZoneNames::HAND, ZoneNames::STACK, cardId), "cast " + name) != Response::RespOk) {
            castWhy = "cast_refused";
            return false;
        }
        // A modal spell (or any other cast-time choice) asks before it can be paid.
        answerPrompts();
        if (failed) {
            return false;
        }
        // Targets, if the spell has them.
        if (f.hasTargets) {
            GameCommand query;
            auto *q = query.MutableExtension(Command_QueryValidTargets::ext);
            q->set_card_id(cardId);
            q->set_zone(ZoneNames::STACK);
            send(me, query, "query targets " + name);
            const auto *re = dynamic_cast<Response_ValidTargets *>(lastRc->getResponseExtension());
            // One arrow per targeting link, in link order (slot 0 mirrors the top-level lists).
            struct Cand { int player; int card; QString zone; };
            struct Slot { QList<int> players; QList<Cand> cards; bool unique; int minT; int maxT; bool dup; };
            QList<Slot> tgtSlots;
            const bool targetsUnsupported = re && re->status() == Response_ValidTargets::UNSUPPORTED; // the server says it cannot tell (several modes: cleave)
            const QString unsupportedWhy = targetsUnsupported ? QString::fromStdString(re->reason()) : QString(); // before the next send replaces the response
            if (re && re->status() == Response_ValidTargets::OK) {
                auto addSlot = [&](const auto &pids, const auto &cardRefs, int minT, int maxT, bool unique, bool dup) {
                    Slot sl{{}, {}, unique, minT, maxT, dup};
                    for (int pid : pids) {
                        sl.players.append(pid);
                    }
                    for (const auto &lc : cardRefs) {
                        sl.cards.append({int(lc.player_id()), int(lc.card_id()), QString::fromStdString(lc.zone())});
                    }
                    tgtSlots.append(sl);
                };
                if (re->target_slots_size() > 0) {
                    for (const auto &ts : re->target_slots()) {
                        addSlot(ts.legal_player_ids(), ts.legal_cards(), ts.min_targets(), ts.max_targets(), ts.target_unique(), ts.allow_duplicate_targets());
                    }
                } else {
                    addSlot(re->legal_player_ids(), re->legal_cards(), re->min_targets(), re->max_targets(), false, re->allow_duplicate_targets());
                }
            }
            QList<Cand> chosen;
            for (int si = 0; si < tgtSlots.size(); ++si) {
                const Slot &sl = tgtSlots[si];
                auto taken = [&](const Cand &c) {
                    if (!sl.unique) {
                        return false;
                    }
                    for (const Cand &o : chosen) {
                        if (o.card == c.card && o.player == c.player && o.zone == c.zone) {
                            return true;
                        }
                    }
                    return false;
                };
                QList<int> pids;
                for (int pid : sl.players) {
                    const int seat = seatByPlayerId(pid);
                    if (seat >= 0 && !players[seat]->getConceded() && !taken({pid, -1, QString()})) {
                        pids.append(pid);
                    }
                }
                QList<Cand> cards;
                for (const Cand &c : sl.cards) {
                    if (!taken(c)) {
                        cards.append(c);
                    }
                }
                // Candidates in the order the bot prefers them.
                QList<Cand> cands;
                if (adversarial()) {
                    // Odd target: any legal player (self included) or card, in a random order.
                    for (int pid : pids) {
                        cands.append({pid, -1, QString()});
                    }
                    cands.append(cards);
                    for (int k = int(cands.size()) - 1; k > 0; --k) {
                        cands.swapItemsAt(k, pickIndex(k + 1));
                    }
                } else {
                    // A later link's player: the controller of an earlier link's card (the two links interact there).
                    for (const Cand &o : chosen) {
                        if (si > 0 && o.card >= 0 && pids.contains(o.player) && cands.isEmpty()) {
                            cands.append({o.player, -1, QString()});
                        }
                    }
                    // Legal opponents, then legal cards, then the remaining players.
                    for (int pid : pids) {
                        if (pid != players[me]->getPlayerId()) {
                            cands.append({pid, -1, QString()});
                        }
                    }
                    cands.append(cards);
                    for (int pid : pids) {
                        cands.append({pid, -1, QString()});
                    }
                }
                // One arrow per target the slot takes (its minimum, at least one; random up to the maximum when
                // adversarial): "target creatures", "two target players", "X target creatures", divided damage.
                int want = qMax(1, sl.minT);
                if (f.xTargets && si == 0) {
                    want = qMax(want, xValue); // the query is asked before X is paid: the slot's own minimum is 1
                }
                if (adversarial() && sl.maxT > want) {
                    want += pickIndex(qMin(sl.maxT, 6) - want + 1);
                }
                QList<Cand> picks;
                auto samePick = [](const Cand &x, const Cand &y) {
                    return x.player == y.player && x.card == y.card && x.zone == y.zone;
                };
                if (f.sameCtrl && want > 1) { // the controller with the most legal cards first, so pass 0 finds enough of them
                    QMap<int, int> perCtrl;
                    for (const Cand &c : cands) {
                        if (c.card >= 0) {
                            ++perCtrl[c.player];
                        }
                    }
                    std::stable_sort(cands.begin(), cands.end(), [&](const Cand &x, const Cand &y) {
                        return (x.card >= 0 ? perCtrl.value(x.player) : 0) > (y.card >= 0 ? perCtrl.value(y.player) : 0);
                    });
                }
                for (int pass = 0; pass < 2 && picks.size() < want; ++pass) {
                    if (pass == 0 && f.diffCtrl) { // each pick under a different controller
                        QSet<int> used;
                        for (const Cand &c : cands) {
                            if (picks.size() < want && c.card >= 0 && !used.contains(c.player)) {
                                used.insert(c.player);
                                picks.append(c);
                            }
                        }
                    }
                    for (const Cand &c : cands) {
                        if (picks.size() >= want) {
                            break;
                        }
                        // First pass: cards that share the first pick's controller ("with the same controller").
                        if (pass == 0 && !picks.isEmpty() && picks[0].card >= 0 && c.player != picks[0].player) {
                            continue;
                        }
                        bool dupe = false;
                        for (const Cand &o : picks) {
                            dupe = dupe || samePick(o, c);
                        }
                        if (!dupe) {
                            picks.append(c);
                        }
                    }
                }
                if (sl.dup) {
                    while (!picks.isEmpty() && picks.size() < want) {
                        picks.append(picks[0]);
                    }
                }
                if (picks.isEmpty() || (si == 0 && picks.size() < qMax(sl.minT, f.xTargets ? xValue : 0))) {
                    if (si == 0) {
                        send(me, moveCmd(me, ZoneNames::STACK, ZoneNames::HAND, cardId), "no legal target, take back " + name);
                        castWhy = "no_target";
                        return false;
                    }
                    if (sl.minT == 0) {
                        continue;
                    }
                    break; // a later link has nothing legal: the server's refusal is the finding
                }
                for (const Cand &pick : picks) {
                    chosen.append(pick);
                    GameCommand arrow;
                    auto *a = arrow.MutableExtension(Command_CreateArrow::ext);
                    a->set_start_player_id(players[me]->getPlayerId());
                    a->set_start_zone(ZoneNames::STACK);
                    a->set_start_card_id(cardId);
                    a->set_target_player_id(pick.player);
                    if (pick.card >= 0) {
                        a->set_target_zone(pick.zone.toStdString());
                        a->set_target_card_id(pick.card);
                    }
                    a->mutable_arrow_color()->set_r(255);
                    send(me, arrow, "arrow for " + name);
                }
            }
            if (tgtSlots.isEmpty() && !f.subTargets) { // a sub or mode may have no target to ask for
                send(me, moveCmd(me, ZoneNames::STACK, ZoneNames::HAND, cardId), "no legal target, take back " + name);
                castWhy = targetsUnsupported ? "targets_unsupported: " + unsupportedWhy : "no_target";
                return false;
            }
        }

        // Strict mana: tap each source with Command_TapForMana, then pay with Command_PayCost.
        ServerInfo_ManaPool payment;
        int tapped = 0;
        bool tapsOk = true;
        for (int i = 0; i < plan.taps.size(); ++i) {
            GameCommand tap;
            auto *t = tap.MutableExtension(Command_TapForMana::ext);
            t->set_card_id(plan.taps[i].id);
            t->set_ability_index(0);
            if (plan.taps[i].produces == "Any" || plan.taps[i].produces.size() > 1) { // Any or Combo: say which colour
                t->add_choice(plan.letters[i].toStdString());
            }
            ++result.manaTaps;
            const bool probeTap = sampleProbe();
            Dump preTap;
            if (probeTap) {
                preTap = dumpState();
            }
            const int poolBeforeTap = poolTotal(me);
            if (send(me, tap, "tap for " + plan.letters[i]) != Response::RespOk) {
                tapsOk = false;
                ++result.manaFailures;
                ++result.tapRefused;
                const QString line = QString("MANA_REFUSED: code %1, %2 tapping #%3 for %4 (%5)").arg(int(lastCode)).arg(seatName(me)).arg(plan.taps[i].id).arg(plan.letters[i], name);
                notes << line;
                result.refusals << line;
                break;
            }
            result.manaProduced += qMax(0, poolTotal(me) - poolBeforeTap);
            if (probeTap) {
                probeMana(me, tap, QString("%1 for %2").arg(name, plan.letters[i]), preTap);
                if (failed) {
                    return false;
                }
            }
            ++tapped;
            const QString l = plan.letters[i];
            if (l == "W") payment.set_w(payment.w() + 1);
            else if (l == "U") payment.set_u(payment.u() + 1);
            else if (l == "B") payment.set_b(payment.b() + 1);
            else if (l == "R") payment.set_r(payment.r() + 1);
            else if (l == "G") payment.set_g(payment.g() + 1);
            else payment.set_c(payment.c() + 1);
        }
        bool paid = false;
        if (tapsOk) {
            GameCommand pay;
            auto *p = pay.MutableExtension(Command_PayCost::ext);
            p->set_card_id(cardId);
            *p->mutable_payment() = payment;
            if (!opt.probeCard.isEmpty() && name == opt.probeCard &&
                QRegularExpression("(?:^|\\n)K:(?:Multi)?[Kk]icker")
                    .match(readFile(opt.cards + "/" + scriptFile(name)))
                    .hasMatch()) {
                p->set_kicks(0); // cast unkicked: without a count the server leaves "was it kicked" unknown and the
                                 // spell resolves by hand
            }
            if (f.xCount > 0) {
                p->set_x(xValue);
            } else if (!opt.probeCard.isEmpty() && scriptPaysX(name)) {
                p->set_x(1); // X only in a Cost$ part (PayLife<X>) or an SVar: the client still names X in Pay Cost
            }
            const int poolBeforePay = poolTotal(me);
            paid = send(me, pay, "pay " + name) == Response::RespOk;
            bool paidByPrompt = false;
            // A pick cost (sacrifice, discard...) answers paid=false and opens a prompt for the spell: answer it, then pay again.
            for (int again = 0; again < 3 && paid && !failed; ++again) {
                const auto *pre = dynamic_cast<Response_PayCost *>(lastRc->getResponseExtension());
                if (pre && pre->paid()) {
                    break;
                }
                const Event_GameStateChanged snap = SimGameAccess::snapshot(game, players[viewerSeat()], true);
                if (!snap.has_pending_prompt() || int(snap.pending_prompt().source_card_id()) != cardId) {
                    break;
                }
                promptsAccepted = promptsRejected = 0;
                answerPrompts();
                if (promptsAccepted == 0 || promptsRejected > 0) {
                    break; // the server did not take the answer: the cost is not paid (the cancel or refusal is the
                           // finding, below)
                }
                // The answer finishes the payment on the server (a second PayCost is refused as "already paid for"):
                // the spell staying on the stack with the prompt gone is the paid state.
                const Event_GameStateChanged after = SimGameAccess::snapshot(game, players[viewerSeat()], true);
                if (!after.has_pending_prompt() && zone(me, ZoneNames::STACK) && zone(me, ZoneNames::STACK)->getCard(cardId)) {
                    paidByPrompt = true;
                    result.manaSpent += qMax(0, poolBeforePay - poolTotal(me));
                    break;
                }
                paid = send(me, pay, "pay " + name + " again after its cost prompt") == Response::RespOk;
            }
            if (paidByPrompt) {
                paid = true;
            } else if (paid) {
                const auto *re = dynamic_cast<Response_PayCost *>(lastRc->getResponseExtension());
                paid = re && re->paid();
                if (!paid) {
                    ++result.manaFailures;
                    ++result.payRefused;
                    QStringList issues;
                    if (re) {
                        for (const std::string &issue : re->issues()) {
                            issues << QString::fromStdString(issue);
                        }
                    }
                    const QString line = QString("PAY_NOT_PAID: %1 status %2%3").arg(name).arg(re ? int(re->status()) : -1).arg(issues.isEmpty() ? "" : ": " + issues.join("; "));
                    notes << line;
                    result.refusals << line;
                } else {
                    result.manaSpent += qMax(0, poolBeforePay - poolTotal(me));
                }
            } else {
                ++result.payRefused;
                QString why;
                if (const auto *re = dynamic_cast<Response_PayCost *>(lastRc->getResponseExtension())) {
                    QStringList issues;
                    for (const std::string &issue : re->issues()) {
                        issues << QString::fromStdString(issue);
                    }
                    why = issues.join(QLatin1String("; "));
                }
                result.refusals << QString("PAY_REFUSED: %1 code %2 %3").arg(name).arg(int(lastCode)).arg(why);
            }
        }
        if (!paid) {
            for (int i = 0; i < tapped; ++i) {
                GameCommand undo;
                undo.MutableExtension(Command_UndoMana::ext);
                send(me, undo, "undo mana");
            }
            send(me, moveCmd(me, ZoneNames::STACK, ZoneNames::HAND, cardId), "take back " + name);
            castWhy = "unpaid";
            return false;
        }
        ++result.spellsCast;
        if (adversarial()) {
            respondWithInstants(me, depth); // priority passes to every opponent before the spell resolves
        }
        if (!holdOnStack) {
            resolveStack();
        }
        return true;
    }

    int seatByPlayerId(int pid) const
    {
        for (int i = 0; i < SEATS; ++i) {
            if (players[i]->getPlayerId() == pid) {
                return i;
            }
        }
        return -1;
    }

    /// An ability or trigger on the stack that needs a target before it can resolve: aims it, as a player would, at the first legal
    /// target (an opponent's card, then an opponent, then anything). False when the server lists no legal target.
    bool noLegalTarget = false; ///< the last drawArrowsFor: the server listed no legal target at all

    bool drawArrowsFor(int seat, int stackId)
    {
        noLegalTarget = false;
        GameCommand query;
        auto *q = query.MutableExtension(Command_QueryValidTargets::ext);
        q->set_card_id(stackId);
        q->set_zone(ZoneNames::STACK);
        send(seat, query, "query targets of the stack object");
        const auto *re = dynamic_cast<Response_ValidTargets *>(lastRc->getResponseExtension());
        if (!re || re->status() != Response_ValidTargets::OK) {
            return false;
        }
        QList<QPair<int, int>> picks; // (player id, card id or -1)
        QList<QString> zones;
        for (const auto &lc : re->legal_cards()) {
            if (int(lc.player_id()) != players[seat]->getPlayerId()) {
                picks << qMakePair(int(lc.player_id()), int(lc.card_id()));
                zones << QString::fromStdString(lc.zone());
            }
        }
        for (const auto &lc : re->legal_cards()) {
            if (int(lc.player_id()) == players[seat]->getPlayerId()) {
                picks << qMakePair(int(lc.player_id()), int(lc.card_id()));
                zones << QString::fromStdString(lc.zone());
            }
        }
        for (int pid : re->legal_player_ids()) {
            picks << qMakePair(pid, -1);
            zones << QString();
        }
        noLegalTarget = picks.isEmpty();
        const int want = qMax(1, int(re->min_targets()));
        for (int i = 0; i < picks.size() && i < want; ++i) {
            GameCommand arrow;
            auto *a = arrow.MutableExtension(Command_CreateArrow::ext);
            a->set_start_player_id(players[seat]->getPlayerId());
            a->set_start_zone(ZoneNames::STACK);
            a->set_start_card_id(stackId);
            a->set_target_player_id(picks[i].first);
            if (picks[i].second >= 0) {
                a->set_target_zone(zones[i].toStdString());
                a->set_target_card_id(picks[i].second);
            }
            a->mutable_arrow_color()->set_r(255);
            arrowFromServerList = true;
            send(seat, arrow, "arrow for the stack object");
        }
        return !picks.isEmpty();
    }

    /// Resolves the stack top-down: offered triggers and spells, each by the player whose card it is.
    void resolveStack()
    {
        for (int guard = 0; guard < 24 && !failed; ++guard) {
            answerPrompts();
            noteWatchedItems();
            Server_Card *top = nullptr;
            int topSeat = -1;
            const Event_GameStateChanged snap = SimGameAccess::snapshot(game, players[viewerSeat()], true);
            if (snap.stack_order_size() > 0) {
                const StackEntry &e = snap.stack_order(snap.stack_order_size() - 1);
                topSeat = seatByPlayerId(e.player_id());
                if (topSeat >= 0 && zone(topSeat, ZoneNames::STACK)) {
                    top = zone(topSeat, ZoneNames::STACK)->getCard(e.card_id());
                }
            }
            if (!top) {
                // Fall back to any card left on any stack.
                for (int i = 0; i < SEATS && !top; ++i) {
                    if (!zone(i, ZoneNames::STACK)) {
                        continue;
                    }
                    const auto cards = zone(i, ZoneNames::STACK)->getCards();
                    if (!cards.isEmpty()) {
                        top = cards.last();
                        topSeat = i;
                    }
                }
            }
            if (!top) {
                return;
            }
            if (refusedStack.contains(top->getId())) {
                return; // the server said to resolve it by hand
            }
            GameCommand resolve;
            resolve.MutableExtension(Command_ResolveCard::ext)->set_card_id(top->getId());
            resolvingId = top->getId();
            const QString name = top->getName();
            const bool probe = sampleProbe() && (opt.probeCard.isEmpty() || resolveProbeBudget-- > 0);
            Dump pre;
            const quint64 rngBefore = seededRng.calls;
            const int promptsBefore = promptsAnswered;
            ServerInfo_Card topInfo;
            top->getInfo(&topInfo);
            if (probe) {
                pre = dumpState();
            }
            noLegalTarget = false;
            Response::ResponseCode resolveCode = send(topSeat, resolve, "resolve " + name);
            if (resolveCode != Response::RespOk && lastRefusalReason.contains("draw an arrow") && drawArrowsFor(topSeat, top->getId())) {
                if (probe) {
                    // The arrows are the player's choice before the resolve, not part of it: an undo back past their "Draw
                    // arrow" records would leave the redo with no target.
                    pre = dumpState();
                }
                resolveCode = send(topSeat, resolve, "resolve " + name + " (arrow drawn)"); // the target a player would have pointed at
            }
            if (resolveCode != Response::RespOk && noLegalTarget && topInfo.ability_token()) {
                // An ability whose only targets are gone (a red spell Tidal Control already countered): the probe's setup
                // ran out of targets, the server is right to refuse it.
                notes << QString("NO_TARGET: %1").arg(name);
                refusedStack.insert(top->getId());
                return;
            }
            if (resolveCode != Response::RespOk) {
                notes << QString("RESOLVE_REFUSED: %1 code %2%3")
                                .arg(name)
                                .arg(int(lastCode))
                                .arg(lastRefusalReason.isEmpty() ? QString(": no reason sent") : ": " + lastRefusalReason);
                refusedStack.insert(top->getId());
                return;
            }
            if (probe) {
                probeResolve(topSeat, resolve, name, pre, rngBefore, promptsBefore, false,
                             topInfo.ability_token() ? int(topInfo.ability_source_id()) : -1, int(topInfo.ability_index()));
            }
        }
    }

    void combat(int me)
    {
        QList<int> opponents;
        for (int i = 1; i < SEATS; ++i) {
            const int s = (me + i) % SEATS;
            if (!players[s]->getConceded()) {
                opponents << s;
            }
        }
        if (opponents.isEmpty()) {
            return;
        }
        newPhase(DECLARE_ATTACKERS);
        int next = 0;
        std::set<int> attacked; // in seat order: a seed replays the same game
        QList<QPair<int, int>> attackers; // (defender seat, attacker card id)
        // A copy: getCards() is the zone's live list, which every command below may change or reallocate.
        const QList<Server_Card *> myPermanents = zone(me, ZoneNames::TABLE)->getCards();
        for (Server_Card *card : myPermanents) {
            if (!zone(me, ZoneNames::TABLE) || !zone(me, ZoneNames::TABLE)->getCards().contains(card)) {
                continue; // it left the battlefield (and may be gone) since the copy
            }
            const CardFacts f = facts.value(card->getName());
            if (!f.isCreature || card->getTapped() || card->getSummoningSick()) {
                continue;
            }
            if (adversarial() && coin(35)) {
                continue; // holds this one back: attacks are split between some creatures and some opponents
            }
            const int defender = adversarial() ? opponents[pickIndex(int(opponents.size()))] : opponents[next++ % opponents.size()];
            GameCommand c;
            auto *cmd = c.MutableExtension(Command_DeclareAttacker::ext);
            cmd->set_card_id(card->getId());
            cmd->set_defender_player_id(players[defender]->getPlayerId());
            cmd->set_defender_card_id(-1);
            if (send(me, c, QString("attack %1 -> %2").arg(card->getName(), seatName(defender))) == Response::RespOk) {
                attacked.insert(defender);
                attackers << qMakePair(defender, card->getId());
                ++result.attacks;
            }
        }
        if (attacked.empty()) {
            return;
        }
        GameCommand confirm;
        auto *cc = confirm.MutableExtension(Command_ConfirmCombat::ext);
        cc->set_step(Command_ConfirmCombat::ATTACKERS);
        cc->set_unconfirm(false);
        send(me, confirm, "confirm attackers");
        newPhase(DECLARE_BLOCKERS);
        for (int defender : attacked) {
            if (adversarial()) {
                // Odd blocks: each untapped creature of the defender blocks a random attacker aimed at it, or not.
                QList<int> mine;
                for (const auto &a : attackers) {
                    if (a.first == defender) {
                        mine << a.second;
                    }
                }
                const QList<Server_Card *> theirPermanents = zone(defender, ZoneNames::TABLE)->getCards();
                for (Server_Card *blocker : theirPermanents) {
                    if (!zone(defender, ZoneNames::TABLE) ||
                        !zone(defender, ZoneNames::TABLE)->getCards().contains(blocker)) {
                        continue;
                    }
                    if (!facts.value(blocker->getName()).isCreature || blocker->getTapped() || mine.isEmpty() || coin(50)) {
                        continue;
                    }
                    GameCommand b;
                    auto *bc = b.MutableExtension(Command_DeclareBlocker::ext);
                    bc->set_card_id(blocker->getId());
                    bc->set_attacker_player_id(players[me]->getPlayerId());
                    bc->set_attacker_card_id(mine[pickIndex(int(mine.size()))]);
                    send(defender, b, "adversarial block with " + blocker->getName());
                }
            }
            GameCommand blocks; // first legal choice: no blocks
            auto *bc = blocks.MutableExtension(Command_ConfirmCombat::ext);
            bc->set_step(Command_ConfirmCombat::BLOCKERS);
            bc->set_unconfirm(false);
            send(defender, blocks, "no blocks");
        }
        newPhase(COMBAT_DAMAGE);
        GameCommand damage;
        damage.MutableExtension(Command_DealCombatDamage::ext);
        const bool probe = sampleProbe();
        Dump pre;
        const quint64 rngBefore = seededRng.calls;
        const int promptsBefore = promptsAnswered;
        if (probe) {
            pre = dumpState();
        }
        if (send(me, damage, "combat damage") == Response::RespOk && probe) {
            probeResolve(me, damage, "combat damage", pre, rngBefore, promptsBefore, true);
        }
        answerPrompts();
        resolveStack();
    }

    // ----- invariants ----------------------------------------------------------------------------------------------

    /// Cadence gate (--invariants): "every" checks after each command (parity once per phase), "turn" and "end" wait
    /// for checkpoint().
    void checkInvariants(bool parity)
    {
        if (opt.invariants == "every") {
            runInvariants(parity);
        }
    }

    /// Called after each turn (@p endOfGame false) and once when the game stops (true).
    void checkpoint(bool endOfGame)
    {
        if (opt.invariants == "every") {
            if (endOfGame) {
                runInvariants(true);
            }
        } else if (opt.invariants == "turn" || endOfGame) {
            runInvariants(true);
        }
    }

    void runInvariants(bool parity)
    {
        if (failed || !game || !game->getGameStarted()) {
            return;
        }
        ++result.invariantChecks;
        static const bool trace = qEnvironmentVariableIsSet("SIM_TRACE");
        if (trace) std::cerr << "inv2" << std::endl;
        checkConservation();
        if (trace) std::cerr << "inv3" << std::endl;
        checkLifecycle();
        if (parity) {
            ++result.parityChecks;
            if (trace) std::cerr << "inv4" << std::endl;
            checkParity();
        }
    }

    static bool ephemeral(const Server_Card *card)
    {
        return gameinv::ephemeral(card);
    }

    /// Fails the run with a "<rule>|<text>" violation from game_invariants.h.
    bool failViolation(const QString &violation)
    {
        if (violation.isEmpty()) {
            return false;
        }
        fail(violation.section('|', 0, 0), violation.section('|', 1));
        return true;
    }

    /// Which cards differ from the seat's deck: "missing X (now B.table), extra Y in A.grave". Names first, so the
    /// ledger's 200-char signature carries them.
    QString conservationDiff(int seat) const
    {
        QMap<QString, int> have;
        QStringList extras;
        const auto owned = gameinv::ownedCards(players, SEATS, seat);
        for (const auto &entry : owned) {
            ++have[entry.first->getName()];
        }
        QMap<QString, int> want = decks[seat].counts;
        QStringList missing;
        for (auto it = want.begin(); it != want.end(); ++it) {
            for (int k = have.value(it.key()); k < it.value(); ++k) {
                QString where;
                for (int o = 0; o < SEATS && where.isEmpty(); ++o) {
                    for (Server_CardZone *z : players[o]->getZones()) {
                        for (Server_Card *card : z->getCards()) {
                            if (card->getName() == it.key() && o != seat) {
                                where = QString(" (now %1.%2)").arg(QChar('A' + o)).arg(z->getName());
                            }
                        }
                    }
                }
                missing << it.key() + where;
            }
        }
        for (auto it = have.begin(); it != have.end(); ++it) {
            for (int k = want.value(it.key()); k < it.value(); ++k) {
                QString zoneName;
                for (const auto &entry : owned) {
                    if (entry.first->getName() == it.key()) {
                        zoneName = entry.second->getName();
                    }
                }
                extras << QString("%1 in %2.%3").arg(it.key(), QChar('A' + seat)).arg(zoneName);
            }
        }
        QStringList parts;
        if (!missing.isEmpty()) {
            parts << "missing " + missing.join(", ");
        }
        if (!extras.isEmpty()) {
            parts << "extra " + extras.join(", ");
        }
        return parts.isEmpty() ? QString("same names, different count") : parts.join("; ");
    }

    /// Invariant 2: every non-token card of an owner is in exactly one of that owner's zones, and the pointers agree.
    void checkConservation()
    {
        if (failViolation(gameinv::pointerViolation(players, SEATS))) {
            return;
        }
        for (int i = 0; i < SEATS && !failed; ++i) {
            if (players[i]->getConceded()) {
                continue;
            }
            const int count = gameinv::cardCount(players, SEATS, i);
            if (count != initialCards[i]) {
                fail("2 card conservation", QString("seat %1: %2 (%3 non-token cards, started with %4)\n%5")
                                                .arg(seatName(i), conservationDiff(i))
                                                .arg(count)
                                                .arg(initialCards[i])
                                                .arg(board()));
                return;
            }
        }
    }

    /// Invariant 3: nothing off the battlefield keeps battlefield-only state.
    void checkLifecycle()
    {
        failViolation(gameinv::lifecycleViolation(players, SEATS, exileCounterTypes));
    }

    /// Invariant 4: the reconnect snapshot each seat would get matches the live state and hides what it must.
    void checkParity()
    {
        QSet<int> livePlayers;
        for (int i = 0; i < SEATS; ++i) {
            livePlayers.insert(players[i]->getPlayerId());
        }
        for (int viewer = 0; viewer < SEATS && !failed; ++viewer) {
            if (players[viewer]->getConceded()) {
                continue;
            }
            const Event_GameStateChanged snap = SimGameAccess::snapshot(game, players[viewer], false);
            // Opened after the snapshot, which had its own: the live cards are worked out again, once per viewer.
            const serverrules::BoardEvalScope evalScope(game, server.library);
            for (const ServerInfo_Player &sp : snap.player_list()) {
                const int seat = seatByPlayerId(sp.properties().player_id());
                if (seat < 0) {
                    continue;
                }
                for (const ServerInfo_Zone &sz : sp.zone_list()) {
                    const bool hidden = QString::fromStdString(sz.name()) == ZoneNames::HAND ||
                                        QString::fromStdString(sz.name()) == ZoneNames::DECK;
                    if (hidden && seat != viewer) {
                        for (const ServerInfo_Card &c : sz.card_list()) {
                            if (!c.name().empty() || !c.active_face().empty()) {
                                fail("4 snapshot privacy", QString("seat %1's snapshot shows '%2' in %3's %4").arg(seatName(viewer), QString::fromStdString(c.name()), seatName(seat), QString::fromStdString(sz.name())));
                                return;
                            }
                        }
                    }
                    if (QString::fromStdString(sz.name()) != ZoneNames::TABLE || players[seat]->getConceded()) {
                        continue;
                    }
                    for (const ServerInfo_Card &c : sz.card_list()) {
                        Server_Card *live = zone(seat, ZoneNames::TABLE)->getCard(c.id());
                        if (!live) {
                            fail("4 snapshot parity", QString("snapshot has card id %1 on %2's table that does not exist").arg(c.id()).arg(seatName(seat)));
                            return;
                        }
                        ServerInfo_Card expect;
                        live->getInfo(&expect);
                        if (c.tapped() != expect.tapped() || c.damage() != expect.damage() ||
                            c.counter_list_size() != expect.counter_list_size() || c.active_face() != expect.active_face() ||
                            c.copy_of() != expect.copy_of() || c.summoning_sick() != expect.summoning_sick() ||
                            c.eot_buffs() != expect.eot_buffs() || c.ability_token() != expect.ability_token() ||
                            c.ability_source_id() != expect.ability_source_id() || c.tapped() != live->getTapped() ||
                            c.damage() != live->getDamage()) {
                            fail("4 snapshot parity", QString("%1#%2 on %3's table differs between the snapshot and the live card").arg(live->getName()).arg(live->getId()).arg(seatName(seat)));
                            return;
                        }
                    }
                }
            }
            if (snap.has_pending_prompt() && !livePlayers.contains(snap.pending_prompt().responder_player_id())) {
                fail("4 snapshot parity", "pending prompt names a responder that is not a player");
                return;
            }
            for (const auto &attack : snap.combat().attack()) {
                if (!livePlayers.contains(attack.attacker_player_id()) || !livePlayers.contains(attack.defender_player_id())) {
                    fail("4 snapshot parity", "combat references a player that does not exist");
                    return;
                }
                const int seat = seatByPlayerId(attack.attacker_player_id());
                if (seat >= 0 && !players[seat]->getConceded() && zone(seat, ZoneNames::TABLE) && !zone(seat, ZoneNames::TABLE)->getCard(attack.attacker_card_id())) {
                    fail("4 snapshot parity", "combat names an attacker that is not on the battlefield");
                    return;
                }
            }
            for (const StackEntry &e : snap.stack_order()) {
                const int seat = seatByPlayerId(e.player_id());
                if (seat < 0 || !zone(seat, ZoneNames::STACK) || !zone(seat, ZoneNames::STACK)->getCard(e.card_id())) {
                    fail("4 snapshot parity", "stack order names a card that is not on a stack");
                    return;
                }
            }
        }
    }
};

// ----- suites ---------------------------------------------------------------------------------------------------------

QStringList tierADecks()
{
    QStringList out;
    for (const char *k : {"a", "b", "c", "d"}) {
        out << QString("%1/fixtures/decks/sim_pod_%2.cod").arg(g_sourceDir, k);
    }
    return out;
}

QStringList tierBDecks()
{
    QStringList out;
    for (const char *k : {"triggers", "counters", "impulse", "combat"}) {
        out << QString("%1/decks/pod_%2.cod").arg(g_sourceDir, k);
    }
    return out;
}

/// One game's telemetry as JSON (fields are described in docs/sim-telemetry.md).
QJsonObject telemetryOf(const Options &opt, const Result &r, const QString &tier)
{
    QJsonObject o;
    o["tier"] = tier;
    o["seed"] = QString::number(opt.seed);
    o["turns_requested"] = opt.turns;
    o["policy"] = opt.policy;
    o["probe_undo"] = opt.probeUndo;
    o["invariants"] = opt.invariants;
    o["result"] = r.error.isEmpty() ? "pass" : "fail";
    o["error"] = r.error.left(400);
    o["turns_played"] = r.turnsPlayed;
    o["spells_cast"] = r.spellsCast;
    o["attacks"] = r.attacks;
    o["wall_ms"] = double(r.wallMs);
    o["invariant_checks"] = r.invariantChecks;
    o["parity_checks"] = r.parityChecks;
    QJsonObject mana;
    mana["taps"] = r.manaTaps;
    mana["produced"] = r.manaProduced;
    mana["spent"] = r.manaSpent;
    mana["floating_lost"] = r.manaFloatingLost;
    mana["tap_refused"] = r.tapRefused;
    mana["pay_refused"] = r.payRefused;
    mana["refusals"] = QJsonArray::fromStringList(r.refusals);
    o["mana"] = mana;
    QJsonObject probe;
    probe["resolve"] = r.probesResolve;
    probe["combat_damage"] = r.probesCombatDamage;
    probe["attack"] = r.probesAttack;
    probe["mana"] = r.probesMana;
    probe["undo_refused"] = r.probeUndoRefused;
    probe["undo_partial"] = r.probeUndoPartial;
    probe["rewind_votes"] = r.probeRewindVotes;
    probe["prompt_undo_warnings"] = QJsonArray::fromStringList(r.promptUndoWarnings);
    probe["xfails"] = QJsonArray::fromStringList(r.xfails);
    o["probe"] = probe;
    o["adversarial_responses"] = r.cardsCastAdversarial;
    return o;
}

void emitTelemetry(const Options &opt, const Result &r, const QString &tier)
{
    const QByteArray line = QJsonDocument(telemetryOf(opt, r, tier)).toJson(QJsonDocument::Compact);
    std::cout << "[  TELEMETRY ] " << line.toStdString() << std::endl;
    if (!g_telemetry.isEmpty()) {
        QFile f(g_telemetry);
        if (f.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
            f.write(line + "\n");
        }
    }
}


// ----- issue ledger and scenario emitter (--ledger, --emit-scenario) --------------------------------------------------

struct Issue
{
    QString id;      ///< short hash of the signature
    QString cls;     ///< outcome class
    QString api;     ///< Forge API of the ability involved (best effort)
    QString detail;  ///< normalized detail
};

/// Strips what differs between cards and runs: the card's name, "Name#id", digits and extra blanks.
QString normalizeDetail(const QString &detail, const QString &card)
{
    QString d = detail;
    d.remove(QRegularExpression("goo\\.gle/debug\\w*")); // protobuf DebugString markers (debugstr/debugonly) vary between builds
    d.replace(QRegularExpression(":\\s*[^:]*?#\\d+(?= in )"), ": <card>"); // "3 lifecycle hygiene: <any name>#12 in A's rfg"
    // any card being copied, not only the probed one
    d.replace(QRegularExpression("(?<=: )[^:]+(?= is leaving the battlefield)"), "<card>");
    d.replace(card, "<card>");
    d.replace("Grizzly Bears", "<card>");
    d.remove(QRegularExpression("#\\d+"));
    d.remove(QRegularExpression("\\d+"));
    return d.replace(QRegularExpression("\\s+"), " ").trimmed();
}

/// The API of the ability the finding is about: a granted ability's key names it, else the script's first ability line.
QString apiOf(const Options &opt, const Result &r)
{
    const int step = r.findingStep >= 0 ? r.findingStep : int(r.probeSteps.size()) - 1;
    if (step >= 0 && step < r.probeSteps.size() && r.probeSteps[step].contains("key")) {
        QString name = r.probeSteps[step]["key"].toString().section(':', -1);
        name.remove(QRegularExpression("^(AB|SP|DB)"));
        return name;
    }
    const QRegularExpressionMatch m =
        QRegularExpression("(?:^|\\n)\\s*(?:A:)?(?:SP|AB|DB)\\$\\s*(\\w+)").match(readFile(opt.cards + "/" + scriptFile(opt.probeCard)));
    return m.hasMatch() ? m.captured(1) : QString("unknown");
}

Issue issueOf(const Options &opt, const Result &r)
{
    Issue is;
    is.cls = r.outcome;
    is.api = apiOf(opt, r);
    is.detail = normalizeDetail(r.outcomeDetail, opt.probeCard);
    // the raw detail is cut at 400 chars before normalizing, so its length varies with digits stripped: hash a fixed prefix
    is.id = QString::fromLatin1(QCryptographicHash::hash((is.cls + "|" + is.api + "|" + is.detail.left(200)).toUtf8(), QCryptographicHash::Sha1).toHex().left(8));
    return is;
}

/// Line-shape keys of the cards named in CARD_SHAPES_TSV rows (samples column), at most 8.
QJsonArray shapesOf(const QString &card)
{
    QJsonArray out;
    if (g_shapes.isEmpty()) {
        return out;
    }
    const QStringList lines = readFile(g_shapes).split('\n');
    for (int i = 1; i < lines.size() && out.size() < 8; ++i) {
        const QStringList cols = lines[i].trimmed().split('\t');
        if (cols.size() > 5) {
            for (const QString &sample : cols[5].split('|')) {
                if (sample.trimmed() == card) {
                    out << cols[0];
                    break;
                }
            }
        }
    }
    return out;
}

QString slug(const QString &s)
{
    QString out;
    for (const QChar c : s.toLower()) {
        out += c.isLetterOrNumber() ? c : QChar('-');
    }
    return out.replace(QRegularExpression("-+"), "-").remove(QRegularExpression("^-|-$"));
}

// ----- shrinking an emitted scenario ------------------------------------------------------------------------------------

/// Plays @p scenario through scenario_runner (which reports XFAIL with the failing step's error). Returns the failure key
/// ("(verb): normalized error", without the step number) or "" when it passes or cannot be run.
QString failureKey(const QJsonObject &scenario, const QString &card)
{
    static const QString dir = QDir::temp().filePath("sim_shrink_" + QString::number(QCoreApplication::applicationPid()));
    QDir().mkpath(dir);
    QFile f(dir + "/cand.json");
    if (!f.open(QIODevice::WriteOnly)) {
        return {};
    }
    QJsonObject o = scenario;
    o["xfail"] = "shrink"; // XFAIL reports the error; a pass is "remove xfail"
    f.write(QJsonDocument(o).toJson(QJsonDocument::Compact));
    f.close();
    QProcess p;
    p.start(g_scenarioRunner, {"--dir", dir, "--cards", g_cards});
    if (!p.waitForFinished(60000)) {
        p.kill();
        return {};
    }
    const QString out = QString::fromLocal8Bit(p.readAllStandardOutput());
    const QRegularExpressionMatch m = QRegularExpression("\\[  XFAIL   \\] [^:]*: step \\d+ (\\([^\\n]*)").match(out);
    return m.hasMatch() ? normalizeDetail(m.captured(1), card) : QString();
}

/// True when the first failure @p key of a scenario ("(verb): normalized error") is the finding it was written for
/// (class
/// @p cls, normalized detail @p detail) and not a mistake of the scenario itself: a step the runner cannot play ("no
/// card X in stack", "no offered trigger", an undo with nothing to undo) or a failure of another kind. An empty @p cls
/// skips the check.
bool failureFitsFinding(const QString &key, const QString &cls, const QString &detail)
{
    if (cls.isEmpty()) {
        return true;
    }
    static const QRegularExpression runnerSide(
        QStringLiteral("^\\([a-z_]+\\): (no card |no offered trigger|no prompt is open|no snapshot|no mana source|no "
                       "target |no arrow target"
                       "|no attacker|no blocker|no source|bad zone|no Forge script|expected a prompt)"));
    if (runnerSide.match(key).hasMatch()) {
        return false;
    }
    if (key.contains("no resolved spell to undo") && !detail.contains("no resolved spell to undo")) {
        return false;
    }
    if (cls == "undo_mismatch") {
        return key.contains("state differs from snapshot");
    }
    if (cls.startsWith("invariant:")) {
        return key.contains("invariant ") || key.contains("snapshot is not reproducible") || key.contains("reconnect");
    }
    if (cls == "support_mismatch") {
        // a refusal must give the finding's reason: the text after "code N" (digits are already stripped from both)
        for (const QString &lead : {QStringLiteral("command refused: code"),
                                    QStringLiteral("the command was accepted but refused to resolve: ")}) {
            const int at = key.indexOf(lead);
            if (at >= 0) {
                static const QRegularExpression codeDigits(QStringLiteral("^\\d*\\s*"));
                QString reason = key.mid(at + lead.size()).simplified();
                reason.remove(codeDigits); // "command refused: code 3 <reason>" (the key is trimmed, so it may end at "code")
                reason = reason.left(30);
                // a refused tap's notice reason is not in the finding's text: the tap is the finding's own step
                if (detail.contains("MANA_REFUSED")) {
                    return key.startsWith("(tap_for_mana):");
                }
                // an empty reason (a trimmed key) fits only the payment of an unpaid finding
                if (reason.isEmpty()) {
                    return detail.startsWith("unpaid") && key.startsWith("(pay_cost):");
                }
                return detail.contains(reason);
            }
        }
        return key.contains("tapped") || key.contains("expected");
    }
    return true;
}

/// Verbs that resolve, activate or attack: what an undo takes back and a resolve_offer answers.
bool stepMakesState(const QString &verb)
{
    return verb == "resolve" || verb == "resolve_offer" || verb == "activate" || verb == "declare_attacker" ||
           verb == "confirm_combat" || verb == "deal_combat_damage";
}

QJsonObject sizesOf(const QJsonObject &o)
{
    int entries = 0;
    for (const QString &seat : {"A", "B"}) {
        const QJsonObject zones = o["setup"].toObject()[seat].toObject();
        for (auto it = zones.begin(); it != zones.end(); ++it) {
            entries += it.value().toArray().size();
        }
    }
    return {{"cards", o["cards"].toArray().size()}, {"setup", entries}, {"steps", o["steps"].toArray().size()}};
}

/// Removes, one at a time, setup entries (opponent first, then your own, from the end of each zone), steps and unused
/// card names, keeping a removal only when the scenario still fails with the same key. At most @p cap scenario_runner
/// runs. Returns false when the unshrunk scenario does not reproduce, or (with @p cls) its first failure is not the
/// finding
/// @p cls / @p detail (nothing changed then); @p firstFailure gets that failure.
bool shrinkScenario(QJsonObject &o,
                    const QString &card,
                    int cap,
                    int *attempts,
                    const QString &cls = {},
                    const QString &detail = {},
                    QString *firstFailure = nullptr)
{
    const QString want = failureKey(o, card);
    *attempts = 1;
    if (firstFailure) {
        *firstFailure = want;
    }
    if (want.isEmpty() || !failureFitsFinding(want, cls, detail)) {
        return false;
    }
    // The steps a finding is about stay: an undo takes back a resolve, a resolve_offer answers what a resolve, an
    // activation or an attack put there. Dropping one leaves a scenario that fails for another reason (the same error
    // text, or none to compare).
    bool dependsOnSteps = false;
    for (const QJsonValue &v : o["steps"].toArray()) {
        const QString verb = v.toObject()["do"].toString();
        dependsOnSteps = dependsOnSteps || verb == "undo" || verb == "resolve_offer";
    }
    const QJsonObject before = sizesOf(o);
    bool changed = true;
    while (changed && *attempts < cap) {
        changed = false;
        // setup entries
        for (const QString &seat : {"B", "A"}) {
            QJsonObject setup = o["setup"].toObject();
            QJsonObject zones = setup[seat].toObject();
            for (const QString &zone : zones.keys()) {
                for (int i = zones[zone].toArray().size() - 1; i >= 0 && *attempts < cap; --i) {
                    QJsonArray arr = zones[zone].toArray();
                    const QJsonValue v = arr[i];
                    if (zone == "library_top") {
                        continue; // the library order is what a reveal-until effect finds
                    }
                    if (zone == "hand" && (v.isString() ? v.toString() : v.toObject()["name"].toString()) == card) {
                        continue; // the card under test
                    }
                    // Mana sources stay: without them a payment step "reproduces" a refusal that is only the missing lands.
                    const QString entry = v.isString() ? v.toString() : v.toObject()["name"].toString();
                    if (zone == "battlefield" && QStringList{"Plains", "Island", "Swamp", "Mountain", "Forest"}.contains(entry)) {
                        continue;
                    }
                    arr.removeAt(i);
                    QJsonObject z2 = zones;
                    z2[zone] = arr;
                    QJsonObject s2 = setup;
                    s2[seat] = z2;
                    QJsonObject cand = o;
                    cand["setup"] = s2;
                    ++*attempts;
                    if (failureKey(cand, card) == want) {
                        o = cand;
                        setup = s2;
                        zones = z2;
                        changed = true;
                    }
                }
            }
        }
        // steps
        for (int i = o["steps"].toArray().size() - 1; i >= 0 && *attempts < cap; --i) {
            QJsonArray steps = o["steps"].toArray();
            const QString verb = steps[i].toObject()["do"].toString();
            if (verb == "tap_for_mana" || verb == "pay_cost" || verb == "set_counter" || verb == "create_arrow" || (verb == "undo" && steps[i].toObject()["what"].toString() == "mana")) {
                continue; // the payment and the counters the probe set are part of the state, not noise
            }
            if (steps[i].toObject().contains("expect") || verb == "snapshot" || verb == "assert_reconnect_parity") {
                continue; // what the scenario checks, and the snapshot a check compares with
            }
            if (dependsOnSteps && stepMakesState(verb)) {
                continue; // the resolve, activation or attack an undo or resolve_offer depends on
            }
            steps.removeAt(i);
            QJsonObject cand = o;
            cand["steps"] = steps;
            ++*attempts;
            if (failureKey(cand, card) == want) {
                o = cand;
                changed = true;
            }
        }
    }
    // card names no setup entry or step mentions any more
    const QString text = QString::fromUtf8(QJsonDocument(QJsonObject{{"setup", o["setup"]}, {"steps", o["steps"]}}).toJson(QJsonDocument::Compact));
    QJsonArray cards;
    for (const QJsonValue &c : o["cards"].toArray()) {
        if (c.isString() ? text.contains("\"" + c.toString() + "\"") || text.contains("\"" + c.toString() + "#") : true) {
            cards << c;
        }
    }
    if (cards.size() < o["cards"].toArray().size() && *attempts < cap) {
        QJsonObject cand = o;
        cand["cards"] = cards;
        ++*attempts;
        if (failureKey(cand, card) == want) {
            o = cand;
        }
    }
    o["shrunk_from"] = before;
    return true;
}

/// Writes the scenario for @p is into @p dir unless a file for the signature exists. Returns its path, or "" with @p why.
QString emitScenario(const Options &opt, const Result &r, const QString &policy, const Issue &is, const QString &dir, QString *why)
{
    const QDir d(dir);
    const QStringList existing = d.entryList({"*-" + is.id + ".json"});
    if (!existing.isEmpty()) {
        return d.filePath(existing.first());
    }
    QList<QJsonObject> steps = r.probeSteps;
    if (steps.isEmpty() || r.probeStart.isEmpty()) {
        *why = "no steps recorded";
        return {};
    }
    const QString cls = r.outcome;
    if (cls == "support_mismatch") {
        const int at = qBound(0, r.findingStep, int(steps.size()) - 1);
        steps = steps.mid(0, at + 1);
        QJsonObject expect;
        expect["accepted"] = true; // not refused, and no RESOLVE_REFUSED notice
        if (r.outcomeDetail.contains("{T} was not paid")) {
            expect["cards"] = QJsonArray{QJsonObject{{"name", steps[at]["card"].toString()}, {"zone", "battlefield"}, {"tapped", true}}};
        }
        steps[at]["expect"] = expect;
    } else if (cls == "invariant:2" || cls == "invariant:3") {
        steps.last()["expect"] = QJsonObject{{"invariants", true}};
    } else if (cls == "invariant:4") {
        steps << QJsonObject{{"do", "assert_reconnect_parity"}};
    } else if (cls == "undo_mismatch") {
        // Snapshot before each undone step; each undo must bring that state back.
        int snap = 0;
        for (int i = 0; i < steps.size(); ++i) {
            if (steps[i]["do"].toString() != "undo") {
                continue;
            }
            const bool mana = steps[i]["what"].toString() == "mana";
            int j = i - 1;
            while (j >= 0 && !(mana ? steps[j]["do"].toString() == "tap_for_mana" : steps[j]["do"].toString().startsWith("resolve"))) {
                --j;
            }
            if (j < 0) {
                continue;
            }
            const QString name = "before-" + QString::number(++snap);
            steps[i]["expect"] = QJsonObject{{"matches_snapshot", name}};
            steps.insert(j, QJsonObject{{"do", "snapshot"}, {"name", name}});
            ++i;
        }
    } else {
        *why = "class " + cls + " has no scenario form";
        return {};
    }
    QJsonArray stepArray;
    for (const QJsonObject &s : steps) {
        stepArray << s;
    }
    const QString name = slug(opt.probeCard) + "-" + slug(cls) + "-" + is.id;
    QJsonObject o;
    o["name"] = name;
    o["origin"] = QString("found by sim_runner --probe-card \"%1\" --policy %2 --seed %3%4: %5 (%6)")
                      .arg(opt.probeCard, policy, QString::number(opt.seed), opt.probeLore ? QString(" --probe-lore %1").arg(opt.probeLore) : QString(),
                           cls, r.outcomeDetail.left(160));
    o["xfail"] =
        is.id + " " + cls + " (" + opt.probeCard + "): " + r.outcomeDetail.simplified().left(150);
    o["cards"] = r.probeStart["cards"];
    o["setup"] = r.probeStart["setup"];
    o["steps"] = stepArray;
    {
        // scenario_runner loads only the token scripts a scenario lists; take them from the probed card's script
        QStringList tokens;
        const QString text = readFile(opt.cards + "/" + scriptFile(opt.probeCard));
        QRegularExpressionMatchIterator it = QRegularExpression("TokenScript\\$\\s*([A-Za-z0-9_,]+)").globalMatch(text);
        while (it.hasNext()) {
            for (const QString &t : it.next().captured(1).split(',', Qt::SkipEmptyParts)) {
                if (!tokens.contains(t)) {
                    tokens << t;
                }
            }
        }
        if (!tokens.isEmpty()) {
            o["tokens"] = QJsonArray::fromStringList(tokens);
        }
    }
    if (!r.probeSkipped.isEmpty()) {
        o["skipped_commands"] = QJsonArray::fromStringList(r.probeSkipped);
    }
    const QString detail = normalizeDetail(r.outcomeDetail, opt.probeCard);
    QString firstFailure;
    if (!g_noShrink) {
        int attempts = 0;
        if (!shrinkScenario(o, opt.probeCard, 200, &attempts, cls, detail, &firstFailure)) {
            *why = firstFailure.isEmpty()
                       ? "the emitted scenario does not reproduce under scenario_runner (" + g_scenarioRunner + ")"
                       : "the emitted scenario fails for another reason than the finding: " + firstFailure.left(160);
            return {};
        }
        std::cerr << "shrunk " << name.toStdString() << " in " << attempts << " runs" << std::endl;
    } else {
        firstFailure = failureKey(o, opt.probeCard);
        if (firstFailure.isEmpty() || !failureFitsFinding(firstFailure, cls, detail)) {
            *why = "the emitted scenario does not reproduce the finding (" + firstFailure.left(160) + ")";
            return {};
        }
    }
    QDir().mkpath(dir);
    const QString path = d.filePath(name + ".json");
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) {
        *why = "cannot write " + path;
        return {};
    }
    f.write(QJsonDocument(o).toJson(QJsonDocument::Indented));
    return path;
}

/// The repository root, taken from the ledger path (<repo>/tests/sim/issues.jsonl); scenario paths are stored relative to it.
QString repoRelative(const QString &path)
{
    const QDir root(QFileInfo(g_ledger).absoluteDir().absoluteFilePath("../.."));
    const QString rel = root.relativeFilePath(QFileInfo(path).absoluteFilePath());
    return rel.startsWith("..") ? path : rel;
}

/// Merges one probe into the ledger (JSON lines, one entry per signature id).
void updateLedger(const Options &opt, const Issue &is, const QString &policy, const QString &scenarioPath)
{
    QList<QJsonObject> entries;
    for (const QString &line : readFile(g_ledger).split('\n', Qt::SkipEmptyParts)) {
        entries << QJsonDocument::fromJson(line.toUtf8()).object();
    }
    const QString now = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
    QJsonObject *e = nullptr;
    for (QJsonObject &x : entries) {
        if (x["id"].toString() == is.id) {
            e = &x;
        }
    }
    if (!e) {
        entries << QJsonObject{{"id", is.id}, {"class", is.cls}, {"api", is.api}, {"detail", is.detail}, {"count", 0}, {"first_seen", now}};
        e = &entries.last();
    }
    (*e)["count"] = (*e)["count"].toInt() + 1;
    (*e)["last_seen"] = now;
    QJsonArray cards = (*e)["cards"].toArray();
    bool known = false;
    for (const QJsonValue &c : cards) {
        known = known || c.toString() == opt.probeCard;
    }
    if (!known && cards.size() < 5) {
        cards << opt.probeCard;
    }
    (*e)["cards"] = cards;
    QJsonArray shapes = (*e)["shapes"].toArray();
    for (const QJsonValue &k : shapesOf(opt.probeCard)) {
        bool have = false;
        for (const QJsonValue &h : shapes) {
            have = have || h == k;
        }
        if (!have && shapes.size() < 12) {
            shapes << k;
        }
    }
    (*e)["shapes"] = shapes;
    if (!e->contains("repro")) {
        (*e)["repro"] = QString("sim_runner --probe-card \"%1\" --policy %2 --seed %3%4")
                            .arg(opt.probeCard, policy, QString::number(opt.seed),
                                 opt.probeLore ? QString(" --probe-lore %1").arg(opt.probeLore) : QString());
    }
    if (!scenarioPath.isEmpty() && (*e)["scenario"].toString().isEmpty()) {
        (*e)["scenario"] = repoRelative(scenarioPath);
    } else if (QFileInfo((*e)["scenario"].toString()).isAbsolute()) {
        (*e)["scenario"] = repoRelative((*e)["scenario"].toString());
    }
    QFile f(g_ledger);
    if (f.open(QIODevice::WriteOnly | QIODevice::Text)) {
        for (const QJsonObject &x : entries) {
            f.write(QJsonDocument(x).toJson(QJsonDocument::Compact) + "\n");
        }
    }
}

/// One probe as a JSON line: card, policy, seed, outcome, detail and the commands sent (and, with the ledger,
/// the signature id and scenario file).
void emitProbe(const Options &opt, const Result &r, const QString &policy, const QJsonObject &extra = {})
{
    QJsonObject o = extra;
    o["card"] = opt.probeCard;
    o["policy"] = policy;
    o["seed"] = QString::number(opt.seed);
    o["lore"] = opt.probeLore;
    o["outcome"] = r.outcome;
    o["detail"] = r.outcomeDetail;
    o["rewind_votes"] = r.probeRewindVotes;
    o["commands"] = QJsonArray::fromStringList(r.probeCommands);
    o["triggers_fired"] = QJsonArray::fromStringList(r.triggersFired);
    o["triggers_silent"] = QJsonArray::fromStringList(r.triggersSilent);
    o["triggers_unexercised"] = QJsonArray::fromStringList(r.triggersUnexercised);
    const QByteArray line = QJsonDocument(o).toJson(QJsonDocument::Compact);
    std::cout << line.toStdString() << std::endl;
    if (!g_telemetry.isEmpty()) {
        QFile f(g_telemetry);
        if (f.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
            f.write(line + "\n");
        }
    }
}

Options podOptions(const QStringList &decks, const QString &cards, quint64 seed)
{
    Options opt;
    opt.decks = decks;
    opt.cards = cards;
    opt.seed = seed;
    opt.transcripts = g_transcripts;
    opt.policy = g_policy;
    opt.probeUndo = g_probeUndo;
    opt.probeRate = g_probeRate;
    opt.invariants = g_invariants;
    return opt;
}

Result runPod(const Options &opt, const QString &tier)
{
    Sim sim(opt);
    const Result r = sim.run();
    emitTelemetry(opt, r, tier);
    return r;
}

/// Suite 3 (sim-invariants): the same pods with --probe-undo and/or --policy adversarial. Opt in with SIM_SUITE3=1.
bool suite3Enabled()
{
    return qEnvironmentVariable("SIM_SUITE3") == "1";
}

class PodTest : public ::testing::TestWithParam<quint64>
{
};

TEST_P(PodTest, TierASyntheticPod)
{
    SKIP_UNDER_ADDRESS_SANITIZER("a game outlasts the test timeout");
    const Options opt = podOptions(tierADecks(), g_sourceDir + "/fixtures/cardsfolder", GetParam());
    const Result r = runPod(opt, "A");
    EXPECT_TRUE(r.error.isEmpty()) << r.error.toStdString() << "\nbundle: " << r.bundleDir.toStdString();
    EXPECT_GE(r.turnsPlayed, 2 * SEATS) << "the pod stopped early"; // a pod may end sooner by elimination
    EXPECT_GT(r.spellsCast, 0) << "the bot never cast a spell";
    if (opt.policy == "normal") {
        EXPECT_EQ(r.manaFailures, 0) << "mana source failures";
    }
    std::cout << "[  SIM     ] seed " << GetParam() << ": turns " << r.turnsPlayed << ", spells " << r.spellsCast
              << ", taps " << r.manaTaps << ", attacks " << r.attacks << std::endl;
}

TEST_P(PodTest, TierBRealCardPod)
{
    if (g_cards.isEmpty()) {
        if (qEnvironmentVariable("VERIFY_STRICT") == "1") {
            FAIL() << "no cards folder (FORGE_CARDSFOLDER or --cards); a skip is not a pass under VERIFY_STRICT=1";
        }
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    const Result r = runPod(podOptions(tierBDecks(), g_cards, GetParam()), "B");
    EXPECT_TRUE(r.error.isEmpty()) << r.error.toStdString() << "\nbundle: " << r.bundleDir.toStdString();
}

TEST_P(PodTest, Suite3ProbeUndoTierA)
{
    if (!suite3Enabled()) {
        GTEST_SKIP() << "SIM_SUITE3=1 enables the undo probe suite";
    }
    Options opt = podOptions(tierADecks(), g_sourceDir + "/fixtures/cardsfolder", GetParam());
    opt.probeUndo = true;
    const Result r = runPod(opt, "A");
    EXPECT_TRUE(r.error.isEmpty()) << r.error.toStdString() << "\nbundle: " << r.bundleDir.toStdString();
    EXPECT_GT(r.probesResolve + r.probesMana, 0) << "no probe ran";
}

TEST_P(PodTest, Suite3AdversarialTierA)
{
    if (!suite3Enabled()) {
        GTEST_SKIP() << "SIM_SUITE3=1 enables the adversarial suite";
    }
    Options opt = podOptions(tierADecks(), g_sourceDir + "/fixtures/cardsfolder", GetParam());
    opt.probeUndo = true;
    opt.policy = "adversarial";
    const Result r = runPod(opt, "A");
    EXPECT_TRUE(r.error.isEmpty()) << r.error.toStdString() << "\nbundle: " << r.bundleDir.toStdString();
}

TEST_P(PodTest, Suite3ProbeUndoTierB)
{
    if (!suite3Enabled() || g_cards.isEmpty()) {
        GTEST_SKIP() << "SIM_SUITE3=1 and FORGE_CARDSFOLDER enable the Tier B probe";
    }
    Options opt = podOptions(tierBDecks(), g_cards, GetParam());
    opt.probeUndo = true;
    const Result r = runPod(opt, "B");
    EXPECT_TRUE(r.error.isEmpty()) << r.error.toStdString() << "\nbundle: " << r.bundleDir.toStdString();
}

TEST(ShrinkerTest, FindingStepOfUnpaidSpellIsItsPayment)
{
    const QList<QJsonObject> steps{{{"do", "move"}}, {{"do", "tap_for_mana"}}, {{"do", "pay_cost"}}, {{"do", "undo"}, {"what", "mana"}}};
    EXPECT_EQ(findingStepFor(steps, "unpaid: PAY_REFUSED: Shock code 3 "), 2);
}

/// A refused mana tap's finding is the tap itself, not the move that undoes the spell afterwards.
TEST(ShrinkerTest, FindingStepOfRefusedTapIsTheTap)
{
    const QList<QJsonObject> steps{{{"do", "move"}}, {{"do", "tap_for_mana"}}, {{"do", "move"}}};
    EXPECT_EQ(findingStepFor(steps, "unpaid: MANA_REFUSED: code , A tapping # for G (X)"), 1);
}

/// A refusal the rules require is a limit of the probe, not a gap; the engine's own "by hand" gaps stay findings.
TEST(ProbeLimitTest, RefusalsTheRulesRequireAreProbeLimits)
{
    for (const QString &why :
         {"unpaid: PAY_REFUSED: X code Discard</Card> isn't there to pay with: pay by hand",
          "unpaid: PAY_REFUSED: X code X can't be cast in this phase",
          "unpaid: PAY_REFUSED: X code Y forbids casting X",
          "X refused, code 3: server: X can only be activated from the graveyard",
          "X refused, code 3: server: X can only be activated as a sorcery (your main phase, empty stack)",
          "X refused, code 3: server: X can only boast if it attacked this turn",
          "X refused, code 3: server: X can't be cast now (its condition is not met)",
          "RESOLVE_REFUSED: X code 3: no legal target for X",
          "RESOLVE_REFUSED: X code 3: this spell has no legal choice of modes",
          "RESOLVE_REFUSED: X code 3: this spell's targets must have different controllers; change an arrow"}) {
        EXPECT_TRUE(refusalIsByTheRules(why)) << why.toStdString();
    }
    for (const QString &why :
         {"RESOLVE_REFUSED: X code 3: this spell has no damage amount the server can read",
          "X refused, code 3: server: X can only be activated by hand: its activation limit can't be counted ",
          "RESOLVE_REFUSED: X code 3: not automated yet ()"}) {
        EXPECT_FALSE(refusalIsByTheRules(why)) << why.toStdString();
    }
}

/// "is not a legal target" stays a finding when the arrow came from the server's own legal-target list.
TEST(ProbeLimitTest, IllegalTargetFromServerListIsAFinding)
{
    const QString why = "RESOLVE_REFUSED: X code 3: Y is not a legal target (Z)";
    EXPECT_TRUE(refusalIsByTheRules(why));
    EXPECT_FALSE(refusalIsByTheRules(why, true));
    EXPECT_TRUE(refusalIsByTheRules("no legal target for X", true));
}

/// A refused multi-record undo is a partial rewind (probe limit); a refused single-record undo must change nothing.
TEST(ProbeLimitTest, RefusedMultiRecordUndoIsPartialRewind)
{
    EXPECT_TRUE(refusedUndoIsPartialRewind(2));
    EXPECT_TRUE(refusedUndoIsPartialRewind(5));
    EXPECT_FALSE(refusedUndoIsPartialRewind(1));
    EXPECT_FALSE(refusedUndoIsPartialRewind(0));
}

/// Command-log classification turns unlogged/late refusals into "refused" while skipping rules-required refusals,
/// arrow-drawing retries in resolveStack(), intermediate Command_PromptResponse candidate retries, and refused
/// Command_UndoResolve probes handled by probeResolve().
TEST(ProbeLimitTest, FirstProbeRefusalFiltersExpectedProbePaths)
{
    const QString okLine = "[t1 A main1] A [Command_ResolveCard.ext] { card_id: 42 }  # resolve Bear -> code 1";
    EXPECT_TRUE(firstProbeRefusal({okLine}).isEmpty());

    const QString byHand =
        "[t1 A main1] A [Command_ResolveCard.ext] { card_id: 42 }  # resolve Foo  [refused: resolve it by hand] -> code 11";
    EXPECT_EQ(firstProbeRefusal({okLine, byHand}), byHand);

    const QString code3Gap =
        "[t1 A main1] A [Command_ResolveCard.ext] { card_id: 42 }  # resolve Foo  [refused: not automated yet] -> code 3";
    EXPECT_EQ(firstProbeRefusal({code3Gap}), code3Gap);

    const QString bareCode11 =
        "[t1 A main1] A [Command_ResolveCard.ext] { card_id: 42 }  # resolve Foo -> code 11";
    EXPECT_EQ(firstProbeRefusal({bareCode11}), bareCode11);

    // Rules-required refusal is still ok; illegal target from the server's own list stays refused.
    const QString noTarget =
        "[t1 A main1] A [Command_ResolveCard.ext] { card_id: 42 }  # resolve Foo  [refused: no legal target for Foo] -> code 3";
    EXPECT_TRUE(firstProbeRefusal({noTarget}).isEmpty());

    const QString badServerTarget =
        "[t1 A main1] A [Command_ResolveCard.ext] { card_id: 42 }  # resolve Foo  [refused: Bar is not a legal target (Z)] -> code 3";
    EXPECT_TRUE(firstProbeRefusal({badServerTarget}, false).isEmpty());
    EXPECT_EQ(firstProbeRefusal({badServerTarget}, true), badServerTarget);

    // Arrow retry in resolveStack(): initial "draw an arrow" prompt is skipped when retried with "(arrow drawn)".
    const QString drawArrowPrompt =
        "[t1 A main1] A [Command_ResolveCard.ext] { card_id: 42 }  # resolve Foo  "
        "[refused: draw an arrow from this spell on the stack to its target, then resolve] -> code 11";
    const QString queryTargets =
        "[t1 A main1] A [Command_QueryValidTargets.ext] { card_id: 42 }  # query targets of the stack object -> code 1";
    const QString arrow =
        "[t1 A main1] A [Command_CreateArrow.ext] { start_card_id: 42 }  # arrow for the stack object -> code 1";
    const QString retryOk =
        "[t1 A main1] A [Command_ResolveCard.ext] { card_id: 42 }  # resolve Foo (arrow drawn) -> code 1";
    const QString retryRefused =
        "[t1 A main1] A [Command_ResolveCard.ext] { card_id: 42 }  # resolve Foo (arrow drawn)  "
        "[refused: resolve it by hand] -> code 11";
    EXPECT_TRUE(firstProbeRefusal({drawArrowPrompt, queryTargets, arrow, retryOk}).isEmpty());
    EXPECT_EQ(firstProbeRefusal({drawArrowPrompt, queryTargets, arrow, retryRefused}), retryRefused);
    EXPECT_EQ(firstProbeRefusal({drawArrowPrompt, queryTargets}), drawArrowPrompt);

    // Refused Command_UndoResolve probes have no [refused: ...] notice and are judged by probeResolve().
    const QString undoRefused =
        "[t1 A main1] A [Command_UndoResolve.ext] { }  # probe: undo Foo -> code 11";
    EXPECT_TRUE(firstProbeRefusal({okLine, undoRefused}).isEmpty());
    EXPECT_EQ(firstProbeRefusal({undoRefused, byHand}), byHand);
    const QString undoWithReason =
        "[t1 A main1] A [Command_UndoResolve.ext] { }  # probe: undo Foo  [refused: unexpected] -> code 11";
    EXPECT_EQ(firstProbeRefusal({undoWithReason}), undoWithReason);

    // Intermediate Command_PromptResponse candidate retries (e.g. PICK_TEXT nameFilter rejections) are skipped when a
    // contiguous non-cancel response for the same prompt_id succeeds with code 1.
    const QString pickTry1 =
        "[t1 A main1] A [Command_PromptResponse.ext] { prompt_id: 7 text: \"Lightning Bolt\" }  # prompt kind 5 -> code 11";
    const QString pickTry2 =
        "[t1 A main1] A [Command_PromptResponse.ext] { prompt_id: 7 text: \"UnknownCard\" }  # prompt kind 5 -> code 3";
    const QString pickTry3 =
        "[t1 A main1] A [Command_PromptResponse.ext] { prompt_id: 7 text: \"Grizzly Bears\" }  # prompt kind 5 -> code 1";
    const QString pickCancel =
        "[t1 A main1] A [Command_PromptResponse.ext] { prompt_id: 7 cancel: true }  # prompt kind 5 -> code 1";
    const QString otherPromptOk =
        "[t1 A main1] A [Command_PromptResponse.ext] { prompt_id: 8 text: \"Forest\" }  # prompt kind 5 -> code 1";
    const QString pickWithReason =
        "[t1 A main1] A [Command_PromptResponse.ext] { prompt_id: 7 option: 0 }  # prompt kind 1  "
        "[refused: resolve it by hand] -> code 11";
    const QString pickReasonNextOk =
        "[t1 A main1] A [Command_PromptResponse.ext] { prompt_id: 7 option: 1 }  # prompt kind 1 -> code 1";
    EXPECT_TRUE(firstProbeRefusal({pickTry1, pickTry3}).isEmpty());
    EXPECT_TRUE(firstProbeRefusal({pickTry1, pickTry2, pickTry3}).isEmpty());
    EXPECT_EQ(firstProbeRefusal({pickTry1, pickTry3, byHand}), byHand);
    EXPECT_EQ(firstProbeRefusal({pickTry1}), pickTry1);
    EXPECT_EQ(firstProbeRefusal({pickTry1, okLine, pickTry3}), pickTry1);
    EXPECT_EQ(firstProbeRefusal({pickTry1, otherPromptOk}), pickTry1);
    EXPECT_EQ(firstProbeRefusal({pickTry1, pickTry2, pickCancel}), pickTry1);
    EXPECT_EQ(firstProbeRefusal({pickWithReason, pickReasonNextOk}), pickWithReason);

    // Truncated at 400 characters.
    const QString longRefusal =
        "[t1 A main1] A [Command_ResolveCard.ext] { card_id: 42 }  # resolve Foo  [refused: " +
        QString(500, 'x') + "] -> code 11";
    EXPECT_EQ(firstProbeRefusal({longRefusal}).size(), 400);
}

/// A scenario that fails for another reason than the finding is not written.
TEST(ShrinkerTest, FailureMustBeTheFinding)
{
    EXPECT_FALSE(failureFitsFinding("(move): no card Foo in stack", "support_mismatch", "Foo refused"));
    EXPECT_FALSE(failureFitsFinding("(resolve_offer): no offered trigger from Foo", "support_mismatch",
                                    "attack trigger not offered"));
    EXPECT_FALSE(failureFitsFinding("(undo): command refused: code there is no resolved spell to undo", "undo_mismatch",
                                    "5 undo probe: state"));
    EXPECT_TRUE(failureFitsFinding("(undo): state differs from snapshot before- --- then", "undo_mismatch",
                                   "5 undo probe: state"));
    EXPECT_FALSE(failureFitsFinding("(undo): command refused: code x", "undo_mismatch", "5 undo probe: state"));
    EXPECT_TRUE(failureFitsFinding("(activate): command refused: code Foo can only boast", "support_mismatch",
                                   "Foo refused: Foo can only boast if it"));
    EXPECT_FALSE(failureFitsFinding("(activate): command refused: code other reason", "support_mismatch",
                                    "Foo refused: Foo can only boast if it"));
    EXPECT_TRUE(failureFitsFinding("(move): anything", "", ""));
    // a payment refusal's reason comes from the response issues; the key is trimmed
    EXPECT_TRUE(failureFitsFinding("(pay_cost): command refused: code 3 the pool has 0 G, not 1", "support_mismatch",
                                   "unpaid: PAY_REFUSED: X code 3 the pool has 0 G, not 1"));
    EXPECT_TRUE(failureFitsFinding("(pay_cost): command refused: code", "support_mismatch", "unpaid: PAY_REFUSED: X code 3 anything"));
    EXPECT_FALSE(failureFitsFinding("(pay_cost): command refused: code 3 the pool has 0 G, not 1", "support_mismatch",
                                    "unpaid: PAY_REFUSED: X code 3 something else"));
    // a refused tap fits only a MANA_REFUSED finding, and an empty reason fits no other step
    EXPECT_TRUE(failureFitsFinding("(tap_for_mana): command refused: code", "support_mismatch", "unpaid: MANA_REFUSED: code , A tapping # for G (X)"));
    EXPECT_TRUE(failureFitsFinding("(tap_for_mana): command refused: code 3 X is tapped", "support_mismatch", "unpaid: MANA_REFUSED: code , A tapping # for G (X)"));
    EXPECT_FALSE(failureFitsFinding("(move): command refused: code", "support_mismatch", "unpaid: MANA_REFUSED: code , A tapping # for G (X)"));
    EXPECT_FALSE(failureFitsFinding("(move): command refused: code", "support_mismatch", "X refused: something"));
    EXPECT_FALSE(failureFitsFinding("(tap_for_mana): command refused: code", "support_mismatch", "unpaid: PAY_REFUSED: X code 3 anything"));
    EXPECT_TRUE(stepMakesState("resolve"));
    EXPECT_TRUE(stepMakesState("activate"));
    EXPECT_FALSE(stepMakesState("set_phase"));
}

/// Invariant 3 lets a card keep the counters its own rules put on it in exile: the types the scripts name, read from
/// the script.
TEST(ShrinkerTest, ScriptCounterTypesAreReadFromTheScript)
{
    const QString script = "SVar:DBChange:DB$ ChangeZone | Destination$ Exile | WithCountersType$ HIT\n"
                           "SVar:TrigRemove:DB$ RemoveCounter | CounterType$ PAGE | ChoiceZone$ Exile\n"
                           "A:AB$ Draw | Cost$ SubCounter<3/LOYALTY> | Amount$ 1\n"
                           "K:etbCounter:P1P1:1\n"
                           "T:Mode$ ChangesZone | Execute$ TrigPut | CounterType$ P1P1 | Defined$ Self\n";
    EXPECT_EQ(gameinv::scriptCounterTypes(script), (QStringList{"HIT", "PAGE"}));
}

/// An earlier step fails, so dropping a later one leaves the failure as it was; a step that checks something must stay.
TEST(ShrinkerTest, KeepsStepsThatCheckSomething)
{
    if (!QFileInfo::exists(g_scenarioRunner)) {
        GTEST_SKIP() << "scenario_runner is not built";
    }
    const QString cards = g_cards;
    g_cards = QString(COCKATRICE_SOURCE_DIR) + "/tests/sim/fixtures/cardsfolder";
    const QJsonObject setup{{"active", "A"}, {"phase", "main1"}, {"A", QJsonObject{}}, {"B", QJsonObject{}}};
    const QJsonObject failing{{"do", "set_phase"}, {"phase", "main1"}, {"expect", QJsonObject{{"life", QJsonObject{{"A", 1}}}}}};
    const QJsonObject noise{{"do", "set_phase"}, {"phase", "main1"}};
    const QJsonObject check{{"do", "set_phase"}, {"phase", "main1"}, {"expect", QJsonObject{{"invariants", true}}}};
    const QJsonObject parity{{"do", "assert_reconnect_parity"}};
    QJsonObject o{{"name", "shrink-keeps-checks"}, {"cards", QJsonArray{}}, {"setup", setup},
                  {"steps", QJsonArray{failing, noise, check, parity}}};
    int attempts = 0;
    EXPECT_TRUE(shrinkScenario(o, "none", 50, &attempts));
    EXPECT_EQ(o["steps"].toArray(), (QJsonArray{failing, check, parity}));
    g_cards = cards;
}

/// The card probe as main() runs it for --probe-card (policy first), without the ledger or scenario output.
Result probeCardForTest(const QString &card)
{
    Options o;
    o.cards = g_cards;
    o.probeCard = g_probeName = card;
    o.policy = "normal";
    o.probeUndo = true;
    o.probeRate = 100;
    o.invariants = "every";
    o.transcripts = g_transcripts;
    Sim probe(o);
    return probe.run();
}

class TriggerProbeTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        if (g_cards.isEmpty()) {
            if (qEnvironmentVariable("VERIFY_STRICT") == "1") {
                FAIL() << "no cards folder (FORGE_CARDSFOLDER or --cards); a skip is not a pass under VERIFY_STRICT=1";
            }
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
    }
};

TEST_F(TriggerProbeTest, SoulWardenCreatureEntersFires)
{
    const Result r = probeCardForTest("Soul Warden");
    EXPECT_TRUE(r.triggersFired.contains("ChangesZone"))
        << r.outcome.toStdString() << ": " << r.outcomeDetail.toStdString();
    EXPECT_TRUE(r.triggersSilent.isEmpty()) << r.triggersSilent.join("; ").toStdString();
}

TEST_F(TriggerProbeTest, GuttersnipeSpellCastFires)
{
    const Result r = probeCardForTest("Guttersnipe");
    EXPECT_TRUE(r.triggersFired.contains("SpellCast"))
        << r.outcome.toStdString() << ": " << r.outcomeDetail.toStdString()
        << r.triggersUnexercised.join("; ").toStdString();
    EXPECT_TRUE(r.triggersSilent.isEmpty()) << r.triggersSilent.join("; ").toStdString();
}

TEST_F(TriggerProbeTest, PhyrexianArenaUpkeepFires)
{
    const Result r = probeCardForTest("Phyrexian Arena");
    EXPECT_TRUE(r.triggersFired.contains("Phase")) << r.outcome.toStdString() << ": " << r.outcomeDetail.toStdString()
                                                   << r.triggersUnexercised.join("; ").toStdString();
    EXPECT_TRUE(r.triggersSilent.isEmpty()) << r.triggersSilent.join("; ").toStdString();
}

/// Kambal's tokens never join a ChangesZoneAll batch (#4303, fix in #4328): trigger_silent today. The harness cannot
/// flip an expected finding, so either outcome passes and the verdict is printed.
TEST_F(TriggerProbeTest, KambalTokenTriggersAreKnownSilent)
{
    const Result r = probeCardForTest("Kambal, Profiteering Mayor");
    if (!r.triggersSilent.isEmpty()) {
        std::cout << "[  PROBE   ] Kambal: trigger_silent (expected until #4328): "
                  << r.triggersSilent.join("; ").toStdString() << std::endl;
        EXPECT_EQ(r.outcome, "trigger_silent");
    } else {
        std::cout << "[  PROBE   ] Kambal: triggers now fire (#4328 landed): make this check strict; fired "
                  << r.triggersFired.join(",").toStdString() << "; unexercised "
                  << r.triggersUnexercised.join("; ").toStdString() << std::endl;
    }
}

INSTANTIATE_TEST_SUITE_P(Seeds, PodTest, ::testing::Values(quint64(1), quint64(2), quint64(3)));

} // namespace

int main(int argc, char **argv)
{
    g_cards = qEnvironmentVariable("FORGE_CARDSFOLDER");
    g_scenarioRunner = QFileInfo(QString::fromLocal8Bit(argv[0])).absolutePath() + "/../scenarios/scenario_runner.exe";
    Options cli;
    bool single = false;
    std::vector<char *> rest;
    for (int i = 0; i < argc; ++i) {
        const QString arg = QString::fromLocal8Bit(argv[i]);
        auto next = [&]() { return i + 1 < argc ? QString::fromLocal8Bit(argv[++i]) : QString(); };
        if (arg == "--decks") {
            single = true;
            for (int k = 0; k < 4 && i + 1 < argc; ++k) {
                cli.decks << next();
            }
        } else if (arg == "--cards") {
            cli.cards = next();
            g_cards = cli.cards;
        } else if (arg == "--seed") {
            cli.seed = next().toULongLong();
        } else if (arg == "--turns") {
            cli.turns = next().toInt();
        } else if (arg == "--policy" || arg.startsWith("--policy=")) {
            cli.policy = arg.startsWith("--policy=") ? arg.mid(9) : next();
            g_policy = cli.policy;
        } else if (arg == "--probe-undo") {
            cli.probeUndo = g_probeUndo = true;
        } else if (arg == "--probe-rate") {
            cli.probeRate = g_probeRate = next().toInt();
        } else if (arg == "--invariants" || arg.startsWith("--invariants=")) {
            cli.invariants = arg.startsWith("--invariants=") ? arg.mid(13) : next();
            g_invariants = cli.invariants;
        } else if (arg == "--probe-card") {
            cli.probeCard = g_probeName = next();
            single = true;
        } else if (arg == "--probe-file") {
            g_probeFile = next();
        } else if (arg == "--probe-lore") {
            cli.probeLore = next().toInt();
        } else if (arg == "--ledger") {
            g_ledger = next();
        } else if (arg == "--emit-scenario") {
            g_emitDir = next();
        } else if (arg == "--no-attack") {
            cli.noAttack = true;
        } else if (arg == "--no-shrink") {
            g_noShrink = true;
        } else if (arg == "--scenario-runner") {
            g_scenarioRunner = next();
        } else if (arg == "--shapes") {
            g_shapes = next();
        } else if (arg == "--telemetry") {
            g_telemetry = next();
        } else if (arg == "--transcripts") {
            g_transcripts = next();
        } else {
            rest.push_back(argv[i]);
        }
    }
    if (single) {
        QString probePolicy = cli.policy;
        if (!cli.probeCard.isEmpty()) {
            // --policy first|alt: first legal answer, or the alternative one (the adversarial answers and targets)
            if (probePolicy == "normal") {
                probePolicy = "first";
            }
            if (probePolicy != "first" && probePolicy != "alt") {
                std::cerr << "--policy is first or alt with --probe-card" << std::endl;
                return 2;
            }
            cli.policy = probePolicy == "alt" ? "adversarial" : "normal";
            cli.probeUndo = true;
            cli.probeRate = 100;
            cli.invariants = "every";
            if (cli.cards.isEmpty()) {
                cli.cards = g_cards;
            }
        }
        if (cli.policy != "normal" && cli.policy != "adversarial") {
            std::cerr << "--policy is normal or adversarial" << std::endl;
            return 2;
        }
        if (cli.invariants != "every" && cli.invariants != "turn" && cli.invariants != "end") {
            std::cerr << "--invariants is every, turn or end" << std::endl;
            return 2;
        }
        cli.transcripts = g_transcripts;
        if (cli.cards.isEmpty()) {
            cli.cards = g_sourceDir + "/fixtures/cardsfolder";
        }
        if (!cli.probeCard.isEmpty()) {
            if (QString err; !resolveCardName(cli.probeCard, &err)) {
                std::cerr << "error: " << err.toStdString() << std::endl;
                return 2;
            }
            g_probeName = cli.probeCard;
            Sim probe(cli);
            const Result r = probe.run();
            QJsonObject extra;
            if (r.outcome != "ok" && r.outcome != "refused" && r.outcome != "manual" && r.outcome != "probe_limit" &&
                (!g_ledger.isEmpty() || !g_emitDir.isEmpty())) {
                const Issue is = issueOf(cli, r);
                QString scenario, why;
                if (!g_emitDir.isEmpty()) {
                    scenario = emitScenario(cli, r, probePolicy, is, g_emitDir, &why);
                    if (scenario.isEmpty()) {
                        std::cerr << "no scenario for " << is.id.toStdString() << ": " << why.toStdString() << std::endl;
                    }
                }
                if (!g_ledger.isEmpty()) {
                    updateLedger(cli, is, probePolicy, scenario);
                }
                extra["signature"] = is.id;
                extra["scenario"] = scenario;
            }
            emitProbe(cli, r, probePolicy, extra);
            return 0;
        }
        Sim sim(cli);
        const Result r = sim.run();
        emitTelemetry(cli, r, "single");
        if (!r.error.isEmpty()) {
            std::cerr << "FAILED: " << r.error.toStdString() << "\nbundle: " << r.bundleDir.toStdString() << std::endl;
            return 1;
        }
        std::cout << "ok: turns " << r.turnsPlayed << ", spells " << r.spellsCast << ", taps " << r.manaTaps
                  << ", attacks " << r.attacks << ", wall " << r.wallMs << " ms" << std::endl;
        return 0;
    }
    int restCount = int(rest.size());
    ::testing::InitGoogleTest(&restCount, rest.data());
    return RUN_ALL_TESTS();
}
