/** @file reducecost_first_spell_test.cpp
 *  @brief CS5: first spell each turn (13 cards): CS5: first spell each turn (13 cards)
 *         Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"bolt", "Name:Test Bolt\nManaCost:4\nTypes:Instant\n"},
    {"gem", "Name:Test Gem\nManaCost:2\nTypes:Artifact\n"},
    // Head of the Class: the first spell targeting a creature costs {1} less.
    {"head", "Name:Test Head\nManaCost:1 U\nTypes:Enchantment\n"
             "S:Mode$ ReduceCost | ValidCard$ Card | Type$ Spell | ValidSpell$ Spell.IsTargeting Valid Creature | "
             "Activator$ You | OnlyFirstSpell$ True | Amount$ 1\n"},
    {"idol", "Name:Test Idol\nManaCost:1\nTypes:Artifact\n"
             "S:Mode$ ReduceCost | ValidCard$ Card.Artifact | Activator$ You | Type$ Spell | OnlyFirstSpell$ True | "
             "Amount$ 1\n"},
    // Melek, Reforged Researcher: the first instant or sorcery spell costs {3} less.
    {"melek", "Name:Test Melek\nManaCost:4 U\nTypes:Creature Weird\nPT:2/2\n"
              "S:Mode$ ReduceCost | OnlyFirstSpell$ True | Type$ Spell | ValidSpell$ Spell.Instant,Spell.Sorcery | "
              "Activator$ You | Amount$ 3\n"},
    {"tax",
     "Name:Test Tax\nManaCost:1\nTypes:Enchantment\n"
     "S:Mode$ RaiseCost | ValidCard$ Card | Activator$ Opponent | Type$ Spell | OnlyFirstSpell$ True | Amount$ 1\n"},
    // Melek's shape (#2533): the first spell is named by ValidSpell$, with no ValidCard$.
    {"lens", "Name:Test Lens\nManaCost:1\nTypes:Enchantment\n"
             "S:Mode$ ReduceCost | Activator$ You | Type$ Spell | OnlyFirstSpell$ True | ValidSpell$ Spell.Artifact | "
             "Amount$ 1\n"},
    // Head of the Class's shape (#2533): the filter reads what the spell targets.
    {"class", "Name:Test Class\nManaCost:1\nTypes:Enchantment\n"
              "S:Mode$ ReduceCost | Activator$ You | Type$ Spell | ValidSpell$ Spell.IsTargeting Valid Creature | "
              "Amount$ 1\n"},
    {"turnhead", "Name:Test Turn Head\nManaCost:1\nTypes:Enchantment\n"
                 "S:Mode$ ReduceCost | ValidCard$ Card | Activator$ You | Type$ Spell | ValidSpell$ Spell.IsTargeting "
                 "Valid Creature | OnlyFirstSpell$ True | Condition$ PlayerTurn | Amount$ 1\n"},
    {"zap", "Name:Test Zap\nManaCost:3\nTypes:Instant\nA:SP$ Tap | ValidTgts$ Permanent\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Gem", "Test Idol", "Test Tax", "Test Lens", "Test Class", "Test Zap",
                             "Test Head", "Test Turn Head", "Test Bolt", "Test Melek"}) {
        for (int i = 0; i < 6; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class ReducecostFirstSpellTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Draws an arrow from the spell @p spell on the stack to @p target.
    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }
};

std::string priced(Server_Player *player, const Server_Card *spell)
{
    GameEventStorage ges;
    ResponseContainer rc(0);
    Command_PayCost cmd;
    cmd.set_card_id(spell->getId());
    cmd.set_preview(true);
    EXPECT_EQ(player->cmdPayCost(cmd, rc, ges), Response::RespOk);
    auto *response = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
    if (!response) {
        return "<none>";
    }
    for (const std::string &issue : response->issues()) {
        if (issue.find("may be changed") != std::string::npos) {
            return response->cost() + " (vetoed)";
        }
    }
    return response->cost();
}

/// Prices @p zap before and after it targets @p target.
std::string aimedPrice(Server_Player *p, Server_Card *zap, Server_Card *target, const char *before = "3 (vetoed)")
{
    if (!zap) {
        return std::string("<no spell>");
    }
    EXPECT_EQ(priced(p, zap), before) << "no target chosen yet";
    Command_CreateArrow cmd;
    cmd.set_start_player_id(p->getPlayerId());
    cmd.set_start_zone(ZoneNames::STACK);
    cmd.set_start_card_id(zap->getId());
    cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
    cmd.set_target_zone(target->getZone()->getName().toStdString());
    cmd.set_target_card_id(target->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_EQ(p->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    return priced(p, zap);
}

TEST_F(ReducecostFirstSpellTest, OnlyTheFirstMatchingSpellEachTurnIsReduced)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Idol");
    EXPECT_EQ(priced(p, put(p, "Test Gem", ZoneNames::STACK)), "1");
    EXPECT_EQ(priced(p, put(p, "Test Gem", ZoneNames::STACK)), "2");
}

TEST_F(ReducecostFirstSpellTest, OnlyEarlierSpellsThatMatchValidCardCount)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Idol");
    put(p, "Test Bear", ZoneNames::STACK); // not an artifact: doesn't use up the first artifact spell
    EXPECT_EQ(priced(p, put(p, "Test Gem", ZoneNames::STACK)), "1");
}

TEST_F(ReducecostFirstSpellTest, OnlyEarlierSpellsThatMatchValidSpellCount)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Lens");
    put(p, "Test Bear", ZoneNames::STACK); // a creature spell: ValidSpell$ Spell.Artifact doesn't count it
    EXPECT_EQ(priced(p, put(p, "Test Gem", ZoneNames::STACK)), "1");
    EXPECT_EQ(priced(p, put(p, "Test Gem", ZoneNames::STACK)), "2");
}

TEST_F(ReducecostFirstSpellTest, ASpellTargetingACreatureIsReducedOnceItsTargetIsChosen)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Class");
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *gem = put(players[1], "Test Gem");
    ASSERT_TRUE(bear && gem);
    EXPECT_EQ(aimedPrice(p, put(p, "Test Zap", ZoneNames::STACK), gem), "3") << "an artifact is no creature";
    EXPECT_EQ(aimedPrice(p, put(p, "Test Zap", ZoneNames::STACK), bear), "2");
    EXPECT_EQ(priced(p, put(p, "Test Gem", ZoneNames::STACK)), "2") << "a spell that never targets isn't left open";
}

TEST_F(ReducecostFirstSpellTest, OnlyTheFirstSpellTargetingACreatureIsReduced)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Head");
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_NE(bear, nullptr);
    put(p, "Test Gem", ZoneNames::STACK); // targets nothing: it doesn't use the reduction up
    EXPECT_EQ(aimedPrice(p, put(p, "Test Zap", ZoneNames::STACK), bear), "2");
    // What the earlier Zap targeted isn't in the cast history, so the next one is left to the payer.
    EXPECT_EQ(aimedPrice(p, put(p, "Test Zap", ZoneNames::STACK), bear), "3 (vetoed)");
}

TEST_F(ReducecostFirstSpellTest, ASpellCastInResponseIsNotAnEarlierOne)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Idol");
    Server_Card *first = put(p, "Test Gem", ZoneNames::STACK);
    Server_Card *second = put(p, "Test Gem", ZoneNames::STACK);
    EXPECT_EQ(priced(p, first), "1");
    EXPECT_EQ(priced(p, second), "2");
}

TEST_F(ReducecostFirstSpellTest, AConditionThatFailsLeavesTheCostAlone)
{
    startGame();
    put(players[0], "Test Turn Head");
    put(players[1], "Test Turn Head");
    Server_Card *bear = put(players[2], "Test Bear");
    ASSERT_NE(bear, nullptr);
    for (int i = 0; i < 2; ++i) {
        Server_Player *p = players[i];
        const bool ownTurn = game->getActivePlayer() == p->getPlayerId();
        // Off-turn the static doesn't apply, so an open question about targets or earlier casts leaves nothing open.
        const char *open = ownTurn ? "3 (vetoed)" : "3";
        EXPECT_EQ(aimedPrice(p, put(p, "Test Zap", ZoneNames::STACK), bear, open), ownTurn ? "2" : "3");
        EXPECT_EQ(aimedPrice(p, put(p, "Test Zap", ZoneNames::STACK), bear, open), open);
    }
}

TEST_F(ReducecostFirstSpellTest, OtherPlayersCastsDoNotCount)
{
    startGame();
    put(players[0], "Test Idol");
    put(players[1], "Test Gem", ZoneNames::STACK);
    EXPECT_EQ(priced(players[0], put(players[0], "Test Gem", ZoneNames::STACK)), "1");
}

TEST_F(ReducecostFirstSpellTest, RaiseCostUsesTheSameCount)
{
    startGame();
    put(players[0], "Test Tax");
    // An opponent's first spell costs {1} more; their second does not.
    EXPECT_EQ(priced(players[1], put(players[1], "Test Gem", ZoneNames::STACK)), "3");
    EXPECT_EQ(priced(players[1], put(players[1], "Test Gem", ZoneNames::STACK)), "2");
}

TEST_F(ReducecostFirstSpellTest, AnUncastSpellOnTheStackIsLeftToThePayer)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Idol");
    // A card made to look like a spell without being cast has no cast record: its cost may still change.
    Server_Card *gem = put(p, "Test Gem", ZoneNames::STACK);
    gem->setCastInfo(QString(), 0);
    EXPECT_EQ(priced(p, gem), "2 (vetoed)");
}

TEST_F(ReducecostFirstSpellTest, ValidSpellNarrowsWhichEarlierCastsUseUpTheFirstSpell)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Melek");
    // A creature cast first is not an instant or sorcery, so the first instant is still the first.
    put(p, "Test Bear", ZoneNames::STACK);
    EXPECT_EQ(priced(p, put(p, "Test Bolt", ZoneNames::STACK)), "1");
    // The second instant is no longer the first.
    EXPECT_EQ(priced(p, put(p, "Test Bolt", ZoneNames::STACK)), "4");
}

TEST_F(ReducecostFirstSpellTest, IsTargetingIsJudgedWithTheArrows)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Head");
    Server_Card *zap = put(p, "Test Zap", ZoneNames::STACK);
    // No arrow yet: the targets are not chosen, so the price is not guessed.
    EXPECT_EQ(priced(p, zap), "3 (vetoed)");
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_EQ(arrow(p, zap, bear), Response::RespOk);
    EXPECT_EQ(priced(p, zap), "2");
    // The next spell: the earlier cast's targets are not in the turn history, so it stays with the payer.
    EXPECT_EQ(priced(p, put(p, "Test Zap", ZoneNames::STACK)), "3 (vetoed)");
}

} // namespace
