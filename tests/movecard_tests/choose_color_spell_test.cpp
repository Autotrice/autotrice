/** @file choose_color_spell_test.cpp
 *  @brief ChooseColor in an instant or sorcery: the colour lasts for that one resolve and is read by its later links
 *         (a mass move, a mass destroy, a mass pump, a protection grant, a count); a link the server can't give it to
 *         is refused before anything is asked. Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"wisp", "Name:Test Wisp\nManaCost:U\nTypes:Creature Spirit\nPT:1/1\n"},
    {"golem", "Name:Test Golem\nManaCost:3\nTypes:Artifact Creature Golem\nPT:3/3\n"},
    {"bounce", "Name:Test Bounce\nManaCost:2\nTypes:Sorcery\n"
               "A:SP$ ChooseColor | Defined$ You | SubAbility$ DBNext\n"
               "SVar:DBNext:DB$ ChangeZoneAll | ChangeType$ Creature.ChosenColor | Origin$ Battlefield | "
               "Destination$ Hand\n"},
    {"wipe", "Name:Test Wipe\nManaCost:2\nTypes:Sorcery\n"
             "A:SP$ ChooseColor | Defined$ You | Exclude$ white,black | SubAbility$ DBNext\n"
             "SVar:DBNext:DB$ DestroyAll | ValidCards$ Creature.ChosenColor\n"},
    {"snub", "Name:Test Snub\nManaCost:2\nTypes:Sorcery\n"
             "A:SP$ ChooseColor | Defined$ You | Exclude$ white,black | SubAbility$ DBNext\n"
             "SVar:DBNext:DB$ PumpAll | ValidCards$ Creature.ChosenColor | NumAtt$ +1 | NumDef$ +1\n"},
    {"boon", "Name:Test Boon\nManaCost:2\nTypes:Instant\n"
             "A:SP$ ChooseColor | Defined$ You | SubAbility$ DBNext\n"
             "SVar:DBNext:DB$ PumpAll | ValidCards$ Creature.ChosenColor | NumAtt$ +1 | NumDef$ +1\n"},
    {"mend", "Name:Test Mend\nManaCost:2\nTypes:Sorcery\n"
             "A:SP$ ChooseColor | Defined$ You | SubAbility$ DBNext\n"
             "SVar:DBNext:DB$ GainLife | LifeAmount$ X\n"
             "SVar:X:Count$Valid Creature.ChosenColor+YouCtrl/Times.2\n"},
    {"study", "Name:Test Study\nManaCost:2\nTypes:Sorcery\n"
              "A:SP$ ChooseColor | Defined$ You | SubAbility$ DBNext\n"
              "SVar:DBNext:DB$ Draw | NumCards$ X\n"
              "SVar:X:Count$Valid Creature.ChosenColor\n"},
    {"ward", "Name:Test Ward\nManaCost:2\nTypes:Instant\n"
             "A:SP$ ChooseColor | Defined$ You | SubAbility$ DBNext\n"
             "SVar:DBNext:DB$ ProtectionAll | ValidCards$ Creature.YouCtrl | Gains$ ChosenColor\n"},
    // No choice of its own: it must not read the one an earlier spell made.
    {"leech", "Name:Test Leech\nManaCost:2\nTypes:Sorcery\n"
              "A:SP$ ChangeZoneAll | ChangeType$ Creature.ChosenColor | Origin$ Battlefield | Destination$ Hand\n"},
    // The server can't hand the colour to this link.
    {"dye", "Name:Test Dye\nManaCost:2\nTypes:Sorcery\n"
            "A:SP$ ChooseColor | Defined$ You | SubAbility$ DBNext\n"
            "SVar:DBNext:DB$ Animate | ValidTgts$ Creature | Colors$ ChosenColor | OverwriteColors$ True\n"},
    // Shapes outside this slice stay manual.
    {"pair", "Name:Test Pair\nManaCost:2\nTypes:Sorcery\n"
             "A:SP$ ChooseColor | Defined$ You | TwoColors$ True | SubAbility$ DBNext\n"
             "SVar:DBNext:DB$ DestroyAll | ValidCards$ Creature.ChosenColor\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bounce", "Test Wipe", "Test Snub", "Test Boon", "Test Mend", "Test Study",
                             "Test Ward", "Test Leech", "Test Dye", "Test Pair"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 8; ++i) {
        for (const char *name : {"Test Bear", "Test Wisp", "Test Golem"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class ChooseColorSpellTest : public ::testing::Test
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

    /// Moves the first card called @p name from the library to @p zone and returns it. A zone that already holds
    /// cards (the stack) may put the newcomer anywhere in its list, so it is found as the card not there before.
    /// (A `.last()` here once handed back the spell already on the stack.)
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                const QList<Server_Card *> before = to->getCards();
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *card : to->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
                ADD_FAILURE() << "no new " << name.toStdString();
                return nullptr;
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static int handSize(Server_Player *player)
    {
        return player->getZones().value(ZoneNames::HAND)->getCards().size();
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    /// Answers the open prompt with the colour @p type (White, Blue, Black, Red, Green).
    Response::ResponseCode choose(const QString &type, GameEventStorage &ges)
    {
        int option = -1;
        if (game->getPendingResolve()) {
            const auto &options = game->getPendingResolve()->spec.options;
            for (int i = 0; i < options.size(); ++i) {
                if (options[i].label == type) {
                    option = i;
                }
            }
        }
        EXPECT_GE(option, 0) << type.toStdString();
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId());
        cmd.add_option(static_cast<unsigned>(option));
        ResponseContainer rc(0);
        return players[0]->cmdPromptResponse(cmd, rc, ges);
    }

    /// Resolves @p spell and answers its one prompt with @p type.
    void resolveChoosing(Server_Card *spell, const QString &type)
    {
        GameEventStorage asked;
        ASSERT_EQ(resolve(players[0], spell, asked), Response::RespOk) << refusalOf(asked).toStdString();
        ASSERT_NE(pendingId(), 0u) << "the colour is asked for";
        GameEventStorage ges;
        ASSERT_EQ(choose(type, ges), Response::RespOk) << refusalOf(ges).toStdString();
        ASSERT_EQ(pendingId(), 0u);
    }
};

/// Every permanent of @p name on @p player's battlefield and where the card is.
TEST_F(ChooseColorSpellTest, AMassBounceOfTheChosenColourReachesEveryPlayerAndUndoes)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Wisp", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[2], "Test Golem", ZoneNames::TABLE);
    const int hands[3] = {handSize(players[0]), handSize(players[1]), handSize(players[2])};
    Server_Card *spell = put(players[0], "Test Bounce", ZoneNames::STACK);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(spell, "Green"));
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(handSize(players[1]), hands[1] + 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Wisp"), 1) << "a blue creature stays";
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Test Golem"), 1) << "a colourless creature stays";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(handSize(players[1]), hands[1]);
}

TEST_F(ChooseColorSpellTest, AMassDestroyOfTheChosenColourReachesEveryPlayerAndUndoes)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Wisp", ZoneNames::TABLE);
    put(players[2], "Test Wisp", ZoneNames::TABLE);
    put(players[2], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Wipe", ZoneNames::STACK);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(spell, "Blue"));
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Wisp"), 0);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Test Wisp"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1) << "a green creature stays";
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Test Golem"), 1) << "a colourless creature stays";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Wisp"), 1);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Test Wisp"), 1);
}

TEST_F(ChooseColorSpellTest, AnExcludedColourIsNotOffered)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Snub", ZoneNames::STACK);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], spell, asked), Response::RespOk) << refusalOf(asked).toStdString();
    ASSERT_NE(pendingId(), 0u);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.options.size(), 3) << "white and black are excluded";
}

TEST_F(ChooseColorSpellTest, AMassPumpReadsTheColourAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Wisp", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Boon", ZoneNames::STACK);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(spell, "Green"));
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().targetCardId, bear->getId());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(ChooseColorSpellTest, AnAmountCountsThePermanentsOfTheChosenColourAndUndoes)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Wisp", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    const int before = life(players[0]);
    Server_Card *spell = put(players[0], "Test Mend", ZoneNames::STACK);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(spell, "Green"));
    EXPECT_EQ(life(players[0]), before + 4) << "two green creatures you control, twice";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), before);
}

TEST_F(ChooseColorSpellTest, ADrawCountReadsTheChosenColour)
{
    startGame();
    put(players[0], "Test Wisp", ZoneNames::TABLE);
    put(players[1], "Test Wisp", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    const int hand = handSize(players[0]);
    Server_Card *spell = put(players[0], "Test Study", ZoneNames::STACK);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(spell, "Blue"));
    EXPECT_EQ(handSize(players[0]), hand + 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand);
}

TEST_F(ChooseColorSpellTest, ProtectionFromTheChosenColourIsGrantedUntilEndOfTurn)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Ward", ZoneNames::STACK);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(spell, "Red"));
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    const EndOfTurnBuff buff = game->getEotBuffs().first();
    EXPECT_EQ(buff.targetCardId, bear->getId());
    EXPECT_TRUE(buff.addKeywords.contains("Protection:Card.Red")) << buff.addKeywords.join(",").toStdString();
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(ChooseColorSpellTest, AnUndoneChoiceIsForgottenAndAskedAgain)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Wisp", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Bounce", ZoneNames::STACK);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(spell, "Green"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    Server_Card *again = players[0]->getZones().value(ZoneNames::STACK)->getCards().last();
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(again, "Blue"));
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Wisp"), 0);
}

TEST_F(ChooseColorSpellTest, ASpellWithNoChoiceOfItsOwnDoesNotReadAnEarlierOne)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *bounce = put(players[0], "Test Bounce", ZoneNames::STACK);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(bounce, "Blue"));
    Server_Card *leech = put(players[0], "Test Leech", ZoneNames::STACK);
    GameEventStorage ges;
    resolve(players[0], leech, ges);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(ChooseColorSpellTest, ALinkTheServerCannotHandTheColourToIsRefusedBeforeAnythingIsAsked)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Dye", ZoneNames::STACK);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(pendingId(), 0u) << "nothing is asked";
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Dye"), 1) << "the spell stays for a manual resolve";
}

TEST_F(ChooseColorSpellTest, TwoColoursStayManual)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Pair", ZoneNames::STACK);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
}

} // namespace
