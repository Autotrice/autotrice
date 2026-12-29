/** @file change_zone_forget_test.cpp
 *  @brief ChangeZone ForgetOtherRemembered$: only the cards the link moves stay remembered. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"pick", "Name:Test Pick\nManaCost:U\nTypes:Sorcery\n"
             "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | Hidden$ True | ChangeType$ Bear.YouOwn | "
             "ChangeNum$ 2 | Mandatory$ True | RememberChanged$ True | SubAbility$ DBNext\n"
             "SVar:DBNext:DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | Hidden$ True | ChangeType$ "
             "Golem.YouOwn | Mandatory$ True | RememberChanged$ True | ForgetOtherRemembered$ True | "
             "SubAbility$ DBGain\n"
             "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ X\nSVar:X:Remembered$Amount\n"},
    {"back", "Name:Test Back\nManaCost:U\nTypes:Sorcery\n"
             "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | Hidden$ True | ChangeType$ Bear.YouOwn | "
             "ChangeNum$ 2 | Mandatory$ True | RememberChanged$ True | SubAbility$ DBNext\n"
             "SVar:DBNext:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Hand | "
             "ForgetOtherRemembered$ True | "
             "SubAbility$ DBGain\n"
             "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ X\nSVar:X:Remembered$Amount\n"},
    {"search", "Name:Test Search\nManaCost:U\nTypes:Sorcery\n"
               "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | Hidden$ True | ChangeType$ Bear.YouOwn | "
               "ChangeNum$ 2 | Mandatory$ True | RememberChanged$ True | SubAbility$ DBNext\n"
               "SVar:DBNext:DB$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Golem | "
               "RememberChanged$ True | ForgetOtherRemembered$ True | "
               "SubAbility$ DBGain\n"
               "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ X\nSVar:X:Remembered$Amount\n"},
    {"mill", "Name:Test Mill\nManaCost:U\nTypes:Sorcery\n"
             "A:SP$ Mill | NumCards$ 3 | Defined$ You | RememberMilled$ True | SubAbility$ DBPick\n"
             "SVar:DBPick:DB$ ChangeZone | Hidden$ True | Origin$ Graveyard,Exile | Destination$ Hand | "
             "ChangeType$ Bear.IsRemembered | RememberChanged$ True | ForgetOtherRemembered$ True | "
             "SubAbility$ DBGain\n"
             "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ X\nSVar:X:Remembered$Amount\n"},
    {"again", "Name:Test Again\nManaCost:U\nTypes:Sorcery\n"
              "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | Hidden$ True | ChangeType$ Bear.YouOwn | "
              "ChangeNum$ 2 | Mandatory$ True | RememberChanged$ True | SubAbility$ DBNext\n"
              "SVar:DBNext:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Hand | "
              "RememberChanged$ True | ForgetOtherRemembered$ True | SubAbility$ DBGain\n"
              "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ X\nSVar:X:Remembered$Amount\n"},
    {"exilepick", "Name:Test Exilepick\nManaCost:U\nTypes:Sorcery\n"
                  "A:SP$ ChangeZone | Origin$ Library | Destination$ Exile | ChangeType$ Golem | ChangeNum$ 5 | "
                  "Mandatory$ True | RememberChanged$ True | SubAbility$ DBPick\n"
                  "SVar:DBPick:DB$ ChangeZone | Hidden$ True | Origin$ Exile | Destination$ Hand | "
                  "ChangeType$ Golem.IsRemembered | ForgetChanged$ True | SubAbility$ DBGain\n"
                  "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ X\nSVar:X:Remembered$Amount\n"},
    {"exileany", "Name:Test Exileany\nManaCost:U\nTypes:Sorcery\n"
                 "A:SP$ ChangeZone | Origin$ Exile | Destination$ Hand | Hidden$ True | ChangeType$ Bear.YouOwn | "
                 "ChangeNum$ 1 | Mandatory$ True\n"},
    {"exileopp", "Name:Test Exileopp\nManaCost:U\nTypes:Sorcery\n"
                 "A:SP$ ChangeZone | Origin$ Exile | Destination$ Hand | Hidden$ True | ChangeType$ Bear.YouOwn | "
                 "ChangeNum$ 1 | Chooser$ Opponent\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"golem", "Name:Test Golem\nManaCost:4\nTypes:Artifact Creature Golem\nPT:3/3\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Pick", "Test Back", "Test Search", "Test Mill", "Test Again", "Test Exilepick", "Test Exileany", "Test Exileopp"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 5; ++i) {
        deck.addCard("Test Golem", "main");
    }
    return deck.writeToString_Native().toStdString();
}

Event_PromptRequest requestOf(const GameEventStorage &ges, bool toOthers = false)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            item->getRecipients().testFlag(GameEventStorageItem::SendToOthers) == toOthers) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

class ChangeZoneForgetTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    void startGame()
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
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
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
    }

    /// Moves the first card called @p name from the library to the stack, so only bears are left near the top.
    static Server_Card *cast(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, stack, 0, 0), Response::RespOk);
                return stack->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static QList<int> ids(const Server_CardZone *zone)
    {
        QList<int> result;
        for (const Server_Card *card : zone->getCards()) {
            result.append(card->getId());
        }
        return result;
    }

    static QList<int> library(Server_Player *player)
    {
        return ids(player->getZones().value(ZoneNames::DECK));
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }
};

/// Moves the first card called @p name from the library to @p zoneName.
Server_Card *put(Server_Player *player, const QString &name, const QString &zoneName)
{
    Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
    Server_CardZone *target = player->getZones().value(zoneName);
    const QList<Server_Card *> cards = deck->getCards();
    for (int i = 0; i < cards.size(); ++i) {
        if (cards[i]->getName() == name) {
            CardToMove move;
            move.set_card_id(i);
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, deck, {&move}, target, 0, 0), Response::RespOk);
            return target->getCards().last();
        }
    }
    ADD_FAILURE() << "no " << name.toStdString();
    return nullptr;
}

int count(Server_Player *player, const QString &zoneName, const QString &name)
{
    int n = 0;
    for (const Server_Card *card : player->getZones().value(zoneName)->getCards()) {
        n += card->getName() == name ? 1 : 0;
    }
    return n;
}

QStringList reasonsFor(const char *link)
{
    return rules::checkAbilityLink(rules::ScriptAbility::parse(link));
}

TEST_F(ChangeZoneForgetTest, SupportCheck)
{
    const QStringList blocked{QStringLiteral("param:ChangeZone.ForgetOtherRemembered")};
    EXPECT_EQ(reasonsFor("SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | "
                         "RememberChanged$ True | ForgetOtherRemembered$ True"),
              QStringList{});
    EXPECT_EQ(reasonsFor("SP$ ChangeZone | Origin$ Library | Destination$ Exile | ChangeType$ Artifact | "
                         "RememberChanged$ True | ForgetOtherRemembered$ True"),
              QStringList{});
    EXPECT_EQ(reasonsFor("DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield | "
                         "Transformed$ True | ForgetOtherRemembered$ True"),
              QStringList{});
    // Without RememberChanged$, or with several players' picks, it stays manual.
    EXPECT_EQ(reasonsFor("SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | "
                         "ForgetOtherRemembered$ True"),
              blocked);
    EXPECT_EQ(reasonsFor("SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | "
                         "DefinedPlayer$ Player | RememberChanged$ True | ForgetOtherRemembered$ True"),
              blocked);
}

TEST_F(ChangeZoneForgetTest, APickKeepsOnlyTheMovedCardRememberedAndUndoes)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[0], "Test Golem", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Pick", ZoneNames::STACK);
    const int life = players[0]->getLifeTotal();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Bear"), 2);
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Golem"), 1);
    EXPECT_EQ(players[0]->getLifeTotal(), life + 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), life);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Golem"), 1);
}

TEST_F(ChangeZoneForgetTest, NothingToPickStillForgets)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Pick", ZoneNames::STACK);
    const int life = players[0]->getLifeTotal();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Bear"), 2);
    EXPECT_EQ(players[0]->getLifeTotal(), life);
}

TEST_F(ChangeZoneForgetTest, MovingTheRememberedCardsForgetsThemAll)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Back", ZoneNames::STACK);
    const int life = players[0]->getLifeTotal();
    const int inHand = count(players[0], ZoneNames::HAND, "Test Bear");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Bear"), inHand + 2);
    EXPECT_EQ(players[0]->getLifeTotal(), life);
}

TEST_F(ChangeZoneForgetTest, ASearchKeepsOnlyTheFoundCardRemembered)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Search", ZoneNames::STACK);
    const int life = players[0]->getLifeTotal();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest pick = requestOf(ges);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], pick.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), life + 1);
}

TEST_F(ChangeZoneForgetTest, GraveyardOrExilePickSupportCheck)
{
    const char *base = "DB$ ChangeZone | Hidden$ True | Origin$ Graveyard,Exile | Destination$ Hand | "
                       "RememberChanged$ True | ForgetOtherRemembered$ True | ChangeType$ ";
    EXPECT_EQ(reasonsFor((std::string(base) + "Land.IsRemembered,Creature.cmcLE3+IsRemembered").c_str()),
              QStringList{});
    EXPECT_FALSE(reasonsFor((std::string(base) + "Land.IsRemembered,Creature").c_str()).isEmpty());
    EXPECT_FALSE(reasonsFor((std::string(base) + "Land.!IsRemembered").c_str()).isEmpty());
    EXPECT_EQ(reasonsFor("DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield | "
                         "RememberChanged$ True | ForgetOtherRemembered$ True"),
              QStringList{});
}

TEST_F(ChangeZoneForgetTest, AMilledCardCanBePickedAndUndone)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE); // not milled by this spell: not offered
    Server_Card *spell = put(players[0], "Test Mill", ZoneNames::STACK);
    for (const char *name :
         {"Test Pick", "Test Back", "Test Search", "Test Again", "Test Exilepick", "Test Exileany", "Test Exileopp"}) {
        put(players[0], name, ZoneNames::EXILE); // so the top three cards are bears
    }
    const int life = players[0]->getLifeTotal();
    const QList<int> deck = library(players[0]);
    const int inHand = count(players[0], ZoneNames::HAND, "Test Bear");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest pick = requestOf(ges);
    ASSERT_EQ(pick.prompt().options_size(), 3);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], pick.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Bear"), inHand + 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 3);
    EXPECT_EQ(players[0]->getLifeTotal(), life + 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(library(players[0]).size(), deck.size());
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Bear"), inHand);
}

TEST_F(ChangeZoneForgetTest, MovedRememberedCardsStayRememberedWithRememberChanged)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Again", ZoneNames::STACK);
    const int life = players[0]->getLifeTotal();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), life + 2);
}

TEST_F(ChangeZoneForgetTest, ExilePickMovesARememberedCardAndForgetsIt)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Exilepick", ZoneNames::STACK);
    const int life = players[0]->getLifeTotal();
    const int golems = count(players[0], ZoneNames::HAND, "Test Golem");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest pick = requestOf(ges);
    ASSERT_EQ(pick.prompt().options_size(), 5);
    GameEventStorage found;
    ASSERT_EQ(answer(players[0], pick.prompt().prompt_id(), {0, 1, 2, 3, 4}, found), Response::RespOk);
    const Event_PromptRequest second = requestOf(found);
    ASSERT_EQ(second.prompt().options_size(), 5);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], second.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Golem"), golems + 1);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Golem"), 4);
    // ForgetChanged$ dropped the picked card: the four others are still remembered.
    EXPECT_EQ(players[0]->getLifeTotal(), life + 4);
}

TEST_F(ChangeZoneForgetTest, ExilePickOutsideTheRememberedCardsIsAutomated)
{
    const char *base = "DB$ ChangeZone | Hidden$ True | Origin$ Exile | Destination$ Hand | ChangeType$ ";
    EXPECT_EQ(reasonsFor((std::string(base) + "Bear.IsRemembered | ForgetChanged$ True").c_str()), QStringList{});
    // The exile pick is not limited to the remembered cards (automated by #1366).
    EXPECT_EQ(reasonsFor((std::string(base) + "Bear.YouOwn").c_str()), QStringList{});
    EXPECT_EQ(reasonsFor((std::string(base) + "Bear.IsRemembered,Land.YouOwn").c_str()), QStringList{});
    // An exile pick into the library still stays manual.
    EXPECT_FALSE(reasonsFor("DB$ ChangeZone | Hidden$ True | Origin$ Exile | Destination$ Library | "
                            "ChangeType$ Bear.IsRemembered")
                     .isEmpty());
    // The server runs an unremembered exile pick: the only matching card (Mandatory$, ChangeNum$ 1) goes to the hand.
    startGame();
    put(players[0], "Test Bear", ZoneNames::EXILE);
    Server_Card *spell = put(players[0], "Test Exileany", ZoneNames::STACK);
    const int inHand = count(players[0], ZoneNames::HAND, "Test Bear");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Bear"), inHand + 1);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Bear"), 0);
}

TEST_F(ChangeZoneForgetTest, ExilePickWithChooserOpponentAsksWhichOpponentThenThatPlayerPicks)
{
    EXPECT_EQ(reasonsFor("SP$ ChangeZone | Hidden$ True | Origin$ Exile | Destination$ Hand | "
                         "ChangeType$ Bear.YouOwn | Chooser$ Opponent"),
              QStringList{});
    startGame();
    put(players[0], "Test Bear", ZoneNames::EXILE);
    put(players[0], "Test Bear", ZoneNames::EXILE);
    Server_Card *spell = put(players[0], "Test Exileopp", ZoneNames::STACK);
    const int inHand = count(players[0], ZoneNames::HAND, "Test Bear");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    // With two opponents the caster is asked which one chooses.
    const Event_PromptRequest which = requestOf(ges);
    ASSERT_NE(which.prompt().prompt_id(), 0u);
    ASSERT_EQ(which.prompt().options_size(), 2);
    GameEventStorage chosen;
    ASSERT_EQ(answer(players[0], which.prompt().prompt_id(), {0}, chosen), Response::RespOk);
    // The named opponent gets the caster's exiled bears, and the caster gets none of the options.
    const Event_PromptRequest pick = requestOf(chosen);
    ASSERT_NE(pick.prompt().prompt_id(), 0u);
    EXPECT_EQ(pick.prompt().options_size(), 2);
    EXPECT_EQ(requestOf(chosen, true).prompt().options_size(), 0);
    GameEventStorage done;
    ASSERT_EQ(answer(players[1], pick.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Bear"), inHand + 1);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Bear"), 1);
}

} // namespace
