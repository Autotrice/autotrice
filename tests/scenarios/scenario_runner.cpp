/** @file scenario_runner.cpp
 *  @brief Plays data-driven scenario files (tests/scenarios/*.json) in-process against the real game code and the real
 *  Forge scripts. See tests/scenarios/README.md for the file format.
 *
 *  Usage: scenario_runner [--dir <scenarios>] [--cards <cardsfolder>] [--transcripts <dir>] [--gtest_filter=...]
 *  Without a cards folder (FORGE_CARDSFOLDER or --cards) every scenario is skipped; with VERIFY_STRICT=1 in the
 *  environment a missing cards folder is a failure instead, so verify.sh can never report a skip as a pass.
 *  ScenarioFiles.AllRegistered always runs and fails when no scenario was found or one could not be registered.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_counter.h"
#include "../sim/game_invariants.h"
#include "game/server_gap_recorder.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "game/server_stack_service.h"
#include "game/server_turn_service.h"
#include "libcockatrice/server/dev/servatrice_in_memory_database_interface.h"
#include "server.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <iostream>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QSet>
#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_query_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/command_shuffle.pb.h>
#include <libcockatrice/protocol/pb/response_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/response_combat_damage_plan.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_rewind_vote.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_player.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_keep_hand.pb.h>
#include <libcockatrice/protocol/pb/command_mulligan.pb.h>
#include <libcockatrice/protocol/pb/event_combat_changed.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <memory>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library


namespace
{

#ifdef COCKATRICE_SOURCE_DIR
QString g_dir = QString::fromUtf8(COCKATRICE_SOURCE_DIR) + QStringLiteral("/tests/scenarios"); // --dir overrides
#else
QString g_dir = QFileInfo(__FILE__).absolutePath(); // the source directory; --dir overrides
#endif
QString g_cards;
QString g_transcripts;

// Notice types any player was sent since the last command started (the runner's per-command log of notices).
static QSet<int> g_noticeTypes;
// The issues of the newest Event_CombatChanged ("combat does not check ..." advisories), "card id: reason".
static QStringList g_combatIssues;

class LowestRng : public RNG_Abstract
{
public:
    QList<int> next; ///< "random" key: the values the next draws take, each clamped to the asked range
    unsigned int rand(int min, int max) override
    {
        return static_cast<unsigned int>(next.isEmpty() ? min : qBound(min, next.takeFirst(), max));
    }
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                g_noticeTypes.insert(int(event.GetExtension(Event_GameLogNotice::ext).notice_type()));
            }
            if (event.HasExtension(Event_CombatChanged::ext)) {
                g_combatIssues.clear();
                for (const auto &issue : event.GetExtension(Event_CombatChanged::ext).combat().issue()) {
                    g_combatIssues << QString::fromStdString(issue.reason());
                }
            }
        }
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

/// "Name#2" -> "Name"
QString baseName(const QString &ref)
{
    const int hash = ref.indexOf('#');
    return hash < 0 ? ref : ref.left(hash);
}

/// Forge's script path for a card name: "Lieutenant Hikaru Sulu" -> "l/lieutenant_hikaru_sulu.txt".
QString forgeFile(const QString &name)
{
    QString out;
    for (const QChar c : name.toLower()) {
        if (c == ' ') {
            out += '_';
        } else if (c.isLetterOrNumber() || c == '_' || c == '-') {
            out += c;
        }
    }
    return out.left(1) + "/" + out + ".txt";
}

QString readFile(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

const char *zoneOf(const QString &name)
{
    static const QMap<QString, const char *> zones = {
        {"hand", ZoneNames::HAND},   {"battlefield", ZoneNames::TABLE}, {"table", ZoneNames::TABLE},
        {"stack", ZoneNames::STACK}, {"graveyard", ZoneNames::GRAVE},   {"exile", ZoneNames::EXILE},
        {"library", ZoneNames::DECK}, {"command", ZoneNames::COMMAND}};
    return zones.value(name, nullptr);
}

int phaseOf(const QString &name)
{
    static const QMap<QString, int> phases = {{"untap", 0},       {"upkeep", 1},          {"draw", 2},
                                              {"main1", 3},       {"begin_combat", 4},    {"declare_attackers", 5},
                                              {"declare_blockers", 6}, {"combat_damage", 7}, {"end_combat", 8},
                                              {"main2", 9},       {"end", 10}};
    return phases.value(name, -1);
}

/// One scenario run: a game with real scripts, a command driver and the assertions.
class ScenarioRun
{
public:
    explicit ScenarioRun(const QJsonObject &_scenario) : scenario(_scenario)
    {
    }

    ~ScenarioRun()
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    /// Plays the scenario; returns an empty string on success, else the first failure. The transcript is in log.
    QString play()
    {
        rng = &testRng;
        trace("load");
        if (const QString err = loadScripts(); !err.isEmpty()) {
            return err;
        }
        trace("start");
        nPlayers = qBound(2, scenario["players"].toInt(2), int(MAX_PLAYERS));
        for (int i = 0; i < nPlayers; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
        if (const QString err = startGame(); !err.isEmpty()) {
            return err;
        }
        trace("setup");
        if (const QString err = setup(); !err.isEmpty()) {
            return err;
        }
        trace("steps");
        const QJsonArray steps = scenario["steps"].toArray();
        for (int i = 0; i < steps.size(); ++i) {
            const QString err = step(steps[i].toObject(), i + 1);
            if (!err.isEmpty()) {
                return QString("step %1 (%2): %3").arg(i + 1).arg(steps[i].toObject()["do"].toString(), err);
            }
        }
        return {};
    }

    QStringList log;

private:
    static void trace(const char *what)
    {
        if (qEnvironmentVariableIsSet("VERIFY_TRACE")) {
            std::cerr << "trace: " << what << std::endl;
        }
    }
    QJsonObject scenario;
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    static constexpr int MAX_PLAYERS = 4; ///< seats A-D; a scenario with no "players" key seats two
    int nPlayers = 2;
    QStringList
        exileCounterTypes; ///< counter types the scenario's card scripts name (kept on exiled cards by their own rules)
    ServerInfo_User users[MAX_PLAYERS];
    QuietUserInterface *uis[MAX_PLAYERS] = {};
    Server_Game *game = nullptr;
    Server_Player *players[MAX_PLAYERS] = {};
    ResponseContainer rc{0};
    QMap<QString, QPair<int, int>> refs; ///< "Name#2" -> (owner index, card id) as placed by setup, for the log only
    Event_PromptRequest lastPrompt;
    std::unique_ptr<Response_CombatDamagePlan> lastPlan; ///< the plan the last preview answered with
    QString lastRefusal;
    std::unique_ptr<Response_ValidTargets> lastTargets; ///< the answer to the last query_targets
    Event_PromptRequest openUnless;                     ///< the newest unanswered UNLESS_PAY prompt
    QMap<int, Event_PromptRequest> asked; ///< player id -> the newest unanswered prompt that player is to answer
    QMap<int, Event_PromptRequest> shown; ///< player id -> the newest copy of another player's prompt they were sent
    QString lastActivateReason; ///< reason of the last ABILITY_ACTIVATED notice (the server's payment issues)
    QMap<QString, QString> snapshots; ///< "snapshot" verb: name -> board()
    int initialCards[MAX_PLAYERS] = {}; ///< non-token cards per seat once setup is done (invariant 2)
    QSet<int> lastNotices; // notice types the last command sent
    bool lastPayPaid = false;   ///< the last Command_PayCost answer's `paid`
    bool lastPaySeen = false;   ///< the last command was answered with a Response_PayCost
    QString lastPayWhy;         ///< its status, reasons and issues, for the failure text
    Response::ResponseCode lastCode = Response::RespOk;

    // ----- loading -------------------------------------------------------------------------------------------------

    QString loadScripts()
    {
        QStringList names;
        QSet<QString> files;
        for (const QJsonValue &v : scenario["cards"].toArray()) {
            QString name;
            QString file;
            if (v.isObject()) {
                name = v.toObject()["name"].toString();
                file = v.toObject()["file"].toString();
            } else {
                name = v.toString();
            }
            if (file.isEmpty()) {
                file = forgeFile(name);
            }
            names << name;
            files.insert(file);
        }
        files.insert("f/forest.txt");
        for (const QString &file : files) {
            const QString text = readFile(g_cards + "/" + file);
            if (text.isEmpty()) {
                return "no Forge script " + file;
            }
            server.library.addScript(file, text);
            for (const QString &type : gameinv::scriptCounterTypes(text)) {
                if (!exileCounterTypes.contains(type)) {
                    exileCounterTypes << type;
                }
            }
        }
        for (const QJsonValue &v : scenario["tokens"].toArray()) {
            const QString text = readFile(g_cards + "/../tokenscripts/" + v.toString() + ".txt");
            if (text.isEmpty()) {
                return "no token script " + v.toString();
            }
            server.library.addTokenScript(v.toString(), text);
        }
        return {};
    }

    /// Every ref named in a player's setup is one card of that player's deck, on top of 40 Forests.
    std::string deckFor(const char *player) const
    {
        DeckList deck;
        // A setup entry {"owner":"B"} sits in its controller's zone but is a card of B's deck.
        const QJsonObject all = scenario["setup"].toObject();
        for (const QString &seat : all.keys()) {
            if (seat.size() != 1) {
                continue;
            }
            for (const QString &zone : all[seat].toObject().keys()) {
                if (!all[seat].toObject()[zone].isArray()) {
                    continue;
                }
                for (const QJsonValue &v : all[seat].toObject()[zone].toArray()) {
                    const QString owner = v.isObject() ? v.toObject()["owner"].toString(seat) : seat;
                    if (owner == QString::fromLatin1(player) && !v.toObject().contains("token")) {
                        deck.addCard(baseName(v.isObject() ? v.toObject()["name"].toString() : v.toString()), "main");
                    }
                }
            }
        }
        for (int i = 0; i < 40; ++i) {
            deck.addCard("Forest", "main");
        }
        return deck.writeToString_Native().toStdString();
    }

    QString startGame()
    {
        g_combatIssues.clear();
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = nPlayers,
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
                          .commanderRules = scenario["commander"].toBool(false),
                          .automateCardEffects = scenario["automate"].toBool(true)};
        game = new Server_Game(config, &room);
        for (int i = 0; i < nPlayers; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < nPlayers; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            if (!players[i]) {
                return "could not seat the players";
            }
            Command_DeckSelect cmd;
            cmd.set_deck(deckFor(QString(QChar('A' + i)).toLatin1().constData()));
            GameEventStorage ges;
            if (players[i]->cmdDeckSelect(cmd, rc, ges) != Response::RespOk) {
                return "deck select refused (a card in setup has no script?)";
            }
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        if (!game->getGameStarted()) {
            return "the game did not start";
        }
        for (int i = 0; i < nPlayers && !scenario["pregame"].toBool(false); ++i) {
            GameCommand keep;
            keep.MutableExtension(Command_KeepHand::ext);
            ResponseContainer keepRc(0);
            GameEventStorage keepGes;
            if (players[i]->processGameCommand(keep, keepRc, keepGes) != Response::RespOk) {
                return "Command_KeepHand refused";
            }
            keepGes.sendToGame(game);
        }
        return {};
    }

    // ----- board access --------------------------------------------------------------------------------------------

    Server_Player *playerOf(const QString &who) const
    {
        const int i = who.size() == 1 ? who[0].unicode() - 'A' : -1;
        return i >= 0 && i < nPlayers ? players[i] : nullptr;
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library (or hand) into @p to at @p x, outside any command (setup
    /// may shortcut; steps may not).
    Server_Card *place(Server_Player *player, const QString &name, const char *to, int x = 0,
                       Server_Player *dest = nullptr)
    {
        Server_Player *target = dest ? dest : player;
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            if (QString(from) == to && target == player) {
                continue;
            }
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(target, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                player->moveCard(ges, zone(player, from), {&move}, zone(target, to), x, 0);
                for (Server_Card *card : zone(target, to)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        return nullptr;
    }

    static Server_Counter *counterNamed(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName().compare(name, Qt::CaseInsensitive) == 0) {
                return c;
            }
        }
        return nullptr;
    }

    static bool addMana(Server_Player *player, const QString &letter, int count)
    {
        static const QString letters = "wubrgc";
        if (letter.size() != 1 || !letters.contains(letter)) {
            return false;
        }
        Server_Counter *ctr =
            player->getCounters().value(ManaTapper::counterIdFor(player, letter[0].toUpper()), nullptr);
        if (!ctr) {
            return false;
        }
        (void)ctr->setCount(ctr->getCount() + count);
        return true;
    }

    /// The client's "create token" command with a token script.
    Server_Card *createToken(Server_Player *player, const QString &script, const char *to)
    {
        Server_CardZone *z = zone(player, to);
        const QList<Server_Card *> before = z->getCards();
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateToken::ext);
        cmd->set_zone(to);
        cmd->set_card_name(script.toStdString());
        cmd->set_token_script(script.toStdString());
        cmd->set_x(-1);
        send(player, command);
        for (Server_Card *card : z->getCards()) {
            if (!before.contains(card)) {
                return card;
            }
        }
        return nullptr;
    }

    QString setup()
    {
        const QJsonObject setup = scenario["setup"].toObject();
        struct PendingAttach
        {
            Server_Card *card;
            QString seat; ///< whose battlefield the attachment is on
            QString target;
            QString targetSeat;
        };
        QList<PendingAttach> attaches;
        for (int pi = 0; pi < nPlayers; ++pi) {
            const QString who(QChar('A' + pi));
            Server_Player *player = playerOf(who);
            // Start from an empty hand: everything dealt goes back to the library.
            Server_CardZone *hand = zone(player, ZoneNames::HAND);
            QList<CardToMove> all(hand->getCards().size());
            QList<const CardToMove *> ptrs;
            for (int i = 0; i < all.size(); ++i) {
                all[i].set_card_id(i);
                ptrs.append(&all[i]);
            }
            GameEventStorage ges;
            if (!ptrs.isEmpty()) {
                player->moveCard(ges, hand, ptrs, zone(player, ZoneNames::DECK), 0, 0);
            }
            const QJsonObject mine = setup[who].toObject();
            for (const QString &key : {QString("hand"), QString("graveyard"), QString("exile"), QString("battlefield"),
                                       QString("stack"), QString("command")}) {
                for (const QJsonValue &v : mine[key].toArray()) {
                    const QString ref = v.isObject() ? v.toObject()["name"].toString() : v.toString();
                    // "owner": the card belongs to another seat and is under this seat's control (the server's way:
                    // it sits in the controller's zone with an "Owner: <name>" annotation).
                    const QString ownerSeat = v.isObject() ? v.toObject()["owner"].toString(who) : who;
                    Server_Player *ownerPlayer = playerOf(ownerSeat);
                    if (!ownerPlayer) {
                        return "setup: unknown owner " + ownerSeat;
                    }
                    Server_Card *card = nullptr;
                    if (v.toObject().contains("token")) { // a token from a script named in "tokens"
                        card = createToken(player, v.toObject()["token"].toString(), zoneOf(key));
                        if (!card) {
                            return "setup: no token " + v.toObject()["token"].toString();
                        }
                    } else if (ownerPlayer != player && key != "battlefield") {
                        // moveCard sends a card back to its owner outside the battlefield: place it at home, then
                        // hand the object to this seat's zone.
                        card = place(ownerPlayer, baseName(ref), zoneOf(key));
                        if (card) {
                            (void)card->getZone()->removeCard(card);
                            card->setId(player->newCardId());
                            zone(player, zoneOf(key))->insertCard(card, key == "stack" ? 0 : -1, 0);
                        }
                    } else {
                        card = place(ownerPlayer, baseName(ref), zoneOf(key), 0, player);
                    }
                    if (!card) {
                        return "setup: no " + baseName(ref) + " in " + ownerSeat + "'s library";
                    }
                    if (ownerPlayer != player) {
                        card->setAnnotation("Owner: " + QString::fromStdString(users[ownerSeat[0].unicode() - 'A'].name()));
                    }
                    if (v.isObject() && v.toObject().contains("damage")) {
                        card->setDamage(v.toObject()["damage"].toInt());
                    }
                    if (v.isObject() && v.toObject().contains("attach_to")) {
                        attaches.append({card, who, v.toObject()["attach_to"].toString(),
                                         v.toObject()["attach_owner"].toString(who)});
                    }
                    const QJsonObject counters = v.toObject()["counters"].toObject();
                    for (auto it = counters.begin(); it != counters.end(); ++it) {
                        if (!card->setCounterByType(it.key(), it.value().toInt())) {
                            return "setup: cannot put " + it.key() + " counters on " + card->getName();
                        }
                    }
                    if (v.toObject()["prepared"].toBool()) {
                        card->setPrepared(true);
                    }
                    if (v.isObject() && v.toObject()["tapped"].toBool()) {
                        card->setTapped(true);
                    }
                    if (v.isObject() && v.toObject()["ready"].toBool()) {
                        card->setSummoningSick(false); // it has been under its controller's control since the turn began
                    }
                    refs[who + ":" + ref] = {pi, card->getId()};
                }
            }
            for (const QString &counterKey : {QString("poison"), QString("life")}) {
                if (!mine.contains(counterKey)) {
                    continue;
                }
                Server_Counter *ctr = player->getCounters().value(
                    counterKey == "poison" ? player->getPoisonCounterId() : int(Server_Player::LIFE_COUNTER_ID), nullptr);
                if (!ctr) {
                    return "setup: no " + counterKey + " counter";
                }
                (void)ctr->setCount(mine[counterKey].toInt());
            }
            const QJsonObject playerCounters = mine["counters"].toObject();
            for (auto it = playerCounters.begin(); it != playerCounters.end(); ++it) {
                if (Server_Counter *ctr = counterNamed(player, it.key())) {
                    (void)ctr->setCount(it.value().toInt());
                } else {
                    GameCommand create;
                    auto *cmd = create.MutableExtension(Command_CreateCounter::ext);
                    cmd->set_counter_name(it.key().toStdString());
                    cmd->set_value(it.value().toInt());
                    if (send(player, create) != Response::RespOk) {
                        return "setup: cannot create the " + it.key() + " counter";
                    }
                }
            }
            // library_top[0] ends up on top: place the list from the back, each to position 0.
            const QJsonArray top = mine["library_top"].toArray();
            for (int i = top.size() - 1; i >= 0; --i) {
                Server_CardZone *deck = zone(player, ZoneNames::DECK);
                const QString name = baseName(top[i].toString());
                bool found = false;
                for (int j = 0; j < deck->getCards().size() && !found; ++j) {
                    if (deck->getCards()[j]->getName() == name) {
                        CardToMove move;
                        move.set_card_id(j);
                        GameEventStorage g2;
                        player->moveCard(g2, deck, {&move}, deck, 0, 0);
                        found = true;
                    }
                }
                if (!found) {
                    return "setup: no " + name + " for library_top";
                }
            }
        }
        for (const PendingAttach &a : attaches) {
            Server_Card *host = find({{"card", a.target}}, "card", a.targetSeat, "battlefield");
            if (!host) {
                return "setup: no " + a.target + " to attach " + a.card->getName() + " to";
            }
            Command_AttachCard cmd; // the server's own attach command, as the client sends it
            cmd.set_start_zone(ZoneNames::TABLE);
            cmd.set_card_id(a.card->getId());
            cmd.set_target_player_id(host->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(ZoneNames::TABLE);
            cmd.set_target_card_id(host->getId());
            GameEventStorage ges;
            ResponseContainer arc(0);
            if (a.card->getZone()->getPlayer()->cmdAttachCard(cmd, arc, ges) != Response::RespOk) {
                return "setup: attach of " + a.card->getName() + " to " + a.target + " refused";
            }
        }
        if (Server_Player *active = playerOf(setup["active"].toString()); active && active != players[0]) {
            game->turn().setActivePlayer(active->getPlayerId());
        }
        if (setup.contains("phase")) {
            const int phase = phaseOf(setup["phase"].toString());
            if (phase < 0) {
                return "setup: unknown phase " + setup["phase"].toString();
            }
            game->turn().setActivePhase(phase);
        }
        // Mana floats only now: setting the phase empties the pools.
        for (int pi = 0; pi < nPlayers; ++pi) {
            const QString who(QChar('A' + pi));
            Server_Player *player = playerOf(who);
            const QJsonObject mine = setup[who].toObject();
            // "mana_pool" floats plain mana; "restricted_mana" floats mana with a RestrictValid text.
            const QJsonObject pool = mine["mana_pool"].toObject();
            for (auto it = pool.begin(); it != pool.end(); ++it) {
                if (!addMana(player, it.key(), it.value().toInt())) {
                    return "setup: no mana pool " + it.key();
                }
            }
            for (const QJsonValue &v : mine["restricted_mana"].toArray()) {
                const QJsonObject m = v.toObject();
                rules::ManaLot lot;
                lot.type = QString("wubrgc").indexOf(m["color"].toString());
                lot.count = m["count"].toInt(1);
                lot.restriction = rules::ManaRestriction::parse(m["restriction"].toString());
                lot.sourceName = m["source"].toString();
                if (lot.type < 0 || !addMana(player, m["color"].toString(), lot.count)) {
                    return "setup: bad restricted_mana colour " + m["color"].toString();
                }
                player->restrictedMana().add(lot);
            }
        }
        for (const QJsonValue &v : setup["random"].toArray()) {
            testRng.next << v.toInt(); // only now: the game start and setup draw on the RNG too
        }
        for (int i = 0; i < nPlayers; ++i) {
            initialCards[i] = gameinv::cardCount(players, nPlayers, i);
        }
        return {};
    }

    /// Cards called @p ref's base name on @p owner's side (all of them when @p owner is empty), battlefield first.
    QList<Server_Card *> cardsNamed(const QString &ref, const QString &owner, const QString &zoneName = {}) const
    {
        QList<Server_Card *> out;
        const QString name = baseName(ref);
        for (int p = 0; p < nPlayers; ++p) {
            if (!owner.isEmpty() && playerOf(owner) != players[p]) {
                continue;
            }
            for (const char *z : {ZoneNames::TABLE, ZoneNames::STACK, ZoneNames::HAND, ZoneNames::GRAVE,
                                  ZoneNames::EXILE, ZoneNames::DECK, ZoneNames::COMMAND}) {
                if (!zoneName.isEmpty() && zoneOf(zoneName) != z) {
                    continue;
                }
                const Server_CardZone *cz = players[p]->getZones().value(z, nullptr);
                if (!cz) {
                    continue;
                }
                for (Server_Card *card : cz->getCards()) {
                    if (card->getName() == name) {
                        out.append(card);
                    }
                }
            }
        }
        return out;
    }

    /// The card_id a command carries for @p card: a hidden zone (library) addresses a card by position.
    static int wireId(Server_Card *card)
    {
        const Server_CardZone *z = card->getZone();
        return z->getType() == ServerInfo_Zone::HiddenZone ? int(z->getCards().indexOf(card)) : card->getId();
    }

    /// The card a step names: "#k" picks the k-th copy.
    Server_Card *find(const QJsonObject &s, const QString &key, const QString &by, const QString &zoneName = {}) const
    {
        const QString ref = s[key].toString();
        const int hash = ref.indexOf('#');
        const int nth = hash < 0 ? 0 : ref.mid(hash + 1).toInt() - 1;
        // In a hidden zone only the owner's own hand shows names; the owner key narrows the search.
        const QList<Server_Card *> cards = cardsNamed(ref, s["owner"].toString(by), zoneName);
        return nth >= 0 && nth < cards.size() ? cards[nth] : nullptr;
    }

    /// In an ability key "{id:Name#2}" stands for that battlefield card's id and "{pid:B}" for a seat's player id.
    QString expandKey(QString &key, const QString &by) const
    {
        static const QRegularExpression ref("\\{(id|pid):([^}]*)\\}");
        for (QRegularExpressionMatch m = ref.match(key); m.hasMatch(); m = ref.match(key)) {
            int id = -1;
            if (m.captured(1) == "pid") {
                const Server_Player *p = playerOf(m.captured(2));
                id = p ? p->getPlayerId() : -1;
            } else if (const Server_Card *named = find({{"card", m.captured(2)}}, "card", by, "battlefield")) {
                id = named->getId();
            }
            if (id < 0) {
                return "nothing called " + m.captured(2) + " for the ability key";
            }
            key.replace(m.capturedStart(), m.capturedLength(), QString::number(id));
        }
        return {};
    }

    /// The stack's offered triggers as "owner:source".
    QStringList offerList() const
    {
        QStringList out;
        for (int p = 0; p < nPlayers; ++p) {
            const Server_CardZone *stack = players[p]->getZones().value(ZoneNames::STACK, nullptr);
            for (Server_Card *card : stack ? stack->getCards() : QList<Server_Card *>()) {
                if (card->isOfferedTrigger()) {
                    out << QString(QChar('A' + p)) + ":" + card->getName();
                }
            }
        }
        out.sort();
        return out;
    }

    /// Everything an undo or redo must put back that the runner can see: per zone, each card with its tapped, face-down
    /// and offer state, counters, power/toughness and attachment; per player, every counter (life and the mana pool
    /// among them) and the mana kept or restricted.
    QString board() const
    {
        QStringList lines;
        for (int p = 0; p < nPlayers; ++p) {
            for (const char *z : {ZoneNames::TABLE, ZoneNames::HAND, ZoneNames::STACK, ZoneNames::GRAVE,
                                  ZoneNames::EXILE, ZoneNames::COMMAND}) {
                QStringList names;
                const Server_CardZone *cz = players[p]->getZones().value(z, nullptr);
                for (const Server_Card *card : cz ? cz->getCards() : QList<Server_Card *>()) {
                    names << cardState(card);
                }
                if (!names.isEmpty()) {
                    lines << QString("  %1.%2: %3").arg(QChar('A' + p)).arg(z).arg(names.join(", "));
                }
            }
            lines << QString("  %1.life: %2").arg(QChar('A' + p)).arg(life(p));
            QStringList counters;
            for (const Server_Counter *c : players[p]->getCounters()) {
                counters << QString("%1=%2").arg(c->getName()).arg(c->getCount());
            }
            counters.sort();
            lines << QString("  %1.counters: %2").arg(QChar('A' + p)).arg(counters.join(" "));
            QStringList restricted;
            for (const rules::ManaLot &lot : players[p]->restrictedMana().lots()) {
                restricted
                    << QString("%1x%2 %3").arg(lot.count).arg(rules::ManaPool::letter(lot.type)).arg(lot.sourceName);
            }
            restricted.sort();
            lines << QString("  %1.mana: kept %2, combat %3, restricted [%4]")
                         .arg(QChar('A' + p))
                         .arg(players[p]->getPersistentMana().toString(), players[p]->getCombatMana().toString(),
                              restricted.join(", "));
        }
        return lines.join("\n");
    }

    static QString cardState(const Server_Card *card)
    {
        QString out = card->getName();
        if (card->getTapped()) {
            out += "(T)";
        }
        if (card->getFaceDown()) {
            out += "(down)";
        }
        if (card->isOfferedTrigger()) {
            out += "(offer)";
        }
        if (!card->getPT().isEmpty()) {
            out += "(" + card->getPT() + ")";
        }
        for (auto it = card->getCounters().cbegin(); it != card->getCounters().cend(); ++it) {
            if (it.value() != 0) {
                out += QString("{%1:%2}").arg(it.key()).arg(it.value());
            }
        }
        if (const Server_Card *host = card->getParentCard()) {
            out += "(on " + host->getName() + ")";
        }
        if (card->getEnchantedPlayerId() >= 0) {
            out += QString("(on player %1)").arg(card->getEnchantedPlayerId());
        }
        return out;
    }

    int life(int p) const
    {
        const Server_Counter *c = players[p]->getCounters().value(Server_Player::LIFE_COUNTER_ID, nullptr);
        return c ? c->getCount() : 0;
    }

    // ----- steps ---------------------------------------------------------------------------------------------------

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        g_noticeTypes.clear();
        ResponseContainer reply(0);
        lastPlan.reset();
        lastTargets.reset();
        lastCode = player->processGameCommand(command, reply, ges);
        lastPaySeen = false;
        if (const auto *pay = dynamic_cast<Response_PayCost *>(reply.getResponseExtension())) {
            lastPaySeen = true;
            lastPayPaid = pay->paid();
            QStringList why{QString("status %1").arg(int(pay->status()))};
            for (const std::string &r : pay->reasons()) {
                why << QString::fromStdString(r);
            }
            for (const std::string &r : pay->issues()) {
                why << QString::fromStdString(r);
            }
            if (pay->has_shortfall()) {
                why << QString("shortfall %1").arg(pay->shortfall());
            }
            lastPayWhy = why.join("; ");
        }
        if (auto *plan = dynamic_cast<Response_CombatDamagePlan *>(reply.getResponseExtension())) {
            lastPlan = std::make_unique<Response_CombatDamagePlan>(*plan);
        }
        if (auto *targets = dynamic_cast<Response_ValidTargets *>(reply.getResponseExtension())) {
            lastTargets = std::make_unique<Response_ValidTargets>(*targets);
        }
        if (lastCode == Response::RespOk && command.HasExtension(Command_PromptResponse::ext) &&
            command.GetExtension(Command_PromptResponse::ext).prompt_id() == openUnless.prompt().prompt_id()) {
            openUnless = {};
        }
        if (lastCode == Response::RespOk && command.HasExtension(Command_PromptResponse::ext)) {
            asked.remove(player->getPlayerId());
        }
        ges.sendToGame(game);
        lastRefusal.clear();
        lastActivateReason.clear();
        lastNotices = g_noticeTypes;
        lastPrompt = {};
        if (lastCode != Response::RespOk) { // a refused pay_cost gives its reason in the response's issues
            if (const auto *pay = dynamic_cast<Response_PayCost *>(reply.getResponseExtension())) {
                QStringList issues;
                for (const std::string &issue : pay->issues()) {
                    issues << QString::fromStdString(issue);
                }
                lastRefusal = issues.join(QLatin1String("; "));
            }
        }
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const auto &notice = event.GetExtension(Event_GameLogNotice::ext);
                lastNotices.insert(int(notice.notice_type()));
                if (notice.notice_type() == Event_GameLogNotice::ABILITY_ACTIVATED) {
                    lastActivateReason = QString::fromStdString(notice.reason());
                }
                if ((notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED ||
                     notice.notice_type() == Event_GameLogNotice::COMBAT_REFUSED ||
                     notice.notice_type() == Event_GameLogNotice::MANA_REFUSED) &&
                    lastRefusal.isEmpty()) {
                    lastRefusal = QString::fromStdString(notice.reason());
                }
            }
            if (event.HasExtension(Event_PromptRequest::ext)) {
                const Event_PromptRequest &request = event.GetExtension(Event_PromptRequest::ext);
                const int responder = request.prompt().responder_player_id();
                if (item->getRecipients().testFlag(GameEventStorageItem::SendToPrivate)) {
                    asked[responder] = request;
                } else {
                    for (int p = 0; p < nPlayers; ++p) {
                        if (players[p]->getPlayerId() != responder) {
                            shown[players[p]->getPlayerId()] = request;
                        }
                    }
                }
            }
            if (event.HasExtension(Event_PromptRequest::ext) &&
                !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers) && !lastPrompt.has_prompt()) {
                lastPrompt = event.GetExtension(Event_PromptRequest::ext);
            }
            if (event.HasExtension(Event_PromptRequest::ext) &&
                event.GetExtension(Event_PromptRequest::ext).prompt().kind() == ServerInfo_Prompt::UNLESS_PAY) {
                openUnless = event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return lastCode;
    }

    QString step(const QJsonObject &s, int number)
    {
        const QString by = s["by"].toString("A");
        Server_Player *player = playerOf(by);
        if (!player) {
            return "unknown player " + by;
        }
        const QString verb = s["do"].toString();
        if (s.contains("random")) {
            testRng.next.clear();
            for (const QJsonValue &v : s["random"].toArray()) {
                testRng.next << v.toInt();
            }
        }
        GameCommand command;
        if (verb == "set_attr") {
            Server_Card *card = find(s, "card", by, "battlefield");
            if (!card) {
                return "no card " + s["card"].toString() + " on the battlefield";
            }
            auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
            cmd->set_zone(ZoneNames::TABLE);
            cmd->set_card_id(card->getId());
            const QString attr = s["attr"].toString();
            cmd->set_attribute(attr == "tapped"        ? AttrTapped
                               : attr == "active_face" ? AttrActiveFace
                               : attr == "annotation"  ? AttrAnnotation
                                                       : AttrTapped);
            cmd->set_attr_value(s["value"].isBool() ? (s["value"].toBool() ? "1" : "0")
                                                    : s["value"].toString().toStdString());
        } else if (verb == "move") {
            const QString from = s["from"].toString();
            // "from_player"/"to_player": the seats whose zones the card leaves and enters (default: the sender's).
            Server_Player *fromPlayer = playerOf(s["from_player"].toString(by));
            Server_Player *toPlayer = playerOf(s["to_player"].toString(by));
            if (!fromPlayer || !toPlayer) {
                return "unknown from_player or to_player";
            }
            Server_Card *card = find(s, "card", s["from_player"].toString(by), from);
            if (!card || !zoneOf(from) || !zoneOf(s["to"].toString())) {
                return "no card " + s["card"].toString() + " in " + from;
            }
            auto *cmd = command.MutableExtension(Command_MoveCard::ext);
            cmd->set_start_player_id(fromPlayer->getPlayerId());
            cmd->set_start_zone(zoneOf(from));
            CardToMove *item = cmd->mutable_cards_to_move()->add_card();
            item->set_card_id(wireId(card));
            if (s.contains("face_down")) {
                item->set_face_down(s["face_down"].toBool());
            }
            if (s.contains("face")) {
                item->set_active_face(s["face"].toString().toStdString());
            }
            cmd->set_target_player_id(toPlayer->getPlayerId());
            cmd->set_target_zone(zoneOf(s["to"].toString()));
            cmd->set_x(s["x"].toInt(0));
            cmd->set_y(s["y"].toInt(0));
            if (s.contains("intent")) { // cast | plot | foretell | companion | none: what the gesture means
                const QString intent = s["intent"].toString();
                const QMap<QString, Command_MoveCard::Intent> intents = {{"none", Command_MoveCard::INTENT_NONE},
                                                                         {"cast", Command_MoveCard::INTENT_CAST},
                                                                         {"plot", Command_MoveCard::INTENT_PLOT},
                                                                         {"foretell", Command_MoveCard::INTENT_FORETELL},
                                                                         {"companion", Command_MoveCard::INTENT_COMPANION}};
                if (!intents.contains(intent)) {
                    return "unknown intent " + intent;
                }
                cmd->set_intent(intents[intent]);
            }
        } else if (verb == "flip") {
            // Command_FlipCard: turn_up (default) is a morph or disguise permanent turned face up as the special
            // action, its cost paid from the mana pool (pay_cost, default true); turn_down is a manual flip face down.
            Server_Card *card = find(s, "card", by, "battlefield");
            if (!card) {
                return "no card " + s["card"].toString() + " on the battlefield";
            }
            const bool down = s["face_down"].toBool(false);
            auto *cmd = command.MutableExtension(Command_FlipCard::ext);
            cmd->set_zone(ZoneNames::TABLE);
            cmd->set_card_id(card->getId());
            cmd->set_face_down(down);
            cmd->set_pay_cost(!down && s["pay_cost"].toBool(true));
        } else if (verb == "declare_attacker") {
            Server_Card *card = find(s, "card", by, "battlefield");
            Server_Player *defender = playerOf(s["defender"].toObject()["player"].toString());
            if (!card || !defender) {
                return "no attacker or defender";
            }
            auto *cmd = command.MutableExtension(Command_DeclareAttacker::ext);
            cmd->set_card_id(card->getId());
            cmd->set_defender_player_id(defender->getPlayerId());
            cmd->set_defender_card_id(-1);
            if (s.contains("force")) {
                cmd->set_force(s["force"].toBool());
            }
        } else if (verb == "confirm_combat") {
            auto *cmd = command.MutableExtension(Command_ConfirmCombat::ext);
            cmd->set_step(Command_ConfirmCombat::ATTACKERS);
            cmd->set_unconfirm(false);
        } else if (verb == "activate") {
            // "from" names the zone the card is in (default battlefield); the command's zone is that zone.
            const QString from = s["from"].toString("battlefield");
            Server_Card *card = find(s, "card", by, from);
            if (!card || !zoneOf(from)) {
                return "no card " + s["card"].toString() + " in " + from;
            }
            auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
            cmd->set_zone(zoneOf(from));
            cmd->set_card_id(wireId(card));
            if (s["cast_prepared"].toBool(false)) {
                cmd->set_cast_prepared(true);
            }
            if (s["unearth"].toBool(false)) {
                cmd->set_unearth(true);
            }
            if (s.contains("key")) {
                QString key = s["key"].toString();
                if (const QString err = expandKey(key, by); !err.isEmpty()) {
                    return err;
                }
                cmd->set_ability_key(key.toStdString());
            } else {
                cmd->set_ability_index(s["index"].toInt(0));
            }
            cmd->set_pay_cost(s["pay_cost"].toBool(false));
            if (s.contains("x")) {
                cmd->set_x(s["x"].toInt());
            }
        } else if (verb == "create_arrow") {
            Server_Card *card = find(s, "card", by, s["from"].toString("stack"));
            Server_Player *target = playerOf(s["target"].toObject()["player"].toString());
            if (!card || !target) {
                return "no card " + s["card"].toString() + " or target player for the arrow";
            }
            auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
            cmd->set_start_player_id(player->getPlayerId());
            cmd->set_start_zone(zoneOf(s["from"].toString("stack")));
            cmd->set_start_card_id(card->getId());
            cmd->set_target_player_id(target->getPlayerId());
            if (s["target"].toObject().contains("card")) {
                const QJsonObject t = s["target"].toObject();
                Server_Card *tc = find({{"card", t["card"].toString()}, {"owner", t["player"].toString()}}, "card", by,
                                       t["zone"].toString("battlefield"));
                if (!tc) {
                    return "no arrow target " + t["card"].toString();
                }
                cmd->set_target_zone(zoneOf(t["zone"].toString("battlefield")));
                cmd->set_target_card_id(tc->getId());
            }
            cmd->mutable_arrow_color()->set_r(255);
        } else if (verb == "set_counter") {
            const QString from = s["from"].toString("battlefield");
            Server_Card *card = find(s, "card", by, from);
            if (!card || !zoneOf(from)) {
                return "no card " + s["card"].toString() + " in " + from;
            }
            auto *cmd = command.MutableExtension(Command_SetCardCounter::ext);
            cmd->set_zone(zoneOf(from));
            cmd->set_card_id(wireId(card));
            cmd->set_counter_type(s["counter"].toString().toStdString());
            cmd->set_counter_value(s["value"].toInt());
        } else if (verb == "shuffle") {
            auto *cmd = command.MutableExtension(Command_Shuffle::ext);
            cmd->set_zone_name(ZoneNames::DECK);
            cmd->set_start(s["start"].toInt(0));
            cmd->set_end(s["end"].toInt(-1));
        } else if (verb == "query_targets") {
            const QString from = s["from"].toString("hand");
            Server_Card *card = find(s, "card", by, from);
            if (!card || !zoneOf(from)) {
                return "no card " + s["card"].toString() + " in " + from;
            }
            auto *cmd = command.MutableExtension(Command_QueryValidTargets::ext);
            cmd->set_card_id(wireId(card));
            cmd->set_zone(zoneOf(from));
        } else if (verb == "unless") {
            // Answers the open "pay X or else" prompt: {"by": payer, "pay": true|false}.
            if (!openUnless.has_prompt()) {
                return "no unless-cost prompt is open";
            }
            const bool pay = s["pay"].toBool(true);
            int index = -1;
            for (int i = 0; i < openUnless.prompt().options_size(); ++i) {
                const QString label = QString::fromStdString(openUnless.prompt().options(i).label());
                if (label.startsWith(pay ? "pay" : "decline", Qt::CaseInsensitive)) {
                    index = i;
                }
            }
            auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
            cmd->set_prompt_id(openUnless.prompt().prompt_id());
            cmd->add_option(unsigned(index >= 0 ? index : (pay ? 0 : 1)));
        } else if (verb == "snapshot") {
            snapshots[s["name"].toString()] = board();
            log << QString("step %1: snapshot %2").arg(number).arg(s["name"].toString());
            return {};
        } else if (verb == "tap_for_mana") {
            Server_Card *card = find(s, "card", by, "battlefield");
            if (card && card->getTapped() && !s["card"].toString().contains('#')) {
                // A bare name means "a Mountain": take an untapped one, so tapping twice uses two lands.
                for (Server_Card *c : cardsNamed(s["card"].toString(), s["owner"].toString(by), "battlefield")) {
                    if (!c->getTapped()) {
                        card = c;
                        break;
                    }
                }
            }
            if (!card) {
                return "no card " + s["card"].toString() + " on the battlefield";
            }
            auto *cmd = command.MutableExtension(Command_TapForMana::ext);
            cmd->set_card_id(card->getId());
            cmd->set_ability_index(s["index"].toInt(0));
            if (s.contains("ability_key")) { // a granted mana ability (it wins over index)
                QString key = s["ability_key"].toString();
                if (const QString err = expandKey(key, by); !err.isEmpty()) {
                    return err;
                }
                cmd->set_ability_key(key.toStdString());
            }
            for (const QJsonValue &v : s["choice"].toArray()) {
                cmd->add_choice(v.toString().toStdString());
            }
        } else if (verb == "resolve") {
            Server_Card *card = find(s, "card", by, "stack");
            if (!card) {
                return "no card " + s["card"].toString() + " on the stack";
            }
            command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        } else if (verb == "resolve_offer") {
            Server_Card *offer = nullptr;
            for (Server_Card *card : cardsNamed(s["source"].toString(), s["owner"].toString(by), "stack")) {
                if (card->isOfferedTrigger()) {
                    offer = card;
                    break;
                }
            }
            if (!offer) {
                return "no offered trigger from " + s["source"].toString();
            }
            command.MutableExtension(Command_ResolveCard::ext)->set_card_id(offer->getId());
        } else if (verb == "answer_prompt") {
            // The answering seat's own pending prompt, however many commands ago; else the last command's prompt.
            const Event_PromptRequest prompt = asked.value(player->getPlayerId(), lastPrompt);
            if (!prompt.has_prompt()) {
                return "no prompt is open";
            }
            auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
            cmd->set_prompt_id(prompt.prompt().prompt_id());
            cmd->set_cancel(s["cancel"].toBool(false));
            if (s.contains("text")) {
                cmd->set_text(s["text"].toString().toStdString());
            }
            for (const QJsonValue &v : s["amounts"].toArray()) {
                cmd->add_amount(v.toInt());
            }
            QSet<int> used;
            for (const QJsonValue &v : s["pick"].toArray()) {
                bool found = false;
                for (int i = 0; i < prompt.prompt().options_size() && !found; ++i) {
                    const auto &option = prompt.prompt().options(i);
                    const QString label = option.has_card() ? QString::fromStdString(option.card().name())
                                                            : QString::fromStdString(option.label());
                    if (!used.contains(i) && label == baseName(v.toString())) {
                        used.insert(i);
                        cmd->add_option(unsigned(i));
                        found = true;
                    }
                }
                if (!found) {
                    return "the prompt has no option " + v.toString();
                }
            }
            for (const QJsonValue &v : s["options"].toArray()) {
                cmd->add_option(unsigned(v.toInt()));
            }
        } else if (verb == "next_phase" || verb == "set_phase") {
            const int phase = verb == "set_phase" ? phaseOf(s["phase"].toString()) : game->turn().getActivePhase() + 1;
            if (phase < 0) {
                return "unknown phase " + s["phase"].toString();
            }
            command.MutableExtension(Command_SetActivePhase::ext)->set_phase(unsigned(phase));
        } else if (verb == "next_turn") {
            command.MutableExtension(Command_NextTurn::ext);
        } else if (verb == "concede") {
            command.MutableExtension(Command_Concede::ext);
        } else if (verb == "keep_hand") {
            command.MutableExtension(Command_KeepHand::ext);
        } else if (verb == "mulligan") {
            auto *cmd = command.MutableExtension(Command_Mulligan::ext);
            if (s.contains("number")) {
                cmd->set_number(unsigned(s["number"].toInt()));
            }
        } else if (verb == "pay_cost") {
            Server_Card *card = find(s, "card", by, s["from"].toString("stack"));
            if (!card) {
                return "no card " + s["card"].toString() + " to pay for";
            }
            auto *cmd = command.MutableExtension(Command_PayCost::ext);
            cmd->set_card_id(card->getId());
            cmd->set_preview(s["preview"].toBool(false));
            if (s.contains("x")) {
                cmd->set_x(s["x"].toInt());
            }
            if (s.contains("kicks")) {
                cmd->set_kicks(s["kicks"].toInt());
            }
            if (s.contains("buyback")) {
                cmd->set_buyback(s["buyback"].toBool());
            }
            if (s.contains("alt_cost")) {
                cmd->set_alt_cost(s["alt_cost"].toBool());
            }
            if (s.contains("force")) {
                cmd->set_force(s["force"].toBool());
            }
            if (s.contains("cast_option")) { // "normal", "alt:0", "granted-alt:0", "kw:Flashback:0", "perm:...", "cleave"
                cmd->set_cast_option(s["cast_option"].toString().toStdString());
            }
            if (s.contains("zone")) { // preview a card still in this zone of the sender (hand, command, grave, rfg)
                cmd->set_zone(s["zone"].toString().toStdString());
            }
            if (s.contains("active_face")) {
                cmd->set_active_face(s["active_face"].toString().toStdString());
            }
            if (s.contains("life")) {
                cmd->set_life(s["life"].toInt());
            }
            if (s["restriction_refusals"].toBool(false)) {
                cmd->set_understands_restriction_refusal(true);
            }
            if (s.contains("payment")) {
                const QJsonObject pay = s["payment"].toObject();
                auto *pool = cmd->mutable_payment();
                pool->set_w(pay["w"].toInt());
                pool->set_u(pay["u"].toInt());
                pool->set_b(pay["b"].toInt());
                pool->set_r(pay["r"].toInt());
                pool->set_g(pay["g"].toInt());
                pool->set_c(pay["c"].toInt());
            }
            for (const QJsonValue &v : s["sources"].toArray()) {
                Server_Card *src = find({{"card", v.toObject()["card"].toString()}}, "card", by, "battlefield");
                if (!src) {
                    return "no mana source " + v.toObject()["card"].toString();
                }
                auto *source = cmd->add_sources();
                source->set_card_id(src->getId());
                source->set_ability_index(v.toObject()["index"].toInt(0));
                for (const QJsonValue &c : v.toObject()["choice"].toArray()) {
                    source->add_choice(c.toString().toStdString());
                }
            }
        } else if (verb == "declare_blocker") {
            Server_Card *card = find(s, "card", by, "battlefield");
            Server_Player *attackerOwner = playerOf(s["attacker_owner"].toString());
            Server_Card *attacker =
                attackerOwner ? find({{"card", s["attacker"].toString()}, {"owner", s["attacker_owner"].toString()}},
                                     "card", by, "battlefield")
                              : nullptr;
            if (!card || !attacker) {
                return "no blocker or attacker";
            }
            auto *cmd = command.MutableExtension(Command_DeclareBlocker::ext);
            cmd->set_card_id(card->getId());
            cmd->set_attacker_player_id(attackerOwner->getPlayerId());
            cmd->set_attacker_card_id(attacker->getId());
            cmd->set_remove(s["remove"].toBool(false));
            if (s.contains("force")) {
                cmd->set_force(s["force"].toBool());
            }
        } else if (verb == "confirm_blockers") {
            auto *cmd = command.MutableExtension(Command_ConfirmCombat::ext);
            cmd->set_step(Command_ConfirmCombat::BLOCKERS);
            cmd->set_unconfirm(false);
        } else if (verb == "deal_combat_damage") {
            // No assignments: the server's own plan applies, as the "Deal damage" button sends it. "assignments" is
            // the client's edited plan: [{source, source_owner?, target_player?, target?, target_owner?, amount,
            // poison?, trample_over?, lifelink?, deathtouch?}] (target absent: the player target_player takes it).
            auto *cmd = command.MutableExtension(Command_DealCombatDamage::ext);
            cmd->set_preview(s["preview"].toBool(false));
            for (const QJsonValue &av : s["assignments"].toArray()) {
                const QJsonObject a = av.toObject();
                const QString srcSeat = a["source_owner"].toString(by);
                Server_Card *src = find({{"card", a["source"].toString()}, {"owner", srcSeat}}, "card", srcSeat, "battlefield");
                // The target card is looked up in the targeted seat's zone (its controller, who may not be its owner).
                const QString tgtSeat = a["target_player"].toString(a["target_owner"].toString());
                Server_Player *tp = playerOf(tgtSeat);
                if (!src || !tp) {
                    return "no source or target player for an assignment";
                }
                Server_Card *tc = a.contains("target")
                                      ? find({{"card", a["target"].toString()}, {"owner", tgtSeat}},
                                             "card", by, "battlefield")
                                      : nullptr;
                if (a.contains("target") && !tc) {
                    return "no target " + a["target"].toString();
                }
                CombatAssignment *ca = cmd->add_assignments();
                ca->set_source_player_id(playerOf(srcSeat)->getPlayerId());
                ca->set_source_card_id(src->getId());
                ca->set_target_player_id(tp->getPlayerId());
                ca->set_target_card_id(tc ? tc->getId() : -1);
                ca->set_amount(a["amount"].toInt());
                ca->set_poison(a["poison"].toBool(false));
                ca->set_trample_over(a["trample_over"].toBool(false));
                ca->set_lifelink(a["lifelink"].toBool(false));
                ca->set_deathtouch(a["deathtouch"].toBool(false));
            }
        } else if (verb == "undo") {
            if (s["what"].toString("resolve") == "mana") {
                command.MutableExtension(Command_UndoMana::ext);
            } else {
                command.MutableExtension(Command_UndoResolve::ext);
            }
        } else if (verb == "vote") {
            // {"do": "vote", "by": "B", "vote": "approve" | "deny" | "withdraw"}: answer a pending rewind request.
            const QString v = s["vote"].toString("approve");
            command.MutableExtension(Command_RewindVote::ext)
                ->set_vote(v == "deny"       ? Command_RewindVote::DENY
                           : v == "withdraw" ? Command_RewindVote::WITHDRAW
                                             : Command_RewindVote::APPROVE);
        } else if (verb == "assert_reconnect_parity") {
            const QString err = reconnectParity();
            log << QString("step %1: assert_reconnect_parity -> %2").arg(number).arg(err.isEmpty() ? "ok" : err);
            if (!err.isEmpty()) {
                return err;
            }
            lastRefusal.clear(); // no command was sent: nothing of the previous step's refusal carries over
            return expect(s["expect"].toObject(), Response::RespOk);
        } else {
            return "unknown verb " + verb;
        }

        const Response::ResponseCode code = send(player, command);
        log << QString("step %1: %2 by %3 -> code %4%5%6")
                   .arg(number)
                   .arg(verb, by)
                   .arg(int(code))
                   .arg(lastRefusal.isEmpty() ? "" : " refused: " + lastRefusal)
                   .arg(lastPrompt.has_prompt() ? " prompt kind " + QString::number(lastPrompt.prompt().kind()) : "");
        if (lastTargets) {
            log << "  targets: " + QString::fromStdString(lastTargets->ShortDebugString());
        }
        if (lastPlan) {
            log << "  plan: " + QString::fromStdString(lastPlan->ShortDebugString());
        }
        log << board();
        const QStringList offers = offerList();
        if (!offers.isEmpty()) {
            log << "  offers: " + offers.join(", ");
        }
        // pay_cost is strict when `strict` is true, or by default when it names mana sources (and is not a preview):
        // a payment the server did not make (paid false: the pool is short, a choice is open) fails the step, unless
        // the step says "strict": false.
        if (verb == "pay_cost" && !s["preview"].toBool(false) && code == Response::RespOk && lastPaySeen &&
            s["strict"].toBool(!s["sources"].toArray().isEmpty()) && !lastPayPaid && !s["expect"].toObject().contains("paid")) {
            return "payment not accepted: " + lastPayWhy;
        }
        if (verb == "activate" && s["pay_cost"].toBool(false) && code == Response::RespOk &&
            lastActivateReason.contains("cost not paid")) {
            // The payment itself failed (for instance the pool is short): that is its own failure, whatever else is expected.
            return "payment failed: " + lastActivateReason;
        }
        return expect(s["expect"].toObject(), code);
    }

    /// "<rule>|<text>" for the first broken invariant of game_invariants.h, else empty.
    QString invariantViolation() const
    {
        if (const QString v = gameinv::pointerViolation(players, nPlayers); !v.isEmpty()) {
            return v;
        }
        for (int i = 0; i < nPlayers; ++i) {
            const int count = gameinv::cardCount(players, nPlayers, i);
            if (count != initialCards[i]) {
                return QString("2 card conservation|seat %1 has %2 non-token cards, started with %3")
                    .arg(gameinv::seatLetter(i))
                    .arg(count)
                    .arg(initialCards[i]);
            }
        }
        return gameinv::lifecycleViolation(players, nPlayers, exileCounterTypes);
    }

    /// What a (re)joining seat is sent: every seat's view must be reproducible, and no seat may see another seat's
    /// hand or library names.
    QString reconnectParity()
    {
        for (int viewer = 0; viewer < nPlayers; ++viewer) {
            QStringList first;
            for (int round = 0; round < 2; ++round) {
                QStringList dump;
                for (int p = 0; p < nPlayers; ++p) {
                    ServerInfo_Player info;
                    players[p]->getInfo(&info, players[viewer], false, false);
                    dump << QString::fromLatin1(QByteArray::fromStdString(info.SerializeAsString()).toHex());
                    if (p == viewer) {
                        continue;
                    }
                    for (const auto &z : info.zone_list()) {
                        if (z.name() != ZoneNames::HAND && z.name() != ZoneNames::DECK) {
                            continue;
                        }
                        for (const auto &c : z.card_list()) {
                            if (!c.name().empty()) {
                                return QString("seat %1 sees %2's %3 card '%4'")
                                    .arg(QChar('A' + viewer), QChar('A' + p), QString::fromStdString(z.name()),
                                         QString::fromStdString(c.name()));
                            }
                        }
                    }
                }
                if (round == 0) {
                    first = dump;
                } else if (first != dump) {
                    return QString("seat %1's snapshot is not reproducible").arg(QChar('A' + viewer));
                }
            }
        }
        return {};
    }

    // ----- assertions ----------------------------------------------------------------------------------------------

    QString expect(const QJsonObject &e, Response::ResponseCode code)
    {
        if (e.contains("refused")) {
            const QString want = e["refused"].toString();
            if (!lastRefusal.contains(want) || code == Response::RespOk) {
                return QString("expected a refusal containing '%1', got code %2 reason '%3'")
                    .arg(want)
                    .arg(int(code))
                    .arg(lastRefusal);
            }
        } else if (code != Response::RespOk) {
            return QString("command refused: code %1 %2").arg(int(code)).arg(lastRefusal);
        }
        if (e["accepted"].toBool(false) && !lastRefusal.isEmpty()) { // accepted: not even a RESOLVE_REFUSED notice
            return "the command was accepted but refused to resolve: " + lastRefusal;
        }
        if (e.contains("matches_snapshot")) {
            const QString name = e["matches_snapshot"].toString();
            if (!snapshots.contains(name)) {
                return "no snapshot " + name;
            }
            if (snapshots[name] != board()) {
                return QString("state differs from snapshot %1\n--- then\n%2\n--- now\n%3").arg(name, snapshots[name], board());
            }
        }
        if (e["invariants"].toBool(false)) { // sim_runner's invariants 2 and 3 (shared in game_invariants.h)
            const QString broken = invariantViolation();
            if (!broken.isEmpty()) {
                return "invariant " + broken.section('|', 0, 0) + ": " + broken.section('|', 1);
            }
        }
        // "view": {"A": {"B.exile": ["Swamp", ""]}}: the names seat A is sent for a zone ("" = hidden), sorted.
        const QJsonObject views = e["view"].toObject();
        for (auto it = views.begin(); it != views.end(); ++it) {
            Server_Player *viewer = playerOf(it.key());
            const QJsonObject zonesSeen = it.value().toObject();
            for (auto z = zonesSeen.begin(); z != zonesSeen.end(); ++z) {
                const QStringList parts = z.key().split('.');
                if (!viewer || parts.size() != 2 || !playerOf(parts[0]) || !zoneOf(parts[1])) {
                    return "bad view key " + it.key() + " " + z.key();
                }
                ServerInfo_Player info;
                playerOf(parts[0])->getInfo(&info, viewer, false, false);
                QStringList have;
                QStringList want;
                for (const auto &seen : info.zone_list()) {
                    if (seen.name() == zoneOf(parts[1])) {
                        for (const auto &c : seen.card_list()) {
                            have << QString::fromStdString(c.name());
                        }
                    }
                }
                for (const QJsonValue &v : z.value().toArray()) {
                    want << v.toString();
                }
                have.sort();
                want.sort();
                if (have != want) {
                    return QString("%1 sees %2 as [%3], expected [%4]")
                        .arg(it.key(), z.key(), have.join(", "), want.join(", "));
                }
            }
        }
        // "prompt_shown": {"B": {kind?, min?, max?, text?, options?}}: B's copy of a prompt another seat answers.
        const QJsonObject copies = e["prompt_shown"].toObject();
        for (auto it = copies.begin(); it != copies.end(); ++it) {
            const Server_Player *viewer = playerOf(it.key());
            if (!viewer || !shown.contains(viewer->getPlayerId())) {
                return it.key() + " was sent no other player's prompt";
            }
            const ServerInfo_Prompt prompt = shown[viewer->getPlayerId()].prompt();
            const QJsonObject want = it.value().toObject();
            const QJsonObject have{{"kind", QString::fromStdString(ServerInfo_Prompt::Kind_Name(prompt.kind()))},
                                   {"min", int(prompt.min())},
                                   {"max", int(prompt.max())},
                                   {"text", QString::fromStdString(prompt.text())},
                                   {"options", prompt.options_size()}};
            for (auto w = want.begin(); w != want.end(); ++w) {
                if (have[w.key()] != w.value()) {
                    return QString("%1's copy of the prompt has %2 '%3'")
                        .arg(it.key(), w.key(), have[w.key()].toVariant().toString());
                }
            }
        }
        const QJsonObject zonesExp = e["zones"].toObject();
        for (auto it = zonesExp.begin(); it != zonesExp.end(); ++it) {
            const QStringList parts = it.key().split('.');
            if (parts.size() != 2 || !playerOf(parts[0])) {
                return "bad zone key " + it.key();
            }
            QStringList want;
            for (const QJsonValue &v : it.value().toArray()) {
                want << baseName(v.toString());
            }
            QStringList have;
            bool top = parts[1] == "library_top";
            Server_CardZone *z = zone(playerOf(parts[0]), top ? ZoneNames::DECK : zoneOf(parts[1]));
            if (!z) {
                return "bad zone " + it.key();
            }
            for (const Server_Card *card : z->getCards()) {
                have << card->getName();
            }
            if (top) {
                have = have.mid(0, want.size());
            } else {
                have.sort();
                want.sort();
            }
            if (have != want) {
                return QString("zone %1 is [%2], expected [%3]").arg(it.key(), have.join(", "), want.join(", "));
            }
        }
        for (const QJsonValue &v : e["cards"].toArray()) {
            const QJsonObject c = v.toObject();
            // "controller" is the seat whose zone holds the card (a stolen card sits in its controller's zone).
            Server_Card *card = find(c, "name", c["controller"].toString(c["owner"].toString("A")), c["zone"].toString());
            if (!card) {
                return "no card " + c["name"].toString();
            }
            if (c.contains("tapped") && card->getTapped() != c["tapped"].toBool()) {
                return QString("%1 tapped is %2").arg(c["name"].toString()).arg(card->getTapped());
            }
            if (c.contains("face") && card->getActiveFace() != c["face"].toString()) {
                return QString("%1 face is '%2'").arg(c["name"].toString(), card->getActiveFace());
            }
            if (c.contains("damage") && card->getDamage() != c["damage"].toInt()) {
                return QString("%1 damage is %2").arg(c["name"].toString()).arg(card->getDamage());
            }
            if (c.contains("face_down") && card->getFaceDown() != c["face_down"].toBool()) {
                return QString("%1 face_down is %2").arg(c["name"].toString()).arg(card->getFaceDown());
            }
            const rules::CardFacts facts = serverrules::factsOf(server.library, card, true);
            if (c.contains("pt")) { // off the battlefield the card carries no P/T: the rules facts answer
                QString pt = card->getPT();
                if (pt.isEmpty() && facts.powerKnown) {
                    pt = QString("%1/%2").arg(facts.power).arg(facts.toughness);
                }
                if (pt != c["pt"].toString()) {
                    return QString("%1 pt is '%2'").arg(c["name"].toString(), pt);
                }
            }
            for (const char *key : {"keywords", "lacks_keywords", "types"}) {
                const bool isTypes = QString(key) == "types";
                const bool lacks = QString(key) == "lacks_keywords";
                if (!c.contains(key)) {
                    continue;
                }
                if (isTypes ? !facts.typesKnown : !facts.keywordsKnown) {
                    return QString("%1 %2 are unknown to the server").arg(c["name"].toString(), key);
                }
                const QStringList have = isTypes ? facts.types : facts.keywords;
                for (const QJsonValue &w : c[key].toArray()) {
                    if (have.contains(w.toString(), Qt::CaseInsensitive) == lacks) {
                        return QString("%1 %2 are [%3], expected %4 '%5'")
                            .arg(c["name"].toString(), isTypes ? "types" : "keywords", have.join(", "),
                                 lacks ? "no" : "", w.toString());
                    }
                }
            }
            if (c.contains("colors")) { // exact set, e.g. ["green","white"]; [] is colorless
                if (!facts.colorsKnown) {
                    return c["name"].toString() + " colors are unknown to the server";
                }
                QStringList want;
                for (const QJsonValue &w : c["colors"].toArray()) {
                    want << w.toString().toLower();
                }
                QStringList have;
                for (const QString &h : facts.colors) {
                    have << h.toLower();
                }
                want.sort();
                have.sort();
                if (have != want) {
                    return QString("%1 colors are [%2]").arg(c["name"].toString(), have.join(", "));
                }
            }
            if (c.contains("annotation") && !card->getAnnotation().contains(c["annotation"].toString())) {
                return QString("%1 annotation is '%2'").arg(c["name"].toString(), card->getAnnotation());
            }
            if (c.contains("attached_to")) {
                const QString want = c["attached_to"].toString();
                const QString have = card->getParentCard() ? card->getParentCard()->getName() : QString();
                if (have != want) {
                    return QString("%1 is attached to '%2', expected '%3'").arg(c["name"].toString(), have, want);
                }
            }
            if (c.contains("zone_is") && card->getZone()->getName() != QString(zoneOf(c["zone_is"].toString()))) {
                return QString("%1 is in %2").arg(c["name"].toString(), card->getZone()->getName());
            }
            if (c.contains("counters")) {
                const QJsonObject counters = c["counters"].toObject();
                for (auto it = counters.begin(); it != counters.end(); ++it) {
                    bool numeric = false;
                    int id = it.key().toInt(&numeric);
                    if (!numeric) {
                        id = card->counterIdForType(it.key());
                    }
                    if (card->getCounter(id) != it.value().toInt()) {
                        return QString("%1 counter %2 is %3").arg(c["name"].toString(), it.key()).arg(card->getCounter(id));
                    }
                }
            }
        }
        const QJsonObject counterExp = e["counters"].toObject(); // {"A": {"Energy": 2}}: player counters by name
        for (auto it = counterExp.begin(); it != counterExp.end(); ++it) {
            Server_Player *p = playerOf(it.key());
            const QJsonObject want = it.value().toObject();
            for (auto n = want.begin(); n != want.end(); ++n) {
                const Server_Counter *ctr = p ? counterNamed(p, n.key()) : nullptr;
                if ((ctr ? ctr->getCount() : 0) != n.value().toInt()) {
                    return QString("%1 counter %2 is %3").arg(it.key(), n.key()).arg(ctr ? ctr->getCount() : 0);
                }
            }
        }
        const QJsonObject lotExp = e["restricted_mana"].toObject(); // {"A": [{color, count, restriction}]}: exact
        for (auto it = lotExp.begin(); it != lotExp.end(); ++it) {
            Server_Player *p = playerOf(it.key());
            if (!p) {
                return "unknown player " + it.key();
            }
            QStringList have;
            QStringList want;
            for (const rules::ManaLot &lot : p->restrictedMana().lots()) {
                have << QString("%1 %2 %3").arg(lot.count).arg(QString("wubrgc").at(lot.type)).arg(lot.restriction.text());
            }
            for (const QJsonValue &v : it.value().toArray()) {
                const QJsonObject m = v.toObject();
                want << QString("%1 %2 %3").arg(m["count"].toInt(1)).arg(m["color"].toString(), m["restriction"].toString());
            }
            have.sort();
            want.sort();
            if (have != want) {
                return QString("%1 restricted mana is [%2], expected [%3]").arg(it.key(), have.join(" | "), want.join(" | "));
            }
        }
        if (e.contains("targets")) { // the answer of a query_targets step
            const QJsonObject want = e["targets"].toObject();
            if (!lastTargets) {
                return "expected a valid-targets answer, none came";
            }
            static const QStringList statuses = {"OK", "NO_SCRIPT", "NO_TARGETS", "UNSUPPORTED"};
            const QString status = statuses.value(int(lastTargets->status()));
            if (status != want["status"].toString("OK")) {
                return QString("targets status is %1 %2").arg(status, QString::fromStdString(lastTargets->reason()));
            }
            if (want.contains("cards")) {
                QStringList have;
                QStringList wantCards;
                for (const auto &ref : lastTargets->legal_cards()) {
                    for (int p = 0; p < nPlayers; ++p) {
                        if (players[p]->getPlayerId() != ref.player_id()) {
                            continue;
                        }
                        Server_CardZone *z = zone(players[p], ref.zone() == "stack" ? ZoneNames::STACK : ZoneNames::TABLE);
                        const Server_Card *card = z->getCard(ref.card_id());
                        have << QString(QChar('A' + p)) + ":" + (card ? card->getName() : QString("?"));
                    }
                }
                for (const QJsonValue &v : want["cards"].toArray()) {
                    wantCards << v.toString();
                }
                have.sort();
                wantCards.sort();
                if (have != wantCards) {
                    return QString("legal target cards are [%1], expected [%2]").arg(have.join(", "), wantCards.join(", "));
                }
            }
            if (want.contains("players")) {
                QStringList have;
                QStringList wantPlayers;
                for (int p = 0; p < nPlayers; ++p) {
                    for (const int id : lastTargets->legal_player_ids()) {
                        if (players[p]->getPlayerId() == id) {
                            have << QString(QChar('A' + p));
                        }
                    }
                }
                for (const QJsonValue &v : want["players"].toArray()) {
                    wantPlayers << v.toString();
                }
                wantPlayers.sort();
                if (have != wantPlayers) {
                    return QString("legal target players are [%1]").arg(have.join(", "));
                }
            }
        }
        if (e.contains("gaps")) {
            // The game's gap records: each listed entry must match one record by substring; [] means no record.
            const auto records = game->gapRecorder().snapshot().gaps;
            QStringList have;
            for (const auto &g : records) {
                have << QString("code=%1 card=%2 api=%3 site=%4 detail=%5").arg(g.code, g.card, g.api, g.site, g.detail);
            }
            const QJsonArray want = e["gaps"].toArray();
            if (want.isEmpty() && !have.isEmpty()) {
                return "expected no gap records, got: " + have.join(" | ");
            }
            for (const QJsonValue &v : want) {
                const QJsonObject w = v.toObject();
                bool hit = false;
                for (const auto &g : records) {
                    hit = hit || (g.code.contains(w["code"].toString()) && g.card.contains(w["card"].toString()) &&
                                  g.api.contains(w["api"].toString()) && g.site.contains(w["site"].toString()) &&
                                  g.detail.contains(w["detail"].toString()));
                }
                if (!hit) {
                    return "no matching gap record; records: " + (have.isEmpty() ? QString("(none)") : have.join(" | "));
                }
            }
        }
        if (e.contains("offers")) {
            QStringList want;
            for (const QJsonValue &v : e["offers"].toArray()) {
                want << v.toObject()["owner"].toString("A") + ":" + v.toObject()["source"].toString();
            }
            want.sort();
            if (offerList() != want) {
                return QString("offers are [%1], expected [%2]").arg(offerList().join(", "), want.join(", "));
            }
        }
        if (e.contains("offer_order")) {
            // Controllers of the offered triggers in the game-wide stack order, bottom first.
            QStringList want;
            for (const QJsonValue &v : e["offer_order"].toArray()) {
                want << v.toString();
            }
            QStringList have;
            for (const auto &ref : game->stack().getStackOrder()) {
                for (int p = 0; p < nPlayers; ++p) {
                    if (players[p]->getPlayerId() != ref.playerId) {
                        continue;
                    }
                    const Server_CardZone *stack = players[p]->getZones().value(ZoneNames::STACK, nullptr);
                    for (const Server_Card *card : stack ? stack->getCards() : QList<Server_Card *>()) {
                        if (card->getId() == ref.cardId && card->isOfferedTrigger()) {
                            have << QString(QChar('A' + p));
                        }
                    }
                }
            }
            if (have != want) {
                return QString("offer order is [%1], expected [%2]").arg(have.join(", "), want.join(", "));
            }
        }
        if (e.contains("prompt")) {
            const QJsonObject p = e["prompt"].toObject();
            if (!lastPrompt.has_prompt()) {
                return "expected a prompt, none opened";
            }
            const auto &prompt = lastPrompt.prompt();
            static const QMap<QString, int> kinds = {{"CONFIRM", 0},   {"PICK_PLAYER", 1}, {"PICK_CARDS", 2},
                                                     {"PICK_MODE", 3}, {"PICK_TEXT", 4},   {"DIVIDE", 5},
                                                     {"ORDER_CARDS", 6}, {"UNLESS_PAY", 7}, {"PICK_AMOUNTS", 8}};
            if (p.contains("kind") && int(prompt.kind()) != kinds.value(p["kind"].toString(), -1)) {
                return QString("prompt kind is %1, expected %2").arg(int(prompt.kind())).arg(p["kind"].toString());
            }
            if (p.contains("min") && int(prompt.min()) != p["min"].toInt()) {
                return QString("prompt min is %1").arg(prompt.min());
            }
            if (p.contains("max") && int(prompt.max()) != p["max"].toInt()) {
                return QString("prompt max is %1").arg(prompt.max());
            }
        }
        const QJsonObject taxExp = e["tax"].toObject(); // {"A:Name": n}: commander tax counter
        for (auto it = taxExp.begin(); it != taxExp.end(); ++it) {
            Server_Card *c = find({{"card", it.key().mid(2)}}, "card", it.key().left(1), "command");
            if (!c) {
                c = find({{"card", it.key().mid(2)}}, "card", it.key().left(1));
            }
            Server_Player *owner = playerOf(it.key().left(1));
            const Server_Counter *tax = c && owner ? owner->getCounters().value(owner->getCommanderTaxCounterId(c), nullptr) : nullptr;
            if (!tax || tax->getCount() != it.value().toInt()) {
                return QString("tax %1 is %2, expected %3").arg(it.key()).arg(tax ? tax->getCount() : -1).arg(it.value().toInt());
            }
        }
        const QJsonObject cdExp = e["commander_damage"].toObject(); // {"B:Name": n}: B's counter for A's commander
        for (auto it = cdExp.begin(); it != cdExp.end(); ++it) {
            const QStringList parts = it.key().split(':'); // victim:ownerOfCommander:commander
            Server_Player *victim = parts.size() == 3 ? playerOf(parts[0]) : nullptr;
            Server_Card *c = parts.size() == 3 ? find({{"card", parts[2]}}, "card", parts[1]) : nullptr;
            const Server_Counter *ctr =
                victim && c ? victim->getCounters().value(victim->getCommanderDamageCounterId(c), nullptr) : nullptr;
            if (!ctr || ctr->getCount() != it.value().toInt()) {
                return QString("commander damage %1 is %2, expected %3").arg(it.key()).arg(ctr ? ctr->getCount() : -1).arg(it.value().toInt());
            }
        }
        const QJsonObject concededExp = e["conceded"].toObject(); // {"C": true}: eliminated from the game
        for (auto it = concededExp.begin(); it != concededExp.end(); ++it) {
            Server_Player *p = playerOf(it.key());
            if (!p || p->getConceded() != it.value().toBool()) {
                return QString("%1 conceded is %2, expected %3").arg(it.key()).arg(p && p->getConceded()).arg(it.value().toBool());
            }
        }
        if (e.contains("paid")) { // the last pay_cost answered paid true/false
            if (!lastPaySeen || lastPayPaid != e["paid"].toBool()) {
                return QString("pay_cost paid is %1 (%2), expected %3")
                    .arg(lastPaySeen ? (lastPayPaid ? "true" : "false") : "not answered", lastPayWhy)
                    .arg(e["paid"].toBool());
            }
        }
        if (e.contains("combat_issues")) {
            // The advisory issues of the combat as last announced: each listed substring must be in some issue; an
            // empty list means no issue at all.
            const QJsonArray want = e["combat_issues"].toArray();
            if (want.isEmpty() && !g_combatIssues.isEmpty()) {
                return "expected no combat issues, got: " + g_combatIssues.join(" | ");
            }
            for (const QJsonValue &w : want) {
                bool hit = false;
                for (const QString &issue : g_combatIssues) {
                    hit = hit || issue.contains(w.toString());
                }
                if (!hit) {
                    return QString("no combat issue containing '%1'; issues: %2")
                        .arg(w.toString(), g_combatIssues.isEmpty() ? QString("(none)") : g_combatIssues.join(" | "));
                }
            }
        }
        const QJsonObject noticeExp = e["notices"].toObject(); // {"COMMANDER_DAMAGE_LETHAL": true}: sent by the last command
        for (auto it = noticeExp.begin(); it != noticeExp.end(); ++it) {
            Event_GameLogNotice::NoticeType type;
            if (!Event_GameLogNotice::NoticeType_Parse(it.key().toStdString(), &type)) {
                return "unknown notice type " + it.key();
            }
            if (lastNotices.contains(int(type)) != it.value().toBool()) {
                return QString("notice %1 sent is %2, expected %3").arg(it.key()).arg(lastNotices.contains(int(type))).arg(it.value().toBool());
            }
        }
        if (e.contains("active")) {
            const Server_Player *p = playerOf(e["active"].toString());
            if (!p || game->turn().getActivePlayer() != p->getPlayerId()) {
                return QString("the active player is not %1").arg(e["active"].toString());
            }
        }
        if (e.contains("phase") && game->turn().getActivePhase() != phaseOf(e["phase"].toString())) {
            return QString("the phase is %1, expected %2").arg(game->turn().getActivePhase()).arg(e["phase"].toString());
        }
        if (e.contains("plan")) {
            // The server's own combat damage plan (the step must be a "deal_combat_damage" with preview).
            const QJsonObject want = e["plan"].toObject();
            if (!lastPlan) {
                return "expected a combat damage plan, none answered";
            }
            if (want.contains("can_deal") && lastPlan->can_deal() != want["can_deal"].toBool()) {
                return QString("plan can_deal is %1").arg(lastPlan->can_deal());
            }
            for (const char *key : {"poison_delta", "life_delta"}) {
                const QJsonObject deltas = want[key].toObject();
                for (auto it = deltas.begin(); it != deltas.end(); ++it) {
                    const Server_Player *pl = playerOf(it.key());
                    int have = 0;
                    for (const auto &t : lastPlan->total()) {
                        if (pl && t.player_id() == pl->getPlayerId()) {
                            have = QString(key) == "poison_delta" ? t.poison_delta() : t.life_delta();
                        }
                    }
                    if (have != it.value().toInt()) {
                        return QString("plan %1 for %2 is %3, expected %4").arg(key, it.key()).arg(have).arg(it.value().toInt());
                    }
                }
            }
            if (want.contains("assignments")) {
                QStringList have;
                QStringList wantList;
                for (const auto &a : lastPlan->assignment()) {
                    const Server_Card *src = nullptr;
                    const Server_Card *tgt = nullptr;
                    for (int p = 0; p < nPlayers; ++p) {
                        Server_CardZone *tz = players[p]->getZones().value(ZoneNames::TABLE, nullptr);
                        if (players[p]->getPlayerId() == a.source_player_id() && tz) {
                            src = tz->getCard(a.source_card_id());
                        }
                        if (players[p]->getPlayerId() == a.target_player_id() && tz && a.target_card_id() >= 0) {
                            tgt = tz->getCard(a.target_card_id());
                        }
                    }
                    have << QString("%1>%2=%3%4%5")
                                .arg(src ? src->getName() : "?", tgt ? tgt->getName() : QString("player"))
                                .arg(a.amount())
                                .arg(a.poison() ? " poison" : "", a.trample_over() ? " trample" : "");
                }
                for (const QJsonValue &v : want["assignments"].toArray()) {
                    const QJsonObject a = v.toObject();
                    wantList << QString("%1>%2=%3%4%5")
                                    .arg(a["source"].toString(), a["target"].toString("player"))
                                    .arg(a["amount"].toInt())
                                    .arg(a["poison"].toBool() ? " poison" : "", a["trample_over"].toBool() ? " trample" : "");
                }
                have.sort();
                wantList.sort();
                if (have != wantList) {
                    return QString("plan assignments are [%1], expected [%2]").arg(have.join("; "), wantList.join("; "));
                }
            }
        }
        const QJsonObject poisonExp = e["poison"].toObject();
        for (auto it = poisonExp.begin(); it != poisonExp.end(); ++it) {
            Server_Player *pl = playerOf(it.key());
            const Server_Counter *ctr = pl ? pl->getCounters().value(pl->getPoisonCounterId(), nullptr) : nullptr;
            if (!ctr || ctr->getCount() != it.value().toInt()) {
                return QString("%1's poison is %2, expected %3").arg(it.key()).arg(ctr ? ctr->getCount() : -1).arg(it.value().toInt());
            }
        }
        const QJsonObject lifeExp = e["life"].toObject();
        for (auto it = lifeExp.begin(); it != lifeExp.end(); ++it) {
            const int p = it.key().isEmpty() ? 0 : qBound(0, it.key()[0].unicode() - 'A', nPlayers - 1);
            if (life(p) != it.value().toInt()) {
                return QString("%1's life is %2, expected %3").arg(it.key()).arg(life(p)).arg(it.value().toInt());
            }
        }
        // {"A": {"r": 2}}: the seat's floating mana by colour (w u b r g c); colours not listed are not checked.
        const QJsonObject poolExp = e["mana_pool"].toObject();
        for (auto it = poolExp.begin(); it != poolExp.end(); ++it) {
            const int p = it.key().isEmpty() ? 0 : qBound(0, it.key()[0].unicode() - 'A', nPlayers - 1);
            const QJsonObject colours = it.value().toObject();
            for (auto cit = colours.begin(); cit != colours.end(); ++cit) {
                const QChar letter = cit.key().isEmpty() ? QChar('?') : cit.key()[0].toUpper();
                const Server_Counter *ctr = players[p]->getCounters().value(ManaTapper::counterIdFor(players[p], letter), nullptr);
                const int have = ctr ? ctr->getCount() : 0;
                if (have != cit.value().toInt()) {
                    return QString("%1's %2 mana is %3, expected %4").arg(it.key(), letter).arg(have).arg(cit.value().toInt());
                }
            }
        }
        return {};
    }
};

// ----- gtest wiring -----------------------------------------------------------------------------------------------

class ScenarioTest : public ::testing::Test
{
public:
    explicit ScenarioTest(QJsonObject _scenario, QString _file) : scenario(std::move(_scenario)), file(std::move(_file))
    {
    }

    void TestBody() override
    {
        if (g_cards.isEmpty()) {
            if (qEnvironmentVariable("VERIFY_STRICT") == "1") {
                FAIL() << "no cards folder (FORGE_CARDSFOLDER or --cards); a skip is not a pass under verify.sh";
            }
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set: this scenario was not played";
        }
        ScenarioRun run(scenario);
        const QString error = run.play();
        const QString xfail = scenario["xfail"].toString();
        if (!error.isEmpty() && !g_transcripts.isEmpty()) {
            QDir().mkpath(g_transcripts);
            QFile out(g_transcripts + "/" + QFileInfo(file).completeBaseName() + "-" +
                      scenario["name"].toString() + ".txt");
            if (out.open(QIODevice::WriteOnly | QIODevice::Text)) {
                out.write((error + "\n" + run.log.join("\n") + "\n").toUtf8());
            }
        }
        if (!xfail.isEmpty()) {
            if (error.isEmpty()) {
                FAIL() << "expected to fail (" << xfail.toStdString() << ") but passes: remove \"xfail\" from "
                       << file.toStdString();
            }
            std::cout << "[  XFAIL   ] " << scenario["name"].toString().toStdString() << ": " << error.toStdString()
                      << "\n             waiting on: " << xfail.toStdString() << std::endl;
            return;
        }
        if (!error.isEmpty()) {
            ADD_FAILURE() << scenario["name"].toString().toStdString() << ": " << error.toStdString() << "\n"
                          << run.log.join("\n").toStdString();
        }
    }

private:
    QJsonObject scenario;
    QString file;
};

QString testName(const QString &name)
{
    QString out;
    for (const QChar c : name) {
        out += c.isLetterOrNumber() ? c : QChar('_');
    }
    return out;
}

/// Fails when a scenario is missing from the run, which would otherwise pass without it.
class ScenarioFilesTest : public ::testing::Test
{
public:
    explicit ScenarioFilesTest(QStringList _problems) : problems(std::move(_problems))
    {
    }

    void TestBody() override
    {
        for (const QString &problem : problems) {
            ADD_FAILURE() << problem.toStdString();
        }
        if (!g_cards.isEmpty() && !QDir(g_cards).exists()) {
            ADD_FAILURE() << "the cards folder (FORGE_CARDSFOLDER or --cards) does not exist: "
                          << g_cards.toStdString();
        }
    }

private:
    QStringList problems;
};

void registerScenarios()
{
    QStringList problems; // reported by ScenarioFiles.AllRegistered
    QSet<QString> registered;
    QStringList files;
    QDirIterator it(g_dir, {"*.json"}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        files << it.next();
    }
    files.sort();
    if (files.isEmpty()) {
        problems << QString("no scenario files (*.json) found under %1: nothing was played").arg(g_dir);
    }
    for (const QString &path : files) {
        QJsonParseError parseError;
        const QJsonDocument doc = QJsonDocument::fromJson(readFile(path).toUtf8(), &parseError);
        if (parseError.error != QJsonParseError::NoError) {
            problems << QString("%1 can't be read: %2").arg(path, parseError.errorString());
            continue;
        }
        QJsonArray list = doc.isArray() ? doc.array() : QJsonArray{doc.object()};
        const QString suite = QDir(g_dir).relativeFilePath(path).replace('/', '_').chopped(5);
        for (const QJsonValue &v : list) {
            const QJsonObject scenario = v.toObject();
            if (scenario["name"].toString().isEmpty()) {
                problems << QString("%1 has a scenario without a name").arg(path);
                continue;
            }
            // CTest keeps only one of two tests with the same name.
            const QString fullName = testName(suite) + "." + testName(scenario["name"].toString());
            if (registered.contains(fullName)) {
                problems << QString("%1 has a second scenario called %2").arg(path, fullName);
                continue;
            }
            registered.insert(fullName);
            const QString file = path;
            ::testing::RegisterTest(testName(suite).toUtf8().constData(),
                                    testName(scenario["name"].toString()).toUtf8().constData(), nullptr, nullptr,
                                    __FILE__, __LINE__,
                                    [scenario, file]() -> ::testing::Test * { return new ScenarioTest(scenario, file); });
        }
    }
    ::testing::RegisterTest("ScenarioFiles", "AllRegistered", nullptr, nullptr, __FILE__, __LINE__,
                            [problems]() -> ::testing::Test * { return new ScenarioFilesTest(problems); });
}

} // namespace

int main(int argc, char **argv)
{
    g_cards = qEnvironmentVariable("FORGE_CARDSFOLDER");
    std::vector<char *> rest;
    for (int i = 0; i < argc; ++i) {
        const QString arg = QString::fromLocal8Bit(argv[i]);
        auto value = [&](const char *flag) -> QString {
            return arg == flag && i + 1 < argc ? QString::fromLocal8Bit(argv[++i]) : QString();
        };
        if (arg == "--dir") {
            g_dir = value("--dir");
        } else if (arg == "--cards") {
            g_cards = value("--cards");
        } else if (arg == "--transcripts") {
            g_transcripts = value("--transcripts");
        } else {
            rest.push_back(argv[i]);
        }
    }
    int restCount = int(rest.size());
    ::testing::InitGoogleTest(&restCount, rest.data());
    registerScenarios();
    return RUN_ALL_TESTS();
}
