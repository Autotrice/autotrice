/** @file t8_531_counters_that_run_out_vanishing_and_fading_test.cpp
 *  @brief K:Vanishing / K:Fading enter with their counters, lose one each upkeep and are sacrificed when they run out
 *         (KW-VANISHING, KW-FADING). Scripts are made-up cards in Forge syntax plus real cards when FORGE_CARDSFOLDER
 * is set.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/zone_names.h>

// The server code's RNG entry point. Grouped movecard tests share movecard_rng.cpp; a standard test defines it here.
RNG_Abstract *rng = nullptr;

namespace
{
class LowestRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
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
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

/// The real script of @p file ("p/parallax_wave.txt"), or an empty string when FORGE_CARDSFOLDER is unset.
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

const char *kScripts[][2] = {
    {"vwall", "Name:Test Vanishing Wall\nManaCost:1\nTypes:Creature Wall\nPT:0/4\nK:Vanishing:2\n"},
    {"fwall", "Name:Test Fading Wall\nManaCost:1\nTypes:Creature Wall\nPT:0/4\nK:Fading:3\n"},
    {"fwave", "Name:Test Fading Wave\nManaCost:2 W W\nTypes:Enchantment\nK:Fading:5\n"
              "A:AB$ ChangeZone | Cost$ SubCounter<1/FADE> | ValidTgts$ Creature | Origin$ Battlefield | Destination$ "
              "Exile | SpellDescription$ Exile target creature.\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"bare", "Name:Test Bare Vanisher\nManaCost:1\nTypes:Creature Wall\nPT:0/4\nK:etbCounter:TIME:2\nK:Vanishing\n"},
    {"drain", "Name:Test Time Drain\nManaCost:1\nTypes:Creature Wall\nPT:0/4\nK:Vanishing:2\n"
              "A:AB$ RemoveCounter | Cost$ 0 | Defined$ Self | CounterType$ TIME | CounterNum$ 2 | "
              "SpellDescription$ Remove two time counters from CARDNAME.\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Vanishing Wall", "Test Fading Wall", "Test Bare Vanisher", "Test Time Drain",
                             "Test Fading Wave", "Test Bear", "Parallax Wave"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class VanishingFadingTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        const QString parallaxWave = realScript(QStringLiteral("p/parallax_wave.txt"));
        if (!parallaxWave.isEmpty()) {
            server.library.addScript(QStringLiteral("parallax_wave"), parallaxWave);
        }
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame(bool automate = true)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 3,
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
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 3; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves @p card to @p toZone with a client's Command_MoveCard, as the server sees a played card.
    Server_Card *move(Server_Player *player, Server_Card *card, const char *toZone)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        const QList<Server_Card *> before = zone(player, toZone)->getCards();
        EXPECT_EQ(send(player, command), Response::RespOk);
        for (Server_Card *moved : zone(player, toZone)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        return nullptr;
    }

    /// Takes the first card called @p name from hand or library to the battlefield.
    Server_Card *put(Server_Player *player, const QString &name)
    {
        Server_Card *inHand = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                inHand = card;
                break;
            }
        }
        if (!inHand) {
            const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
            for (int i = 0; i < deck.size() && !inHand; ++i) {
                if (deck[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
                    CardToMove cardMove;
                    cardMove.set_card_id(i); // hidden zones address a card by position
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardMove},
                                               zone(player, ZoneNames::HAND), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::HAND)->getCards()) {
                        if (!before.contains(moved)) {
                            inHand = moved;
                        }
                    }
                }
            }
        }
        if (!inHand) {
            ADD_FAILURE() << "no " << name.toStdString();
            return nullptr;
        }
        return move(player, inHand, ZoneNames::TABLE);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        passAsJudge(command, ges);
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode activateCmd(Server_Player *player, Server_Card *card, int abilityIndex)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_ability_index(abilityIndex);
        cmd->set_pay_cost(true);
        return send(player, command);
    }

    Response::ResponseCode arrowTo(Server_Player *player, Server_Card *source, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd->set_target_zone(target->getZone()->getName().toStdString());
        cmd->set_target_card_id(target->getId());
        return send(player, command);
    }

    static Server_Card *activatedToken(Server_Player *player)
    {
        const QList<Server_Card *> stack = zone(player, ZoneNames::STACK)->getCards();
        for (int i = stack.size() - 1; i >= 0; --i) {
            if (stack[i]->isOfferedAbility()) {
                return stack[i];
            }
        }
        return nullptr;
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    Response::ResponseCode phaseCmd(Server_Player *player, int newPhase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(newPhase);
        return send(player, command);
    }

    Response::ResponseCode nextTurnCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        return send(player, command);
    }

    /// Passes the turn round the table back to player 0 and moves to their upkeep. Each pass halts at the next
    /// upkeep where a phase trigger is due (even another player's, where ValidPlayer$ You offers nothing), so three
    /// passes from a just-resolved upkeep land on player 0's next one.
    void toNextUpkeepOfPlayerZero()
    {
        for (int i = 0; i < 3; ++i) {
            ASSERT_EQ(nextTurnCmd(players[game->getActivePlayer()]), Response::RespOk);
        }
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
        ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    }

    static int countersOf(const Server_Card *card, const char *type)
    {
        const int id = card ? card->counterIdForType(QString::fromLatin1(type)) : -1;
        return id >= 0 ? card->getCounter(id) : 0;
    }

    void undoResolve(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    static bool inZone(Server_Player *player, const char *zoneName, const Server_Card *card)
    {
        return zone(player, zoneName)->getCards().contains(const_cast<Server_Card *>(card));
    }

    static Server_Card *find(Server_Player *player, const char *zoneName, const QString &name)
    {
        for (Server_Card *c : zone(player, zoneName)->getCards()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    /// Resolves the one offered trigger whose source is @p card (the upkeep trigger or its sacrifice).
    Response::ResponseCode resolveOfferOf(Server_Player *player, const Server_Card *card)
    {
        for (Server_Card *offer : offers(player)) {
            if (offer->getOfferedTriggerSource() == card) {
                return resolveCmd(player, offer);
            }
        }
        ADD_FAILURE() << "no offer from the card";
        return Response::RespContextError;
    }
};

/// The keyword's own expanded lines are the ones a `K:` line never has: the etbCounter, the triggers and their SVars.
TEST(VanishingFadingParse, VanishingExpandsToEtbCountersUpkeepRemovalAndSacrifice)
{
    const rules::CardScript script =
        rules::CardScript::parse(QStringLiteral("Name:X\nTypes:Creature\nPT:1/1\nK:Vanishing:2\n"));
    ASSERT_EQ(script.faces.size(), 1);
    const rules::CardFace &face = script.faces[0];
    EXPECT_TRUE(face.keywords.contains(QStringLiteral("etbCounter:TIME:2"))) << face.keywords.join(",").toStdString();
    ASSERT_EQ(face.triggers.size(), 2);
    EXPECT_EQ(face.triggers[0].api, QStringLiteral("Phase"));
    EXPECT_EQ(face.triggers[0].param(QStringLiteral("Phase")), QStringLiteral("Upkeep"));
    EXPECT_EQ(face.triggers[0].param(QStringLiteral("ValidPlayer")), QStringLiteral("You"));
    EXPECT_EQ(face.triggers[0].param(QStringLiteral("TriggerZones")), QStringLiteral("Battlefield"));
    const rules::ScriptAbility remove =
        rules::ScriptAbility::parse(face.svars.value(face.triggers[0].param(QStringLiteral("Execute"))));
    EXPECT_EQ(remove.api, QStringLiteral("RemoveCounter"));
    EXPECT_EQ(remove.param(QStringLiteral("CounterType")), QStringLiteral("TIME"));
    EXPECT_EQ(face.triggers[1].param(QStringLiteral("CounterType")), QStringLiteral("TIME"));
    EXPECT_EQ(face.triggers[1].param(QStringLiteral("NewCounterAmount")), QStringLiteral("0"));
    const rules::ScriptAbility sacrifice =
        rules::ScriptAbility::parse(face.svars.value(face.triggers[1].param(QStringLiteral("Execute"))));
    EXPECT_EQ(sacrifice.api, QStringLiteral("Sacrifice"));

    const rules::FaceSupport support = rules::checkSupport(face);
    ASSERT_EQ(support.keywordLines.size(), 2) << "the keyword and the etbCounter it adds";
    EXPECT_TRUE(support.keywordLines[0].parsed) << support.keywordLines[0].reasons.join(",").toStdString();
    EXPECT_TRUE(support.keywordLines[1].parsed) << support.keywordLines[1].reasons.join(",").toStdString();
    for (const rules::AbilitySupport &ability : support.abilities) {
        EXPECT_TRUE(ability.reasons.isEmpty())
            << ability.source.toStdString() << ": " << ability.reasons.join(",").toStdString();
    }
}

TEST(VanishingFadingParse, FadingExpandsToEtbCountersAndOneUpkeepTriggerBranchingOnResolution)
{
    const rules::CardScript script =
        rules::CardScript::parse(QStringLiteral("Name:X\nTypes:Creature\nPT:1/1\nK:Fading:3\n"));
    ASSERT_EQ(script.faces.size(), 1);
    const rules::CardFace &face = script.faces[0];
    EXPECT_TRUE(face.keywords.contains(QStringLiteral("etbCounter:FADE:3"))) << face.keywords.join(",").toStdString();
    ASSERT_EQ(face.triggers.size(), 1) << "one upkeep trigger decides on resolution, not when offered";
    EXPECT_EQ(face.triggers[0].param(QStringLiteral("Phase")), QStringLiteral("Upkeep"));
    EXPECT_EQ(face.triggers[0].param(QStringLiteral("ValidPlayer")), QStringLiteral("You"));
    EXPECT_EQ(face.triggers[0].param(QStringLiteral("TriggerZones")), QStringLiteral("Battlefield"));
    EXPECT_FALSE(face.triggers[0].has(QStringLiteral("CheckSVar")));
    EXPECT_EQ(face.svars.value(QStringLiteral("FadingLeft")), QStringLiteral("Count$CardCounters.FADE"));
    const rules::ScriptAbility branch =
        rules::ScriptAbility::parse(face.svars.value(face.triggers[0].param(QStringLiteral("Execute"))));
    EXPECT_EQ(branch.api, QStringLiteral("Branch"));
    EXPECT_EQ(branch.param(QStringLiteral("BranchConditionSVar")), QStringLiteral("FadingLeft"));
    EXPECT_EQ(branch.param(QStringLiteral("BranchConditionSVarCompare")), QStringLiteral("GE1"));
    const rules::ScriptAbility remove =
        rules::ScriptAbility::parse(face.svars.value(branch.param(QStringLiteral("TrueSubAbility"))));
    EXPECT_EQ(remove.api, QStringLiteral("RemoveCounter"));
    EXPECT_EQ(remove.param(QStringLiteral("CounterType")), QStringLiteral("FADE"));
    const rules::ScriptAbility sacrifice =
        rules::ScriptAbility::parse(face.svars.value(branch.param(QStringLiteral("FalseSubAbility"))));
    EXPECT_EQ(sacrifice.api, QStringLiteral("Sacrifice"));

    const rules::FaceSupport support = rules::checkSupport(face);
    ASSERT_EQ(support.keywordLines.size(), 2);
    EXPECT_TRUE(support.keywordLines[0].parsed) << support.keywordLines[0].reasons.join(",").toStdString();
    EXPECT_TRUE(support.keywordLines[1].parsed) << support.keywordLines[1].reasons.join(",").toStdString();
    for (const rules::AbilitySupport &ability : support.abilities) {
        EXPECT_TRUE(ability.reasons.isEmpty())
            << ability.source.toStdString() << ": " << ability.reasons.join(",").toStdString();
    }
}

TEST(VanishingFadingParse, BareVanishingAddsNoCountersOfItsOwn)
{
    // Tidewalker: the card's own etbCounter says how many time counters it enters with; the bare keyword only adds the
    // upkeep removal and the sacrifice.
    const rules::CardScript script = rules::CardScript::parse(QStringLiteral(
        "Name:X\nTypes:Creature\nPT:0/1\nK:etbCounter:TIME:X\nSVar:X:Count$Valid Island.YouCtrl\nK:Vanishing\n"));
    const rules::CardFace &face = script.faces[0];
    ASSERT_EQ(face.keywords.size(), 2) << face.keywords.join(",").toStdString();
    EXPECT_EQ(face.keywords[0], QStringLiteral("etbCounter:TIME:X"));
    ASSERT_EQ(face.triggers.size(), 2);
}

TEST_F(VanishingFadingTest, VanishingLosesOneCounterEachUpkeepAndIsSacrificedAtZero)
{
    startGame();
    Server_Card *wall = put(players[0], "Test Vanishing Wall");
    ASSERT_NE(wall, nullptr);
    EXPECT_EQ(countersOf(wall, "TIME"), 2) << "enters with two time counters";

    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveOfferOf(players[0], wall), Response::RespOk);
    EXPECT_EQ(countersOf(wall, "TIME"), 1) << "one removed, one left";
    EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, wall));
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "the last counter is still there";

    toNextUpkeepOfPlayerZero();
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveOfferOf(players[0], wall), Response::RespOk);
    EXPECT_EQ(countersOf(wall, "TIME"), 0) << "the last counter is removed";
    ASSERT_EQ(offers(players[0]).size(), 1) << "the sacrifice waits for its trigger to resolve";
    ASSERT_EQ(resolveOfferOf(players[0], wall), Response::RespOk);
    EXPECT_EQ(find(players[0], ZoneNames::TABLE, "Test Vanishing Wall"), nullptr);
    EXPECT_NE(find(players[0], ZoneNames::GRAVE, "Test Vanishing Wall"), nullptr);

    undoResolve(players[0]);
    Server_Card *back = find(players[0], ZoneNames::TABLE, "Test Vanishing Wall");
    ASSERT_NE(back, nullptr) << "the sacrifice undoes as one unit";
    EXPECT_EQ(countersOf(back, "TIME"), 0) << "the removal stands, only the sacrifice is undone";
}

TEST_F(VanishingFadingTest, AnotherEffectRemovingTheLastCounterAlsoSacrifices)
{
    startGame();
    Server_Card *drain = put(players[0], "Test Time Drain");
    ASSERT_NE(drain, nullptr);
    EXPECT_EQ(countersOf(drain, "TIME"), 2);
    ASSERT_EQ(activateCmd(players[0], drain, 0), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], zone(players[0], ZoneNames::STACK)->getCards().last()), Response::RespOk);
    EXPECT_EQ(countersOf(drain, "TIME"), 0);
    ASSERT_EQ(offers(players[0]).size(), 1) << "the CounterRemoved trigger fires on any removal";
    ASSERT_EQ(resolveOfferOf(players[0], drain), Response::RespOk);
    EXPECT_NE(find(players[0], ZoneNames::GRAVE, "Test Time Drain"), nullptr);
}

TEST_F(VanishingFadingTest, FadingChecksBeforeRemovingAndSacrificesOnlyTheNextUpkeep)
{
    startGame();
    Server_Card *wall = put(players[0], "Test Fading Wall");
    ASSERT_NE(wall, nullptr);
    EXPECT_EQ(countersOf(wall, "FADE"), 3) << "enters with three fade counters";

    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    for (int left = 2; left >= 0; --left) {
        ASSERT_EQ(offers(players[0]).size(), 1) << "one upkeep trigger";
        ASSERT_EQ(resolveOfferOf(players[0], wall), Response::RespOk);
        EXPECT_EQ(countersOf(wall, "FADE"), left);
        EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, wall)) << "still there with " << left << " left";
        if (left > 0) {
            toNextUpkeepOfPlayerZero();
        }
    }

    // With none left the branch takes its sacrifice arm instead of removing.
    toNextUpkeepOfPlayerZero();
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveOfferOf(players[0], wall), Response::RespOk);
    EXPECT_EQ(find(players[0], ZoneNames::TABLE, "Test Fading Wall"), nullptr);
    EXPECT_NE(find(players[0], ZoneNames::GRAVE, "Test Fading Wall"), nullptr);

    undoResolve(players[0]);
    Server_Card *back = find(players[0], ZoneNames::TABLE, "Test Fading Wall");
    ASSERT_NE(back, nullptr) << "the sacrifice undoes as one unit";
    EXPECT_EQ(countersOf(back, "FADE"), 0) << "the last removal stands, only the sacrifice is undone";
}

TEST_F(VanishingFadingTest, FadingUpkeepRemovalUndoes)
{
    startGame();
    Server_Card *wall = put(players[0], "Test Fading Wall");
    ASSERT_NE(wall, nullptr);
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveOfferOf(players[0], wall), Response::RespOk);
    EXPECT_EQ(countersOf(wall, "FADE"), 2);
    undoResolve(players[0]);
    EXPECT_EQ(countersOf(wall, "FADE"), 3) << "the removed fade counter comes back";
    EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, wall));
}

/// A fading permanent that spends its last fade counter in response to its upkeep trigger has none to remove when
/// the trigger resolves, so it is sacrificed in that same upkeep (CR 702.32a).
TEST_F(VanishingFadingTest, FadingWaveSpendingItsLastCounterInResponseIsSacrificed)
{
    startGame();
    Server_Card *wave = put(players[0], "Test Fading Wave");
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_NE(wave, nullptr);
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(countersOf(wave, "FADE"), 5);
    ASSERT_TRUE(wave->setCounterByType(QStringLiteral("FADE"), 1));
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1) << "one upkeep trigger, offered while the counter is still there";

    ASSERT_EQ(activateCmd(players[0], wave, 0), Response::RespOk);
    EXPECT_EQ(countersOf(wave, "FADE"), 0) << "the activation cost removed the last fade counter";
    Server_Card *ability = activatedToken(players[0]);
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(arrowTo(players[0], ability, bear), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], ability), Response::RespOk);
    EXPECT_NE(find(players[1], ZoneNames::EXILE, "Test Bear"), nullptr) << "the response exiled the creature";

    ASSERT_EQ(resolveOfferOf(players[0], wave), Response::RespOk);
    EXPECT_EQ(find(players[0], ZoneNames::TABLE, "Test Fading Wave"), nullptr);
    EXPECT_NE(find(players[0], ZoneNames::GRAVE, "Test Fading Wave"), nullptr);

    undoResolve(players[0]);
    Server_Card *back = find(players[0], ZoneNames::TABLE, "Test Fading Wave");
    ASSERT_NE(back, nullptr);
    EXPECT_EQ(countersOf(back, "FADE"), 0);
}

/// Two counters with one spent in response leaves one to remove when the trigger resolves: the permanent survives.
TEST_F(VanishingFadingTest, FadingWaveWithTwoCountersAndOneSpentInResponseRemovesTheOther)
{
    startGame();
    Server_Card *wave = put(players[0], "Test Fading Wave");
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_NE(wave, nullptr);
    ASSERT_NE(bear, nullptr);
    ASSERT_TRUE(wave->setCounterByType(QStringLiteral("FADE"), 2));
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);

    ASSERT_EQ(activateCmd(players[0], wave, 0), Response::RespOk);
    EXPECT_EQ(countersOf(wave, "FADE"), 1);
    Server_Card *ability = activatedToken(players[0]);
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(arrowTo(players[0], ability, bear), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], ability), Response::RespOk);

    ASSERT_EQ(resolveOfferOf(players[0], wave), Response::RespOk);
    EXPECT_EQ(countersOf(wave, "FADE"), 0);
    EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, wave)) << "a counter was there, so it was removed instead";
    EXPECT_EQ(find(players[0], ZoneNames::GRAVE, "Test Fading Wave"), nullptr);
}

/// The real Parallax Wave script with one fade counter, its last counter spent in response to the upkeep trigger.
TEST_F(VanishingFadingTest, RealParallaxWaveSpendingItsLastCounterInResponseIsSacrificed)
{
    if (realScript(QStringLiteral("p/parallax_wave.txt")).isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *wave = put(players[0], "Parallax Wave");
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_NE(wave, nullptr);
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(countersOf(wave, "FADE"), 5) << "Parallax Wave enters with five fade counters";
    ASSERT_TRUE(wave->setCounterByType(QStringLiteral("FADE"), 1));
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1) << "one upkeep trigger for Fading:5";

    ASSERT_EQ(activateCmd(players[0], wave, 0), Response::RespOk);
    EXPECT_EQ(countersOf(wave, "FADE"), 0) << "Parallax Wave's cost removed its last fade counter";
    Server_Card *ability = activatedToken(players[0]);
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(arrowTo(players[0], ability, bear), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], ability), Response::RespOk);
    EXPECT_NE(find(players[1], ZoneNames::EXILE, "Test Bear"), nullptr) << "the creature was exiled";

    ASSERT_EQ(resolveOfferOf(players[0], wave), Response::RespOk);
    EXPECT_EQ(find(players[0], ZoneNames::TABLE, "Parallax Wave"), nullptr);
    EXPECT_NE(find(players[0], ZoneNames::GRAVE, "Parallax Wave"), nullptr);

    undoResolve(players[0]);
    Server_Card *back = find(players[0], ZoneNames::TABLE, "Parallax Wave");
    ASSERT_NE(back, nullptr);
    EXPECT_EQ(countersOf(back, "FADE"), 0);
}

TEST_F(VanishingFadingTest, BareVanishingUsesTheCardsOwnCounters)
{
    startGame();
    Server_Card *wall = put(players[0], "Test Bare Vanisher");
    ASSERT_NE(wall, nullptr);
    EXPECT_EQ(countersOf(wall, "TIME"), 2) << "its own etbCounter, not one extra from the keyword";
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveOfferOf(players[0], wall), Response::RespOk);
    EXPECT_EQ(countersOf(wall, "TIME"), 1);
}

TEST_F(VanishingFadingTest, AutomationOffAutomatesNothing)
{
    startGame(false);
    Server_Card *wall = put(players[0], "Test Vanishing Wall");
    ASSERT_NE(wall, nullptr);
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_EQ(countersOf(wall, "TIME"), 0) << "the players add the counters by hand";
}

} // namespace
