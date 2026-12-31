/** @file sim_env.h
 *  @brief The simulator's environment: flags, the seeded rng, the scripted server, card facts and decks.
 *  @ingroup Tests
 */

#ifndef SIM_ENV_H
#define SIM_ENV_H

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

/// Befriended by Server_Game: the reconnect snapshot is private, and Invariant 4 must read the real thing.
struct SimGameAccess
{
    static Event_GameStateChanged snapshot(Server_Game *game, Server_AbstractParticipant *viewer, bool omniscient)
    {
        return game->createGameStateChangedEvent(viewer, omniscient, false);
    }
};

namespace sim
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

extern QString g_sourceDir;      // set by CMake
extern QString g_cards;          // --cards / FORGE_CARDSFOLDER
extern QString g_transcripts;    // --transcripts
extern QString g_telemetry;      // --telemetry <file>: one JSON line appended per game
extern QString g_ledger;         // --ledger <file.jsonl>: issue ledger of the card probe (one entry per signature)
extern QString g_emitDir;        // --emit-scenario <dir>: write an xfail scenario_runner file for each new signature
extern QString g_scenarioRunner; // --scenario-runner <exe>: the scenario_runner that shrinking spawns (default: next to
                                 // the tests/ build tree)
extern bool g_noShrink;          // --no-shrink: write the emitted scenario as recorded
extern QString g_shapes; // --shapes <tsv>: CARD_SHAPES_TSV of card_shape_driver, to fill the ledger's shape keys
extern bool g_probeUndo;
extern QString g_policy;
extern QString g_invariants; // every | turn | end
extern int g_probeRate;      // percent of resolves / mana taps / combat damage steps that are probed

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

QString readFile(const QString &path);

extern QString g_probeFile; ///< --probe-file: script path (relative to the cards folder) for the --probe-card card
extern QString g_probeName; ///< the --probe-card name
QString scriptFileDerived(const QString &name);

/// A name for comparing: lower case, diacritics dropped.
QString foldName(const QString &s);

/// Every "Name:" line of a script, folded.
QStringList scriptNames(const QString &path);

/// Script whose Name: line matches @p name: the card's letter folder first, then the whole cardsfolder (indexed once).
QString findScriptByName(const QString &name);

/// Forge's script path for a card name: "Llanowar Elves" -> "l/llanowar_elves.txt". When that file does not exist
/// (double-faced, split, meld and adventure cards are named after every face; some names carry diacritics) the script
/// is found by its Name: line.
QString scriptFile(const QString &name);

/// A name for fuzzy matching: diacritics, case, hyphens, apostrophes, commas, spaces and other punctuation dropped.
QString looseName(const QString &s);

int editDistance(const QString &a, const QString &b);

/// Resolve a --probe-card name to a real card name. Exact "Name:" matches (the common case: one file read) are returned
/// untouched. Otherwise every script is scanned for a card whose name matches ignoring case, hyphens, apostrophes,
/// commas and extra spaces: one match is used (and noted on stderr), several or none is an error listing close names.
bool resolveCardName(QString &name, QString *error);

/// What the bot needs to know about a card to plan a play; read from its script text (the same text the server uses).
struct CardFacts
{
    int generic = 0;
    QList<QChar> colored; ///< W U B R G, one per symbol
    bool castable = true; ///< false for X, hybrid, Phyrexian and other costs the bot does not plan
    bool isLand = false;
    QString
        unplayable; ///< the card type that cannot be cast or played from a hand (Vanguard, Conspiracy, ...), else empty
    bool isCreature = false;
    bool hasTargets = false;
    bool sameCtrl = false;   ///< TargetsWithSameController$ True on the spell line
    bool diffCtrl = false;   ///< TargetsWithDifferentControllers$ / TargetsForEachPlayer$ True on the spell line
    bool xTargets = false;   ///< TargetMin$/TargetMax$ X: one target per point of X paid
    bool subTargets = false; ///< the targets sit in a SubAbility or a chosen mode, not on the spell's own line
    bool isInstant = false;
    int xCount = 0;   ///< X symbols in the mana cost (the bot plans them only under --policy adversarial)
    QString produces; ///< "" none, "Any", or a string of colour letters the mana ability adds (one mana)
    int cmc() const
    {
        return generic + int(colored.size());
    }
};

CardFacts parseFacts(const QString &name, const QString &script);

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
bool loadDeck(const QString &path, DeckFile &out, QString &error);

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
    QString probeCard;     ///< --probe-card: play one card alone (see runProbe)
    int probeLore = 0;     ///< --probe-lore N: set the cast permanent's lore counters to N once it is in play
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
    int manaProduced = 0;     ///< mana added to a pool by taps (pool total after minus before)
    int manaSpent = 0;        ///< mana removed from a pool by Command_PayCost
    int manaFloatingLost = 0; ///< mana still in a pool when a phase ended (the rules empty it)
    int tapRefused = 0;       ///< Command_TapForMana the server refused
    int payRefused = 0;       ///< Command_PayCost the server refused or answered "not paid"
    QStringList refusals;     ///< "MANA_REFUSED ..." / "PAY_NOT_PAID ..." lines, one per refusal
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
    int cardsCastAdversarial = 0; ///< spells cast out of turn or in response by the adversarial policy
    // Card probe (--probe-card)
    QString outcome;
    QString outcomeDetail;
    QStringList probeCommands;
    // Scenario recording (--emit-scenario): the start state and the commands as scenario_runner steps.
    QJsonObject probeStart; ///< {"cards": [...], "setup": {...}} at the first probe command
    QList<QJsonObject> probeSteps;
    QStringList probeSkipped;    ///< commands with no scenario verb
    int findingStep = -1;        ///< index into probeSteps of the step that raised the soft finding
    bool probeTruncated = false; ///< a seat other than A/B acted; later steps are not recorded
    // Trigger exercise (probeTriggers)
    QStringList triggersFired;       ///< "Mode" of the card's triggers the server offered after an event
    QStringList triggersSilent;      ///< "Mode detail" of triggers that never fired after every variant
    QStringList triggersUnexercised; ///< modes (or variants) the probe has no event for
};

extern const char *kPhaseNames[11];

} // namespace sim

#endif
