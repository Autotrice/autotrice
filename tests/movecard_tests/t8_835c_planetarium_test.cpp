/** @file t8_835c_planetarium_test.cpp
 *  @brief Planetarium of Wan Shi Tong: its Scry/Surveil triggers, TurnBegin Static ClearRemembered and
 *         Remembered-reading gates are all supported.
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

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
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
const char *kPlanetarium =
    "Name:Planetarium of Wan Shi Tong\nManaCost:6\nTypes:Legendary Artifact\n"
    "A:AB$ Scry | Cost$ 1 T | ScryNum$ 2 | SpellDescription$ Scry 2.\n"
    "T:Mode$ Scry | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigPeek | PresentDefined$ Remembered | "
    "IsPresent$ Card.ThisTurnCast | PresentCompare$ EQ0 | TriggerDescription$ x\n"
    "T:Mode$ Surveil | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigPeek | Secondary$ True | "
    "PresentDefined$ Remembered | IsPresent$ Card.ThisTurnCast | PresentCompare$ EQ0 | TriggerDescription$ x\n"
    "SVar:TrigPeek:DB$ PeekAndReveal | NoReveal$ True | SubAbility$ TrigPlay\n"
    "SVar:TrigPlay:DB$ Play | Defined$ TopOfLibrary | WithoutManaCost$ True | ValidSA$ Spell | Optional$ True | "
    "RememberPlayed$ True | ConditionDefined$ Remembered | ConditionPresent$ Card.ThisTurnCast | "
    "ConditionCompare$ EQ0\n"
    "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | Execute$ DBCleanup | "
    "Static$ True\n"
    "T:Mode$ TurnBegin | ValidPlayer$ Player | Execute$ DBCleanup | Static$ True\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n";

class QuietRng : public RNG_Abstract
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

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Planetarium of Wan Shi Tong", "main");
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Scry Two", "main");
    }
    for (int i = 0; i < 14; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PlanetariumTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        server.library.addScript("planetarium", kPlanetarium);
        server.library.addScript("bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n");
        server.library.addScript("scrytwo", "Name:Test Scry Two\nManaCost:1\nTypes:Sorcery\nA:SP$ Scry | ScryNum$ 2\n");
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
        for (int i = 0; i < 2; ++i) {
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

    void startGame()
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 2,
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
        game = new Server_Game(config, &room);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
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

    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        const QList<Server_Card *> cards = zone(player, ZoneNames::DECK)->getCards();
        for (int index = 0; index < cards.size(); ++index) {
            if (cards[index]->getName() != name) {
                continue;
            }
            const QList<Server_Card *> before = zone(player, to)->getCards();
            CardToMove move;
            move.set_card_id(index);
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, zone(player, to), 0, 0),
                      Response::RespOk);
            for (Server_Card *card : zone(player, to)->getCards()) {
                if (!before.contains(card)) {
                    return card;
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode nextTurnCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        return send(player, command);
    }

    /// Resolves @p card (a spell or an offered trigger) and answers every prompt it opens: a yes/no with
    /// @p confirmOption (0: yes), any other pick with nothing chosen. Returns whether a prompt was opened.
    bool resolveAnswering(Server_Player *player, Server_Card *card, int confirmOption)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        bool opened = false;
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        for (int guard = 0; guard < 8; ++guard) {
            ServerInfo_Prompt prompt;
            for (const auto *item : ges.getGameEventList()) {
                const GameEvent &event = item->getGameEvent();
                if (event.HasExtension(Event_PromptRequest::ext) &&
                    !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                    prompt = event.GetExtension(Event_PromptRequest::ext).prompt();
                }
            }
            ges.sendToGame(game);
            if (prompt.prompt_id() == 0u) {
                break;
            }
            opened = true;
            GameCommand answer;
            auto *response = answer.MutableExtension(Command_PromptResponse::ext);
            response->set_prompt_id(prompt.prompt_id());
            if (prompt.kind() == ServerInfo_Prompt::CONFIRM && confirmOption >= 0) {
                response->add_option(static_cast<unsigned>(confirmOption));
            }
            if (prompt.kind() == ServerInfo_Prompt::ORDER_CARDS) {
                for (int i = 0; i < prompt.options_size(); ++i) {
                    response->add_option(static_cast<unsigned>(i)); // keep the order shown
                }
            }
            ges = GameEventStorage();
            EXPECT_EQ(player->processGameCommand(answer, rc, ges), Response::RespOk);
        }
        ges.sendToGame(game);
        return opened;
    }

    static QList<Server_Card *> offeredTriggers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger() && !card->isOfferedAbility()) {
                result.append(card);
            }
        }
        return result;
    }

    static int bearsOnStack(Server_Player *player)
    {
        int count = 0;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            count += card->getName() == QLatin1String("Test Bear") ? 1 : 0;
        }
        return count;
    }

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }
};
} // namespace

rules::FaceSupport supportOfPlanetarium()
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(kPlanetarium));
    return rules::checkSupport(script.faces.first());
}

TEST(T8835cPlanetariumSupport, EveryLineIsSupported)
{
    const rules::FaceSupport support = supportOfPlanetarium();
    ASSERT_EQ(support.abilities.size(), 5);
    for (const rules::AbilitySupport &line : support.abilities) {
        EXPECT_TRUE(line.supported) << line.source.toStdString() << " " << line.reasons.join(",").toStdString();
    }
    EXPECT_FALSE(support.vetoed);
}

TEST_F(PlanetariumTest, TurnBeginForgetsWhatThePermanentRemembered)
{
    startGame();
    Server_Card *planetarium = place(players[0], "Planetarium of Wan Shi Tong", ZoneNames::TABLE);
    Server_Card *forest = place(players[0], "Forest", ZoneNames::TABLE);
    ASSERT_NE(planetarium, nullptr);
    ASSERT_NE(forest, nullptr);
    planetarium->setRemembered({forest}, {}, true); // a card it cast earlier this turn
    ASSERT_EQ(planetarium->getRememberedCards().size(), 1);

    ASSERT_EQ(nextTurnCmd(players[0]), Response::RespOk);

    EXPECT_TRUE(planetarium->getRememberedCards().isEmpty());
    EXPECT_TRUE(planetarium->isRememberedKnown()) << "cleared, not unknown";

    // Undo gives the memory back exactly.
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(planetarium->getRememberedCards(), QList<Server_Card *>{forest});
    EXPECT_TRUE(planetarium->isRememberedKnown());
}

TEST_F(PlanetariumTest, ScryTriggerCastsTheTopCardOnTheTurnItEntersWithNoMemoryYet)
{
    startGame();
    ASSERT_NE(place(players[0], "Planetarium of Wan Shi Tong", ZoneNames::TABLE), nullptr);
    ASSERT_EQ(zone(players[0], ZoneNames::DECK)->getCards().first()->getName(), QString("Test Bear"));
    Server_Card *scry = place(players[0], "Test Scry Two", ZoneNames::STACK);
    ASSERT_NE(scry, nullptr);
    resolveAnswering(players[0], scry, 0);
    const QList<Server_Card *> offers = offeredTriggers(players[0]);
    ASSERT_EQ(offers.size(), 1) << "the scry offers Planetarium's trigger";
    resolveAnswering(players[0], offers.first(), 0);
    EXPECT_EQ(bearsOnStack(players[0]), 1) << "the top card is cast free: the empty memory is not 'unknown'";
}

TEST_F(PlanetariumTest, ASpellCastThisTurnStillBlocksAnotherFreeCastAfterItResolved)
{
    startGame();
    ASSERT_NE(place(players[0], "Planetarium of Wan Shi Tong", ZoneNames::TABLE), nullptr);
    resolveAnswering(players[0], place(players[0], "Test Scry Two", ZoneNames::STACK), -1);
    ASSERT_EQ(offeredTriggers(players[0]).size(), 1);
    resolveAnswering(players[0], offeredTriggers(players[0]).first(), 0);
    ASSERT_EQ(bearsOnStack(players[0]), 1);
    Server_Card *bear = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        bear = card->getName() == QLatin1String("Test Bear") ? card : bear;
    }
    ASSERT_NE(bear, nullptr);
    resolveAnswering(players[0], bear, -1); // the cast spell leaves the stack: a new object
    ASSERT_EQ(bearsOnStack(players[0]), 0);

    resolveAnswering(players[0], place(players[0], "Test Scry Two", ZoneNames::STACK), -1);
    const QList<Server_Card *> offers = offeredTriggers(players[0]);
    for (Server_Card *offer : offers) {
        resolveAnswering(players[0], offer, 0);
    }
    EXPECT_EQ(bearsOnStack(players[0]), 0) << "Do this only once each turn";
}

TEST_F(PlanetariumTest, TurnBeginClearOfMemoryAlreadyLostIsAccepted)
{
    startGame();
    Server_Card *planetarium = place(players[0], "Planetarium of Wan Shi Tong", ZoneNames::TABLE);
    ASSERT_NE(planetarium, nullptr);
    planetarium->markRememberedMissed(); // a hand-resolved write: the memory is unknown for good

    ASSERT_EQ(nextTurnCmd(players[0]), Response::RespOk);

    EXPECT_TRUE(offeredTriggers(players[0]).isEmpty()) << "the clear ran: nothing is left for a player to resolve";
    EXPECT_TRUE(planetarium->isRememberedMissed());
    EXPECT_FALSE(planetarium->isRememberedKnown());
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_TRUE(planetarium->isRememberedMissed());
    EXPECT_FALSE(planetarium->isRememberedKnown());
}
