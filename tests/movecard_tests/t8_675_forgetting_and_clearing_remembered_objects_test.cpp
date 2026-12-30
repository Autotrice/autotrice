/** @file t8_675_forgetting_and_clearing_remembered_objects_test.cpp
 *  @brief t8-675 FORGETTING-AND-CLEARING-REMEMBERED-OBJECTS: forgetting the imprinted cards narrows a remembered set a
 *  RepeatEach then walks, and a Remembered count after a Clash reads what its winning branch moved. Scripts are made
 * up.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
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

const char *kScripts[][2] = {
    // Creeping Dread's shape.
    {"dread",
     "Name:Test Dread\nManaCost:3 B\nTypes:Enchantment\n"
     "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigDiscard\n"
     "SVar:TrigDiscard:DB$ Discard | Defined$ Player | NumCards$ 1 | Mode$ TgtChoose | RememberDiscarded$ True | "
     "SubAbility$ DBImprint\n"
     "SVar:DBImprint:DB$ Bookkeeping | ImprintCards$ ValidAll Card.IsRemembered+YouCtrl | SubAbility$ DBForget\n"
     "SVar:DBForget:DB$ Bookkeeping | ForgetObjects$ Imprinted | SubAbility$ DBRepeat\n"
     "SVar:DBRepeat:DB$ RepeatEach | DefinedCards$ Remembered | ClearRemembered$ True | RepeatSubAbility$ DBDmg | "
     "SubAbility$ DBCleanup\n"
     "SVar:DBDmg:DB$ LoseLife | Defined$ RememberedController | LifeAmount$ 3 | ConditionDefined$ Remembered | "
     "ConditionPresent$ Card.sharesCardTypeWith Imprinted+OppOwn\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True | ClearImprinted$ True\n"},
    // Whirlpool Whelm's shape.
    {"whelm",
     "Name:Test Whelm\nManaCost:1 U\nTypes:Instant\n"
     "A:SP$ Clash | ValidTgts$ Creature | WinSubAbility$ DBLibrary | SubAbility$ DBDeclined\n"
     "SVar:DBLibrary:DB$ ChangeZone | DefinedPlayer$ TargetedController | Origin$ Battlefield | Destination$ Library | "
     "LibraryPosition$ 0 | RememberChanged$ True | ChangeType$ Card.targetedBy | Hidden$ True | Chooser$ You\n"
     "SVar:DBDeclined:DB$ ChangeZone | Defined$ Targeted | Origin$ Battlefield | Destination$ Hand | "
     "ConditionCheckSVar$ X | ConditionSVarCompare$ EQ0 | SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
     "SVar:X:Remembered$Amount\n"},
    // Megatron, Tyrant // Destructive Force's Remembered gates.
    {"megatron",
     "Name:Test Tyrant\nManaCost:3 R W B\nTypes:Legendary Artifact Creature Robot\nPT:7/5\n"
     "T:Mode$ Phase | Phase$ Main2 | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigConvert | "
     "OptionalDecider$ You\n"
     "SVar:TrigConvert:DB$ SetState | Mode$ Transform | RememberChanged$ True | SubAbility$ DBMana\n"
     "SVar:DBMana:DB$ Mana | ConditionDefined$ Remembered | ConditionPresent$ Card | Produced$ C | Amount$ X | "
     "SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
     "SVar:X:Count$LifeOppsLostThisTurn\n"
     "AlternateMode:DoubleFaced\n\nALTERNATE\n\n"
     "Name:Test Destructive Force\nManaCost:no cost\nTypes:Legendary Artifact Vehicle\nPT:4/5\n"
     "A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 5 | RememberRedirectedExcess$ True | "
     "ExcessDamage$ TargetedController | SubAbility$ DBConvert\n"
     "SVar:DBConvert:DB$ SetState | ConditionCheckSVar$ Count$RememberedNumber | Mode$ Transform | "
     "SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"giant", "Name:Test Giant\nManaCost:3 R R\nTypes:Creature Giant\nPT:5/5\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Dread", "Test Whelm"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 3; ++i) {
        for (const char *name : {"Test Bear", "Test Giant"}) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ForgetRememberedTest : public ::testing::Test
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

    /// Moves the first card called @p name from the library to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || qstrcmp(from, to) == 0) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        if (name == QLatin1String("Test Bear")) {
                            card->setPT("2/2");
                        }
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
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

    Response::ResponseCode undo()
    {
        Command_UndoResolve cmd;
        GameEventStorage ges;
        const Response::ResponseCode response = players[0]->cmdUndoResolve(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    static Response::ResponseCode run(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer response(0);
        GameEventStorage ges;
        return player->processGameCommand(command, response, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return run(player, command);
    }

    /// Answers the open question with the option for the card called @p name, as the player it is put to.
    Response::ResponseCode discard(Server_Player *player, const QString &name)
    {
        const PendingResolve *pending = game->getPendingResolve();
        if (!pending || pending->responderId != player->getPlayerId()) {
            ADD_FAILURE() << "that player is not asked anything";
            return Response::RespContextError;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending->promptId);
        for (int i = 0; i < pending->spec.options.size(); ++i) {
            if (pending->spec.options[i].label == name) {
                cmd->add_option(i);
                return run(player, command);
            }
        }
        ADD_FAILURE() << name.toStdString() << " is not an option";
        return Response::RespContextError;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static bool holds(Server_Player *player, const char *zoneName, const Server_Card *card)
    {
        return zone(player, zoneName)->getCards().contains(const_cast<Server_Card *>(card));
    }

    void expectSupported(const char *text)
    {
        for (const auto &face : rules::CardScript::parse(QString::fromUtf8(text)).faces) {
            const auto support = rules::checkSupport(face);
            EXPECT_FALSE(support.vetoed) << support.vetoReasons.join(",").toStdString();
            for (const auto &ability : support.abilities) {
                EXPECT_EQ(ability.reasons.join(",").toStdString(), "") << face.name.toStdString();
            }
        }
    }

    /// Player 0's Dread triggers in upkeep; each player then discards the named card.
    void dreadUpkeep(const char *own, const char *second, const char *third)
    {
        const char *names[3] = {own, second, third};
        for (int i = 0; i < 3; ++i) {
            discarded[i] = place(players[i], names[i], ZoneNames::HAND);
            ASSERT_NE(discarded[i], nullptr);
        }
        place(players[0], "Test Dread", ZoneNames::TABLE);
        game->setActivePhase(1); // upkeep
        ASSERT_EQ(offers(players[0]).size(), 1);
        ASSERT_EQ(resolve(players[0], offers(players[0]).first()), Response::RespOk);
        for (int asked = 0; asked < 3 && game->getPendingResolve(); ++asked) {
            const int responder = game->getPendingResolve()->responderId;
            for (int i = 0; i < 3; ++i) {
                if (players[i]->getPlayerId() == responder) {
                    ASSERT_EQ(discard(players[i], names[i]), Response::RespOk);
                    break;
                }
            }
        }
        ASSERT_EQ(game->getPendingResolve(), nullptr);
    }

    /// Puts @p top on the top of @p player's library.
    static void onTop(Server_Player *player, const QString &top)
    {
        Server_Card *card = place(player, top, ZoneNames::HAND);
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, ZoneNames::HAND), {&move}, zone(player, ZoneNames::DECK), 0, 0),
                  Response::RespOk);
    }

    /// Player 0 casts the Whelm on player 1's creature, clashing with player 1; answers every question with its first
    /// option. Returns that creature.
    Server_Card *whelm(const QString &casterTop, const QString &opponentTop, const QString &creature)
    {
        Server_Card *victim = place(players[1], creature, ZoneNames::TABLE);
        onTop(players[0], casterTop);
        onTop(players[1], opponentTop);
        handBefore = zone(players[1], ZoneNames::HAND)->getCards().size();
        Server_Card *spell = place(players[0], "Test Whelm", ZoneNames::STACK);
        Command_CreateArrow arrow;
        arrow.set_start_player_id(players[0]->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(players[1]->getPlayerId());
        arrow.set_target_zone(ZoneNames::TABLE);
        arrow.set_target_card_id(victim->getId());
        GameEventStorage arrowEvents;
        EXPECT_EQ(players[0]->cmdCreateArrow(arrow, rc, arrowEvents), Response::RespOk);
        EXPECT_EQ(resolve(players[0], spell), Response::RespOk);
        for (int asked = 0; asked < 8 && game->getPendingResolve(); ++asked) {
            const PendingResolve *pending = game->getPendingResolve();
            for (Server_Player *player : players) {
                if (player->getPlayerId() == pending->responderId) {
                    GameCommand command;
                    auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
                    cmd->set_prompt_id(pending->promptId);
                    cmd->add_option(0);
                    EXPECT_EQ(run(player, command), Response::RespOk);
                    break;
                }
            }
        }
        EXPECT_EQ(game->getPendingResolve(), nullptr);
        return victim;
    }

    int handBefore = 0;
    Server_Card *discarded[3] = {};
};

TEST_F(ForgetRememberedTest, TargetCardShapesAreSupported)
{
    for (const auto &[path, text] : kScripts) {
        SCOPED_TRACE(path);
        expectSupported(text);
    }
}

TEST_F(ForgetRememberedTest, ForgettingTheImprintedDiscardOnlyHitsOpponentsWhoSharedAType)
{
    startGame();
    dreadUpkeep("Test Bear", "Test Giant", "Forest");
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(life(players[1]), 37) << "a creature for a creature";
    EXPECT_EQ(life(players[2]), 40) << "a land shares no type";
    for (int i = 0; i < 3; ++i) {
        EXPECT_TRUE(holds(players[i], ZoneNames::GRAVE, discarded[i])) << i;
    }
    ASSERT_EQ(undo(), Response::RespOk);
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(life(players[i]), 40) << i;
        EXPECT_EQ(zone(players[i], ZoneNames::GRAVE)->getCards().size(), 0) << i;
    }
}

TEST_F(ForgetRememberedTest, AWonClashThatMovesTheCreatureSkipsTheReturnToHand)
{
    startGame();
    Server_Card *victim = whelm("Test Giant", "Forest", "Test Giant");
    ASSERT_NE(victim, nullptr);
    EXPECT_TRUE(holds(players[1], ZoneNames::DECK, victim)) << "put on top of the library";
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), handBefore);
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), handBefore);
}

TEST_F(ForgetRememberedTest, ALostClashReturnsTheCreatureToHand)
{
    startGame();
    Server_Card *victim = whelm("Forest", "Test Giant", "Test Bear");
    ASSERT_NE(victim, nullptr);
    EXPECT_TRUE(holds(players[1], ZoneNames::HAND, victim)) << "returned";
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), handBefore);
}

} // namespace
